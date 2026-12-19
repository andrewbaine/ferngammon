# Beads: identity, choosing, the database

How an agent works with `bd`. AGENTS.md ("Beads: every change has one")
holds the rules; this file holds how to follow them. Read it before
choosing or claiming a bead.

## Who you are to bd

`bd` records an actor on every change and takes it from `$BEADS_ACTOR`,
else git's `user.name`. Every agent here shares one `user.name`, so by
default bd cannot tell agents apart: each could claim, close or unclaim
the others' beads, and `--claim` would succeed for all of them. Your
actor is the name of your worktree's directory:

    basename "$(git rev-parse --show-toplevel)"

Pass `--actor <worktree>` to every `bd` command that claims, releases
or closes a bead. With it bd enforces one owner: a claim on a bead
someone else holds fails with "already claimed by ...", and so do their
`close`, `unclaim` and reassignment. bd does not enforce one bead per
agent, so check that you hold none before claiming:

    bd list --status in_progress --assignee <worktree>

A claim lasts until it is closed or released: its lease expiring frees
nothing, so there is no need to heartbeat. Beads in progress under the
shared user name were claimed before this rule or by the user, and are
owned like any other.

## Choosing a bead

What to work on is chosen at the start of a session, by the agent that
will do it, from what is ready at that moment (`bd ready --unassigned`):
never at the end of one, for someone else. Several agents start at once
and see the same list, so a choice is only a choice once its claim
succeeds.

Choose a bead your session is suited to. Two things about the session
matter most:

- **Its thinking effort.** Claude Code gives it in `$CLAUDE_EFFORT`.
  Codex and Pi set no variable: there it is what the session was
  started with. aoe starts the agent itself, so its command line is
  among your shell's ancestors:

      p=$$; while [ "$p" -gt 1 ]; do ps -o args= -p "$p"
          p=$(ps -o ppid= -p "$p" | tr -d ' '); done

  Codex takes it from `-c model_reasoning_effort=...` there, else
  from `model_reasoning_effort` in the config of `-p <profile>`, else
  in `~/.codex/<session-id>/config.toml` in an aoe sandbox (or
  `~/.codex/config.toml` outside one), else the model's own default. Pi takes
  it from `--thinking <level>` or `--model <model>:<level>`, else
  from `defaultThinkingLevel` in `.pi/settings.json` or
  `~/.pi/agent/settings.json`, else medium. A level changed during
  the session does not show. An effort the user names in their
  prompt wins.
- **Whether it can read S3.** `aws s3 ls s3://fern-runs/` lists the
  bucket or it does not ([experiments.md](experiments.md), "S3").
  Such sessions are scarce and last twelve hours, so they do well to
  take S3 work while there is some.

Beads say what they need with labels, which whoever files a bead
sets (`bd create --labels`, `bd label add`): `effort:low`,
`effort:medium` or `effort:high` for the thinking the work needs, and
`s3` if its work reads S3 from the session, as collecting a run does.
A low bead is mechanical and fully specified, a high one has an open
design or a costly mistake to avoid (a new system, an experiment's
design or verdict, a bug of unknown cause, an invariant). Labels are a
filer's guess: weigh them with the description and notes, and where
you judge one wrong, or missing, fix it. Every bead you file gets
them.

Then judge. A low-effort session should not take on a design; a
high-effort one can take simpler work when nothing harder suits.
Priority counts, and so does work that unblocks others or continues a
chain already under way. Pass over epics (their children are the work),
beads that need what your session lacks, and work the user has set
aside (`bd memories`). Read the likely ones with `bd show` before
deciding. Claim with `bd update fg-xxx --claim --actor <worktree>`; if
the claim fails, another agent chose it first, so take your next
choice without waiting or asking. In your plan note, say in a line your
effort and S3 access and why this bead.

If nothing ready suits your session, claim nothing and say so under a
🔴 **Needs you:**, with what would suit it, such as a session at
another effort or with S3 access.

## Linking a bead to its session

Bead Me Up Scotty shows the assignee as plain text but renders notes
as markdown, so the way from a bead to the aoe session working on it
is a link in its notes. Right after claiming, give the bead its first
note:

    id=$AOE_INSTANCE_ID
    [ -n "$id" ] || id=$(aoe session current --json |
        sed -n 's/.*"id": *"\([^"]*\)".*/\1/p')
    base=${AOE_DASHBOARD_BASE:-$(aoe url)}
    base=$(printf '%s\n' "$base" | sed 's/[?#].*//; s:/*$::')
    [ -n "$id" ] && [ -n "$base" ] &&
    bd update fg-xxx --set-metadata aoe_session=$id \
        --append-notes "Session: [$(basename "$PWD")]($base/session/$id)"

On the host, `aoe` gives both. In an aoe sandbox there is no `aoe`:
aoe sets `AOE_INSTANCE_ID` in the agent's environment, and the
profile's `[sandbox] environment` must pass `AOE_DASHBOARD_BASE`, the
dashboard as the user's browser sees it (`http://127.0.0.1:8080`, not
`host.docker.internal`). The `sed` strips `aoe url`'s `?token=`, which
is a credential: never put it in a bead. The browser must already be
signed in to the dashboard for the link to open. Outside aoe, or with
either value missing, no note is written; say so in the plan.

## The database

One Dolt SQL server, configured in `ferngammon/.beads/` outside git,
holds the one database, with the prefix `fg`. `bd` finds it from any
worktree, so every agent and Bead Me Up Scotty see the same beads, as
soon as they are written. It needs a password, which `bd` is given on
the Mac and in new sandboxes (`tools/beads/server.md`). If `bd` says
`Access denied`, your session was made before the password was changed:
tell the user.

The server is shared infrastructure, and AGENTS.md forbids touching it.
In detail:

- Never run `bd init` in a worktree.
- Never start, stop, restart, migrate or reconfigure the Dolt server
  (`bd dolt ...`, `bd config set`, `bd migrate`). If bd cannot reach it,
  tell the user.
- Never install or remove bd's git hooks (`bd hooks ...`): they would
  replace those in `tools/hooks/`. Nothing needs syncing through git
  (`bd sync`, `bd export`), since every worktree talks to the server.

## Commands

`bd prime` and `bd <command> --help` have the rest:

    bd ready --unassigned             # open beads, no blockers, no owner
    bd show fg-xxx                    # one bead and its dependencies
    bd search "words"                 # find a bead
    bd create --title "..." --type task --priority 2 \
        --labels effort:low --description "why, and what done looks like"
    bd update fg-xxx --claim --actor <worktree>
    bd update fg-xxx --append-notes "..."
    bd comment fg-xxx "..."
    bd unclaim fg-xxx --actor <worktree>
    bd close fg-xxx --reason "landed in <commit>" --actor <worktree>
    bd dep add fg-xxx fg-yyy          # fg-xxx waits on fg-yyy
    bd defer fg-xxx --until=+3h       # hours: bd reads +Nm as months

Priorities are 0 to 4 (0 critical, 4 backlog). Types are `bug`,
`feature`, `task`, `epic` and `chore`.
