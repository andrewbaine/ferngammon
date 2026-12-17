# The beads database server

`bd` talks to one Dolt SQL server on the Mac, at `127.0.0.1:54253`, run
by launchd as `com.ferngammon.dolt` from
`~/.config/dolt/ferngammon/server.yaml`. Sandboxes reach it as
`host.docker.internal:54253`. Its data is `ferngammon/.beads/dolt`.

## Who may log in

| User    | Used by                                     | May                    | Password is in |
|---------|---------------------------------------------|------------------------|----------------|
| `root`  | The Mac: `bd`, Bead Me Up Scotty, the backup | anything               | `~/.config/beads/credentials` |
| `agent` | Every aoe sandbox                           | anything, in `fg` only | `~/.config/beads/agent.password` and the aoe profiles |

A login without a password is refused. On the Mac `bd` finds root's
password by itself: `credentials` has a section for the server's
address, and Scotty and the backup run `bd`.

    [127.0.0.1:54253]
    password = <password>

Sandboxes are given theirs by `[sandbox] environment` in
`~/.agent-of-empires/profiles/ferngammon*/config.toml`:

    "BEADS_DOLT_SERVER_HOST=host.docker.internal",
    "BEADS_DOLT_SERVER_PORT=54253",
    "BEADS_DOLT_SERVER_USER=agent",
    "BEADS_DOLT_PASSWORD=<password>",

All these files are mode 600 and outside git. The passwords stop
accidents, not intent: a sandbox can read its own, and it mounts all of
`ferngammon/` for writing, the database's files included.

## Changing a password

`alter user` takes effect at once, with no restart. A sandbox's
environment is fixed when its container is made, so changing `agent`'s
cuts off `bd` in every sandbox there is, and `aoe session restart` does
not mend them: land or hand over their work first, and start new
sessions after.

    umask 077
    openssl rand -hex 16 > ~/.config/beads/agent.password
    root=$(sed -n 's/^password = //p' ~/.config/beads/credentials)
    printf "alter user 'agent'@'localhost' identified by '%s';" \
        "$(cat ~/.config/beads/agent.password)" |
        dolt --host 127.0.0.1 --port 54253 --user root \
            --password "$root" --no-tls sql

Then put it in both aoe profiles. For `root`, alter `'root'@'localhost'`
the same way and put the new password in `credentials`.

On a new server, `agent` is made by:

    create user 'agent'@'localhost' identified by '<password>';
    grant all on fg.* to 'agent'@'localhost';

Docker Desktop delivers a sandbox's connection from 127.0.0.1, so
`localhost` covers both.

## Backup

`bd` makes no automatic backups when it uses a server. The launchd job
`com.ferngammon.beads-backup` (`~/Library/LaunchAgents/`) runs
`bd backup sync` in `ferngammon/` daily at 12:30, to
`~/beads-backups/ferngammon`, which no sandbox mounts. It is on the same
disk as the database. `bd backup status` gives the last sync, and the
log is in `~/Library/Logs/beads-backup/`.

To try a restore, in an empty directory:

    dolt backup restore \
        file://$HOME/beads-backups/ferngammon fg
    cd fg && dolt sql -q "select count(*), max(updated_at) from issues"

On 2026-12-17 that matched the live database: 209 issues, 266
dependencies and 76 comments.
