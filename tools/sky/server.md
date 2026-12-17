# The SkyPilot API server

Every `sky` command, on the Mac or in an aoe sandbox, goes to one API
server: the container `fern-sky-api`, from
`docker/sky-server/compose.yaml`. It listens on `127.0.0.1:46580`, which
sandboxes reach as `host.docker.internal:46580`.

- **Login.** Basic auth, one user `fern` for the host and every sandbox,
  so all of them see the same clusters and jobs. A request without the
  password is refused (401), except `/api/health`.
- **AWS.** The server holds only the key of the IAM user `skypilot-server`
  (`tools/sky/iam/`), mounted read-only from `~/.aws/credentials`. Its
  clusters run as the role `skypilot-v1`, and the key is never copied to
  them (`aws.remote_identity: SERVICE_ACCOUNT` in the server's config).
- **Version.** Pinned by the image tag in `compose.yaml`. The Mac's
  client and `SKY_VERSION` in `docker/agent/Dockerfile` follow it: sky
  refuses a client and server of different API versions.
- **State.** `~/.sky-server` on the Mac, mounted at `~/.sky` in the
  container with the same `HOME`, since its database holds absolute
  paths. Not the Mac's own `~/.sky`: `sky api login` rewrites
  `~/.sky/user_hash`, and the server's `user_hash` names its jobs
  controller (`sky-jobs-controller-<hash>`).

`tools/sky/*-launch.sh` start the container if it is down
(`tools/sky/api.sh`), and refuse to launch if `sky` is not logged in to
it. Without the password in its endpoint, `sky` would start a server of
its own on the Mac, with no password and the caller's AWS profile.

## Setting it up

Once per Mac. The password and its hash stay outside git:

    umask 077
    openssl rand -hex 16 > ~/.sky-server.password
    printf "SKYPILOT_INITIAL_BASIC_AUTH='fern:%s'\n" \
        "$(openssl passwd -apr1 "$(cat ~/.sky-server.password)")" \
        > ~/.sky-server.env
    mkdir -p ~/.sky-server ~/sky_logs
    docker compose -f docker/sky-server/compose.yaml up -d
    sky api login -e \
        "http://fern:$(cat ~/.sky-server.password)@127.0.0.1:46580"

The server must be given a hash, not the password: it stores
`SKYPILOT_INITIAL_BASIC_AUTH` as it is, and a plain password breaks every
request with passlib's `UnknownHashError`. It reads it only when the
user does not exist yet. `sky api login` writes the endpoint, password
included, to `~/.sky/config.yaml`; keep that file mode 600. The server's
`~/.sky-server/config.yaml` needs:

    aws:
      remote_identity: SERVICE_ACCOUNT

Sandboxes get the endpoint from the aoe profile's `[sandbox]
environment`:

    "SKYPILOT_API_SERVER_ENDPOINT=http://fern:<password>@host.docker.internal:46580"

### A sandbox's ssh config

A sandbox's `~/.ssh` is the Mac's `~/.aoe-keys/ferngammon`, mounted
read-only: the profiles `ferngammon` and `ferngammon-s3` share that one
directory (`extra_volumes` in each profile's `config.toml`). After
`sky launch -c <cluster>` provisions a cluster, and in `sky status`,
`queue`, `start`, `stop` and `down`, the client writes the
cluster's ssh entry to `~/.sky/generated/ssh/<cluster>`, which is
writable, and makes sure `~/.ssh/config` begins with a line including
those entries. It writes `~/.ssh/config` only to create it or to add
that line. With no config there, it stops with `OSError: [Errno 30]
Read-only file system: '/root/.ssh/config'` and exits 1, though the
cluster is up and its job submitted. Give the keys the line it wants, once
per Mac:

    mkdir -p ~/.aoe-keys/ferngammon
    printf 'Include ~/.sky/generated/ssh/*\n' \
        > ~/.aoe-keys/ferngammon/config

Then those commands and `ssh <cluster>` work in a sandbox, and the
client never writes the file. Managed jobs (`sky jobs launch`, which the
launch scripts use) write no ssh config and need none of this. Without
it, follow a cluster's job with `sky logs <cluster> 1 --no-follow`,
which works.

## Changing the password

The host and the sandboxes share one user, so that they see the same
clusters and jobs, and so they share its password. (A SkyPilot
service-account token could be revoked alone, but each is a user of its
own, which would part them.) Changing it needs no restart and does not
touch running jobs. It cuts off `sky` in every sandbox there is, whose
environment is fixed when its container is made: let them finish first,
and start new sessions after.

    umask 077
    openssl rand -hex 16 > ~/.sky-server.password.new
    id=$(printf %s fern | md5 -q | cut -c1-8)
    printf 'user = "fern:%s"
    header = "Content-Type: application/json"
    data = "{\\"user_id\\": \\"%s\\", \\"password\\": \\"%s\\"}"\n' \
        "$(cat ~/.sky-server.password)" "$id" \
        "$(cat ~/.sky-server.password.new)" |
        curl -sS --fail-with-body -K - \
            http://127.0.0.1:46580/users/update
    mv ~/.sky-server.password.new ~/.sky-server.password

It prints `null` when it worked; if not, do not run the `mv`. Here the
server is sent the password itself, which it hashes. Then put the new
password in the other places that hold it:

- `~/.sky-server.env`, the hash, as in "Setting it up". It is read only
  if the server's database is made afresh.
- `~/.sky/config.yaml`, the endpoint.
- `SKYPILOT_API_SERVER_ENDPOINT` in
  `~/.agent-of-empires/profiles/ferngammon/config.toml` and
  `ferngammon-s3/config.toml`.

`sky api info` must then show the server healthy and the user `fern`.
Done on 2026-12-17 with four managed jobs in progress: the old password
was refused at once, and the host and a sandbox still saw the jobs.

## Upgrading

With no managed job in progress (`sky jobs queue`): change the tag in
`compose.yaml` and `SKY_VERSION` in `docker/agent/Dockerfile`, upgrade
the Mac's client to the same version, then
`docker compose -f docker/sky-server/compose.yaml up -d` and rebuild the
agent image. The server migrates its database on start; back up
`~/.sky-server` first.
