# AGENTS.md

ferngammon is a backgammon engine in plain C11 with no dependencies: rules,
move generation, the cube, a TD-trained value net, and a command reader
(`fern`). Read `README.md` first. It is the design document and explains the
state layout, the cube maths, the net and the checkpoint format.

## Ending a message: a light, last

One person watches many agent sessions and reads each from the bottom,
to decide whether it can be closed. So every message you send the
user, not only the final report, ends with exactly one of these lines,
and nothing after it:

- 🔴 **Needs you:** followed by what you need. Use it whenever you
  are waiting on the user: a decision, an answer, an approval (a cost
  over budget, or a draft to land), a command only they can run, a new
  session (a `ferngammon-s3` one, say), or a fix to shared
  infrastructure (`bd` cannot reach the server, `Access denied`). Say
  in one line each what you need, why, and what you will do once you
  have it, standing on its own: the reader may not have read what came
  above. If you are blocked, say so here, and stop: do not carry on
  with other work below it, which would bury it.
- 🟡 **Working:** followed by what you are waiting for and when you
  will be back, such as a background build or a job you will collect.
  The session needs nothing from the user but must not be closed.
- 🟢 **Done: safe to close.** Use it only when closing the session
  now loses nothing: your bead is closed, or unclaimed with notes that
  say what is left; its work is on main and pushed, or committed on
  its branch; `git status` is clean, `git stash list` has nothing of
  yours, and no process of yours is running that a bead does not
  record; and you need nothing from the user. A session that only
  answered a question, with no bead, ends 🟢 too.

When in doubt between two lights, use the redder one. Never end a
message with "let me know if..." or anything else after the light.

## Beads: every change has one

Beads (`bd`) is the system of record for all work on ferngammon. Every
change needs a bead, however small: a one-line fix, documentation, a
test, configuration, these instructions. Creating or finding a bead and
claiming it comes before the first edit, never after the work as
paperwork. Do not keep tasks anywhere else: no private lists, markdown
TODOs or TODO comments in the code.

- Use `bd` from the shell. Run `bd prime` at the start of every session
  and again after the context is compacted. Its generic session close
  protocol (hand off, do not commit) is not this project's: where it and
  this file differ, this file wins, and you land and close your own work.
- Asked to make a change, `bd search` for its bead and create one if
  there is none. Asked to take up work with nothing named, choose a
  bead yourself ("Choosing a bead", below). Never ask the user's leave
  to create or claim a bead.
- Questions, explanations and discussion need no bead unless they are a
  tracked piece of research. When one turns into a change, make and
  claim its bead before changing anything.
- A bead has at most one owner, and you own at most one bead at a time.
  Claim it, and see the claim succeed, before you start. If the claim
  fails because someone else holds it, leave that bead alone: take
  another if you were free to choose, or else tell the user.
- Before claiming a bead whose work reads S3 from your own session, such
  as collecting a cloud run, check that your session can:
  `aws s3 ls s3://fern-runs/` must list the bucket. Sandboxes of the aoe
  profile `ferngammon-s3` have read access, for twelve hours from their
  start; those of `ferngammon` have none (`$AOE_PROFILE` says which is
  yours). If the check fails, do not claim the bead: take another
  if you are free to choose, or else tell the user that it needs a new
  `ferngammon-s3` session. That access is read-only: it does not let
  your session upload to S3. None of this limits launching cloud jobs
  (next). See `tools/aoe/s3-read/README.md`.
- Every session may launch SkyPilot jobs, whatever its profile. Never
  decline a launch because your session cannot read or write S3: a job
  does both with its cluster's own AWS role, not your credentials. The
  check for launching is `sky api info`, which must show the server
  healthy, not `aws s3 ls`. You are free to spend about $30 per agent
  session, all its jobs together, without asking. Estimate the cost
  before launching and put it in the bead's notes; ask the user first if
  it would take the session's total above that. One launch script
  needs read access to S3 in your session: `stages-launch.sh`, if its
  experiment sets `FROM`. The others need none. `rollout-launch.sh` and
  `sample-launch.sh` send their inputs, local files, through SkyPilot,
  and a sample already in the bucket is fetched by the rollout's jobs;
  without read access they cannot see a clash with an existing run, and
  its jobs fail instead, so check `sky jobs logs` once they start. See
  `tools/sky/server.md`.
- Anyone may comment on any bead and add dependencies or relations
  between beads, whoever owns them.
- Keep your bead current as you go: progress, decisions, findings and
  blockers, with `bd update fg-xxx --append-notes` or `bd comment`. A
  note is due at each of these points, not only at the end:
  - after claiming, before the first edit: a link to your aoe session
    ("Linking a bead to its session", below), then the plan;
  - after each measurement or finding: what, the numbers, where they are;
  - on a change of approach: what changed and why;
  - before each commit: what it does;
  - before closing: a summary of what was done, the results and where
    they live. A bead is not closed until its notes say so.
- Changes outside git, such as runs in `../runs`, files on S3 and cloud
  jobs, go in the bead's notes when they are made: the bead is their only
  record.
- Work you find that is not your bead's becomes a new bead, linked with
  `bd dep add` if it bears on yours, not more commits on your branch.
- The project's files never cite beads: not README.md, `docs/`, code
  comments or `fern`'s HELP. A bead id means nothing to a reader
  without the tracker. Cite what it stands for instead: the commit, the
  job file, the experiment doc, the date or the measurement itself, and
  open work as its question in words. Run paths under `../runs` that
  carry a bead id are cited as they are; never rename a run. Commit
  messages and the bd examples here (`fg-xxx`) are not project files.

### Who you are to bd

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
shared user name were claimed before this rule or by the user. They are
owned: never take them over, with `--force`, `bd reclaim` or otherwise.

### Linking a bead to its session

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

### The database

One Dolt SQL server, configured in `ferngammon/.beads/` outside git,
holds the one database, with the prefix `fg`. `bd` finds it from any
worktree, so every agent and Bead Me Up Scotty see the same beads, as
soon as they are written. It needs a password, which `bd` is given on the
Mac and in new sandboxes (`tools/beads/server.md`). If `bd` says `Access
denied`, your session was made before the password was changed: tell the
user. The server is shared infrastructure, not yours:

- Never run `bd init` in a worktree.
- Never start, stop, restart, migrate or reconfigure the Dolt server
  (`bd dolt ...`, `bd config set`, `bd migrate`). If bd cannot reach it,
  tell the user.
- Never install or remove bd's git hooks (`bd hooks ...`): they would
  replace those in `tools/hooks/`. Nothing needs syncing through git
  (`bd sync`, `bd export`), since every worktree talks to the server.

The commands you need; `bd prime` and `bd <command> --help` have the
rest:

    bd ready --unassigned             # open beads, no blockers, no owner
    bd show fg-xxx                    # one bead and its dependencies
    bd search "words"                 # find a bead
    bd create --title "..." --type task --priority 2 \
        --description "why, and what done looks like"
    bd update fg-xxx --claim --actor <worktree>
    bd update fg-xxx --append-notes "..."
    bd comment fg-xxx "..."
    bd unclaim fg-xxx --actor <worktree>
    bd close fg-xxx --reason "landed in <commit>" --actor <worktree>
    bd dep add fg-xxx fg-yyy          # fg-xxx waits on fg-yyy

Priorities are 0 to 4 (0 critical, 4 backlog). Types are `bug`,
`feature`, `task`, `epic` and `chore`.

## One bead, start to finish

A session takes one bead from start to finish, then stops:

    bd search / bd create             # find or make the bead, or
                                      # choose one (below)
    bd update fg-xxx --claim --actor <worktree>
    git switch -c fg-xxx main         # git switch fg-xxx to resume one
    ...                               # implement, test, commit
    ...                               # land the plane (below)

Then stop and wait. Do not take another bead unasked, and do not end
the pi session.

### Choosing a bead

What to work on is chosen at the start of a session, by the agent that
will do it, from what is ready at that moment: never at the end of one,
for someone else. Several agents start at once and see the same list,
so a choice is only a choice once its claim succeeds.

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
  in `~/.codex/config.toml`, else the model's own default. Pi takes
  it from `--thinking <level>` or `--model <model>:<level>`, else
  from `defaultThinkingLevel` in `.pi/settings.json` or
  `~/.pi/agent/settings.json`, else medium. A level changed during
  the session does not show. An effort the user names in their
  prompt wins.
- **Whether it can read S3.** `aws s3 ls s3://fern-runs/` lists the
  bucket or it does not. Such sessions are scarce and last twelve
  hours, so they do well to take S3 work while there is some.

Beads say what they need with labels, which whoever files a bead
sets (`bd create --labels`, `bd label add`): `effort:low`,
`effort:medium` or `effort:high` for the thinking the work needs, and
`s3` if its work reads S3 from the session, as collecting a run does.
A low bead is mechanical and fully specified, a high one has an open
design or a costly mistake to avoid (a new system, an experiment's
design or verdict, a bug of unknown cause, an invariant). Labels are a
filer's guess: weigh them with the description and notes, and where
you judge one wrong, or missing, fix it.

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

## Your worktree

You are started in a git worktree of your own, beside the others in
`ferngammon/`, and `main/` is the worktree of main. The worktree is the
session's: aoe makes it before you start and removes it after. Never add,
move or remove a worktree, and never edit, build or commit in another
one, `main/` included: a pre-commit hook refuses commits on main. Keep
searches inside your own worktree; `..` holds other branches and the runs.

Your worktree may start behind main. Before your first bead, with a
clean tree, `git merge --ff-only main`, and reread this file if it
changed.

Every bead gets a branch of its own, named after its id, made from main
inside your worktree. Switch only from a clean tree whose branch has
landed or is left for later. Commit on the bead's branch, each commit
passing `make test`, and put the bead's id in the commit messages. A
docs-only change is the exception, here and wherever this file asks for
tests: it runs none ("Build and test").

You land your own work. Merges to main are fast-forward only, so main's
history is a straight line of commits that each passed `make test` or
changed only docs. Land when the work is done, or when a piece of it
stands on its own and is worth having on main; passing tests alone is not
a reason to land. Rebase onto main, check `make test` still passes there,
and fast-forward main:

    git -c core.checkStat=minimal rebase main
    make test                         # not for a docs-only branch
    git -C ../main merge --ff-only <branch>

The `-c` is for the sandboxes. On their mount of the Mac's disk a file's
times lose their last digits soon after git writes it, so a plain rebase
of commits that touch the same file stops between picks with "local
changes would be overwritten", though the tree is clean. That is not a
conflict, and the rebase is only half done: `git update-index -q
--refresh`, then `git -c core.checkStat=minimal rebase --continue`.
Before testing or landing, see that `git status` reports no rebase in
progress.

The merge pushes main to origin by itself (`tools/hooks/post-merge`),
since aoe starts new worktrees from origin/main. If it warns that the
push failed, push by hand: `git -C ../main push origin main`.

If the merge fails, main has moved on: rebase again and retry. Never use
`--no-ff` or a plain merge that would make a merge commit. Once the
bead's work has all landed, close it, switch back to the worktree's
own branch and bring it up to main (`git switch <worktree>`,
`git merge --ff-only main`: git will not delete the branch you are
on), and delete the bead's branch (`git branch -d fg-xxx`, which
refuses a branch that has not landed; do not force it). In a sandbox that
prints `error: could not write config file .../.bare/config: Device or
resource busy` and a warning, then `Deleted branch`: the config is
mounted read-only there, the branch is gone, and nothing needs fixing.

If you stop before a bead is done, leave it where the next agent can
find it: commit what you have on its branch (it need not land), record
what is done and what is left with `bd update fg-xxx --append-notes`,
and `bd unclaim fg-xxx --actor <worktree>` if you are giving it up.
Never close a bead whose work is not done. The branch name is the bead's
id, so whoever takes it next resumes with `git switch fg-xxx` in their
own worktree.

## Land the plane

A session ends by landing the plane: the bead closed or handed over,
main pushed, the tree clean, and the user told what was done. Work down this list in order. A step that does not apply
is passed over on purpose, not forgotten. Where `bd prime`'s close
protocol differs, this list wins.

When the user says "land the plane", "ltp" or "LTP", in any case and
as the whole message, work down this list now, whatever you were
doing. If the bead's work is done, land it; if not, stop early as
below, and do not rush the work to finish it. With no bead claimed,
steps 1 and 9 still apply: file what is left and report.

1. **File what is left.** Every loose end you found, follow-up, bug or
   idea, becomes a bead, linked with `bd dep add` if it bears on yours.
   Nothing is left only in your head, a code comment or the report.
   You know more about this work now than whoever takes it next, so
   put it in the beads, where every agent choosing work will see it:
   each new bead's description says why it matters, what done looks
   like and where to start (the files, functions, runs), its priority
   is what you would defend, and its labels say the effort it needs
   and whether it reads S3 ("Choosing a bead"). If your work changes how much an
   existing bead matters, or shows it done or moot, say so on that
   bead and change its priority. Do not name a bead for the next
   session: that is chosen when it starts ("Choosing a bead").
2. **Run the gates.** `make test`, and `make asan` or `make tsan` where
   "Build and test" asks, with no new warnings. Never land a failure:
   fix it, or stop early (below) and say why. A docs-only branch skips
   this step and the `make test` in step 4.
3. **Commit.** Everything on the bead's branch, the bead's id in each
   message, a note in the bead of what each commit does. `git status`
   is clean.
4. **Land.** `git -c core.checkStat=minimal rebase main`, `make test`, then
   `git -C ../main merge --ff-only fg-xxx`, rebasing again if main has
   moved. Check that the hook pushed it: `git -C ../main status -sb`
   shows main level with origin/main. If not, push by hand.
5. **Record what git does not hold.** Runs in `../runs`, files on S3,
   cloud jobs and their clusters go in the bead's notes. A job still
   running has a collect bead.
6. **Write the closing note.** What was done, the results with their
   numbers and errors, where they live, and the commits on main.
7. **Close the bead.**
   `bd close fg-xxx --reason "landed in <commit>" --actor <worktree>`.
8. **Clean up.** `git switch <worktree>` and `git merge --ff-only main`,
   since git will not delete the branch you are on, then
   `git branch -d fg-xxx`, never forced. Leave no stash
   of yours in `git stash list`, no stray files in the worktree, and no
   process of yours running that a bead does not record.
   `bd list --status in_progress --assignee <worktree>` shows nothing.
9. **Report.** Tell the user the bead's id and title, what was done,
   the test results, the commits landed on main, any concerns, and the
   beads you filed and priorities you changed, quoting the bead's
   notes. Recommend no bead to take up next and
   write no prompt for one: what to work on is chosen at the start of
   a session ("Choosing a bead"). End with the light ("Ending a
   message", above): 🟢 if steps 1 to 8 are all done and you need
   nothing, else 🔴 with what you need. Then stop and wait. Do not
   take another bead.

Stopping before the bead is done is landing too, on the branch rather
than on main. Do steps 1, 2, 3 and 5, then what "Your worktree" says
for stopping early: the branch kept, a note of what is done and what is
left in place of the closing note, the bead unclaimed if you are giving
it up, and never closed. The report says the bead is unfinished; its
notes say what is left, so that whoever chooses it next resumes with
`git switch fg-xxx`.

### An example landing

The ids and hashes are made up. The bead was fg-q7d, "hint shows the
cube decision's equities", and the work is committed.

    $ bd create --title "hint --json has no cube equities" --type bug \
        --priority 3 --description "Plain hint prints the no-double,
        double/take and double/pass equities (cube_line in
        src/main.c); hint --json should carry the same three numbers.
        Done: they are in the JSON, with a check in test/smoke.sh."
    ✓ Created issue: fg-r2k — hint --json has no cube equities
    $ bd dep add fg-r2k fg-q7d
    $ make test
    ...
    sky-api ok
    $ git -c core.checkStat=minimal rebase main
    Successfully rebased and updated refs/heads/fg-q7d.
    $ make test
    ...
    sky-api ok
    $ git -C ../main merge --ff-only fg-q7d
    Updating 81c0d2a..4be19c0
    Fast-forward
     README.md      |  4 ++++
     src/main.c     | 31 +++++++++++++++++++++++--------
     test/smoke.sh  |  6 ++++++
    $ git -C ../main status -sb | head -1
    ## main...origin/main
    $ bd update fg-q7d --append-notes "Done: hint prints no-double,
        double/take and double/pass equities under the play list.
        make test passes. Landed in 4be19c0. Follow-up fg-r2k."
    $ bd close fg-q7d --reason "landed in 4be19c0" --actor land-the-plane
    $ git switch land-the-plane
    Switched to branch 'land-the-plane'
    $ git merge --ff-only main
    Updating 81c0d2a..4be19c0
    Fast-forward
    ...
    $ git branch -d fg-q7d
    Deleted branch fg-q7d (was 4be19c0).
    $ git status --short; git stash list
    $ bd list --status in_progress --assignee land-the-plane
    No issues found.

And the report:

> **fg-q7d, "hint shows the cube decision's equities"**, is closed.
> `hint` now prints the no-double, double/take and double/pass equities
> under the play list, at the ply it is set to. `make test` passes. It
> landed on main as 4be19c0, which is pushed. Bead notes: "Done: hint
> prints no-double, double/take and double/pass equities under the play
> list. make test passes. Landed in 4be19c0. Follow-up fg-r2k."
>
> I filed fg-r2k (P3): `hint --json` has no cube equities yet. Its
> description says where the equities come from and what done looks
> like.
>
> 🟢 **Done: safe to close.**

## Runs

- Training runs go in the shared `ferngammon/runs/`, which is `../runs`
  from a worktree, so a run outlives the worktree that started it.
  `set checkpoints ../runs/<name>`. Never put runs inside a worktree.
- Cloud runs are launched by `tools/sky/launch.sh` and named as README.md
  says ("Run names"). Give every new id a row in `jobs/runs.tsv`, saying
  what the arm is and what tells it from its siblings: launch.sh refuses
  an arm whose row is missing or disagrees.

### Experiments and cloud jobs

Beads hold the work; `docs/experiments/<name>.md` holds the facts (see
[template and example](docs/experiments/README.md)). Give each experiment
an epic labelled `experiment`, with metadata `exp=<name>` and `doc=<path>`.
Record its question, arm ids and budget. Close it when the verdict is
written and acted on.

Chain child beads with `bd dep add <step> <prerequisite>`. Each step lands
its findings before closing. The working document may link open beads;
remove the links as work finishes. A finished report contains no bead
ids.

- **Design:** land `jobs/sky/<name>.sh`, its `jobs/runs.tsv` rows and the
  experiment design.
- **Launch:** one bead per `tools/sky/launch.sh` invocation. Any session
  can launch, without S3 access and within its budget ("Beads", above).
  Record the cost estimate before launching, then the launch details
  (including cluster) in its notes and metadata. Close when all jobs are
  running and their rows have landed.
- **Collect:** at launch, create a collect bead blocked by launch and run
  `bd defer <collect> --until <expected-end>`. Never hold a claim to wait.
  Give the end in hours from now, as `--until=+3h`: bd reads `+150m` as
  150 months, and a clock time such as `"2026-12-19 01:00"` as some other
  hour, with no more than a warning. Then check the date it took, in
  `bd show <collect> --json | grep defer_until`. Collecting reads S3: label the collect bead `s3` and `effort:low`, and
  check your access before claiming ("Beads", above).
  Put interim checks on the epic or collect bead. For each job, confirm
  `SUCCEEDED` and a `done` marker, or link its failure bead. Relaunches
  need new launch beads; tooling bugs need linked bug beads.
- **Measure:** after collection, benchmark and match beads can run in
  parallel. Follow the benchmarking rules below; catalogue scores and new
  best nets in `docs/results.md`.
- **Verdict:** wait for all measurements, answer the question with paired
  contrasts at equal training hours, and file follow-ups as beads. Leave
  only the evidence and conclusions in the finished report.

## Build and test

    make            # build/fern
    make -j8 test   # build/test, the speedy goldens, the test/*.sh scripts
    make asan       # tests under ASan + UBSan
    make tsan       # tests under TSan
    make gcc        # build and unit tests under gcc 13 in docker, or local gcc
    make clean

`make test` runs `build/test`, the speedy goldens, and `test/smoke.sh`,
`gnubg-ports.sh`, `signals.sh`, `pbt-signals.sh`, `fingerprint.sh`,
`names.sh`, `launch.sh`, `rollout-launch.sh`, `sky-api.sh` and
`analysis.sh`, each unit test and each script a target of its own, so
that `make -j8 test` runs them at once; plain `make test` runs them one
after another. One after another they take about 2.5 min on an idle
i9-9880H laptop, and several times that on a loaded machine; `-j8`
about halves it, `rollout_file` setting the end. `make asan`
takes about 15 min and `make tsan` about 37 min: give the shell timeouts
to match.
README.md ("Building") explains the build: objects, flags, ccache.

- **Docs-only changes run no tests**, neither before a commit nor when
  landing, even if main has moved. A branch is docs-only when every file
  it changes is Markdown: `git diff --name-only main...HEAD` lists only
  `*.md`. `HELP` text, comments in source, scripts, the Makefile and data
  such as `jobs/runs.tsv` are not docs, and a branch that changes any of
  them is tested whole. Say in the bead's notes and the report that tests
  were not run because the change is docs only, never that they passed.
- Run `make test` after every other change. Also run `make asan` after
  changes to `expand.c`, `state.c` or `net.c`, and `make tsan` after changes
  to the thread pool, `net_pool_eval`, `lockstep.c`, `lookahead.c` or
  `match_play`.
- `sh tools/sky/check.sh asan tsan gcc` runs any of those three on a
  32-core VM, by `make -j`, with the tree as it stands; it passes or
  fails as they would here, and counts as running them. Use it when the
  machine is loaded, as it usually is with other agents on it: `make
  asan` there took under 8 min, provisioning included, for about $0.20,
  and `make tsan gcc` 26 min for $0.60.
  Any session can launch it ("Beads", above): put the cost in the bead's
  notes like any launch. Locally, `make -j8 asan` runs their parts at once
  too. `make test` stays local.
- Run `make gcc` (about 5 min) before landing a change to C sources or
  the Makefile: clang on the Mac misses gcc's warnings and glibc's
  alignment. It uses docker's gcc 13 where there is docker, and in the
  sandboxes, which have none, their own gcc (about 7 min). After changing
  a heap allocation, run `GCC_ALIGN=1 make gcc` (about 20 min), with the
  alignment sanitizer.
- The build must stay free of warnings under `-Wall -Wextra -Wpedantic`.
- Use vector extensions (`__attribute__((vector_size))`), not intrinsics. Do
  not add any `#include <immintrin.h>`-style code that ties it to one CPU.
- Keep `FPFLAGS` apart from `CFLAGS`, so a build with its own `CFLAGS`
  still fuses multiply-adds.
- Keep the Makefile's `-fdebug-prefix-map` flags the same in every
  worktree, or the shared ccache stops being shared.

## Layout

README.md ("Layout") has a table of every source file and tool. Keep it
up to date when you add, remove or rename one.

## Benchmarking

- **Measure, and say how.** Every claim of speed or strength comes with
  its error, its conditions and what makes it again (README
  "Measuring"). Speed: `bench` at least three times on an idle machine,
  median and spread, before and after in one sitting. Strength: the
  paired score, at least two errors, over checkpoints and seeds, on
  every benchmark of the rules, PureTD's included once they exist.
- **The key metric is the net's loss at 0-ply.** Always score a model at
  `set score ply 0` (the default) and report that number first, whatever
  it was trained with. A 1-ply or 2-ply score may go beside it as another
  column, but never in place of it: search hides a weak net, and 0-ply is
  what training improves and what play costs least.
- 0-ply has one definition for every decision, the cube included: look at
  the positions each choice leads to, as the net values them, and take the
  best. For the cube those are the position with the double declined and
  the position with the cube turned (`net_cube_0ply`). Training, play,
  `hint`, `sample`, `rollout` and `score` at 0-ply all decide it so. Do
  not bring back a second path for it.
- A ply is one turn, and a turn is decided at one depth: the cube is
  decided at the same depth as the play that follows it. Training at
  n-ply decides the cube at n-ply, as `sample` and `score` do, by the
  search's `En` (`src/search.h`), whose nodes each decide their own cube
  with the depth they have left. Never split a turn, with its cube at one
  depth and its play at another: that was the retired 1-ply cube.
- Compare runs at equal training hours (`timeline.tsv`), on a benchmark of
  their rules.
- To place a net against other engines, `match` it against `gnubg`
  (0-ply first, as for fern), `puretd:<export>` and `pubeval`, at a few
  thousand games or more: the standard error is in the log line. These
  are sides in a game, not a substitute for the 0-ply benchmark loss.
- **Every new benchmark gets gnubg and PureTD scored on it**, in the same
  change that adds it to `docs/results.md`: gnubg at 0, 1 and 2-ply by
  `tools/gnubg/run.sh` (gnubg 1.08.003, the one standard version, which
  the agents' sandbox has) and `score.py`, its choices kept beside the
  benchmark as `gnubg-<ply>.txt`, and every PureTD net of its rules by
  `score <bench> puretd:<export> <fern's best>`. Their rows go in
  `docs/results.md`'s "Against gnubg and PureTD" tables, with the paired
  difference from fern's best. A benchmark without them is not done.
- `src/gnubg.c` talks to gnubg as a separate program. Never link gnubg
  or copy its code into fern (`docs/licensing.md`).

## Invariants: do not break these

- **`GameState` is exactly 32 bytes, 32-byte aligned, with no padding.** It is
  compared with `memcmp`, so `reserved` must stay zero. Heap arrays of states
  need `aligned_alloc(32, ...)`.
- **Everything is relative to the player on turn.** `checkers[25]` is their bar
  (>= 0), `checkers[0]` the opponent's bar (<= 0), and positive counts are the
  mover's. Only `turn` and `cube` are absolute. Write new code for "the player
  on turn" and use `state_next` to switch sides. Never branch on colour.
- **Successors from `expand` have the turn already handed over.** A pass is
  `state_next`. A roll with no legal play has exactly one play, the pass.
- **Equity is for the player on turn with the cube at 1.** `cube_turns` scales
  only the final score and is never a net input. The cube's *position* is an
  input.
- **`expand` must match `test/reference.c` play for play and in the same
  order.** The golden digest in `test_golden` must not change. If it does, the
  move generator's behaviour has changed, which is a bug unless that change is
  intended and checked against gnubg.
- **Training is deterministic for a given seed at any thread count.**
  `net_pool_eval` results must not depend on how the work is split across
  threads. `test_net_threads` checks this, and `test_lockstep` checks it
  for many slots, and that one slot trains exactly as `trainer_ply` does.
- **A run on the GPU is deterministic per device model**, not equal to
  the CPU's: `set gpu` records it in `config.json`, and `test_gpu` checks
  the GPU against the CPU to rounding.
- **A resumed run trains exactly as one that was not stopped**, on the
  same build and machine: `<games>.state` beside each checkpoint keeps
  the slots' games and dice and the optimizer's moments.
  `test_lockstep_resume` checks it for every optimizer. Anything new that
  a run carries from one ply to the next must go in the state.
- **A run stops at exactly its last game.** With `set slots`, the moment
  the Nth game ends, no further update is made in any slot.
- **The checkpoint float order does not depend on `NET_LANES`.** Files must
  stay portable between AVX2, AVX-512 and arm64 builds. Checkpoints are written
  to a temporary file and renamed into place. Keep that.
- Hidden widths are positive multiples of 16 (`NET_WIDTH_STEP`), so that rows
  stay vector-aligned.
- The `Encoding` values are stored in checkpoints: `ENC_TESAURO` is 2. 0
  was the retired table encoding and 1 the retired tesauro+derived; never
  reuse either. Their checkpoints fail to load with `ENOTSUP` and a
  message naming the retired encoding; version 2 table checkpoints
  (`fernnet2`) are not checkpoints at all. Runs of either (no `"encoding"`
  in `config.json`, or `"tesauro+derived"`) are refused with a clear
  message.
- Position IDs use gnubg's format. The start position is `4HPwATDgc/ABMA`.

- Every log line goes through `log_line` (`src/log.h`), which stamps it
  with the local time: status, progress and every error or warning, on
  stdout or stderr. Data output (`moves`, `help`) and the game at the
  prompt are not log lines. `test/smoke.sh` matches log lines with `^${ts}`.

## Style

- C11, 4-space indent, opening braces on the same line (functions too).
  Lines are at most about 80 columns.
- `snake_case` for functions and variables, prefixed by module (`state_`,
  `expand_`, `net_`, `game_`, `rng_`). `PascalCase` for types. `UPPER_CASE`
  for enum constants and macros. Header guards look like `FERN_<NAME>_H`.
- Constants go in `enum`s rather than `#define` where possible.
- Comments are plain English prose that explain *why*. Every header opens with
  a comment on what the module is for, and every public function has a short
  comment on its contract. Match the existing tone, which is terse and
  declarative, with no jargon padding.
- Large scratch structures (such as `Expansion`, over 1 MB) live on the heap
  and get reused. Do not put them on the stack.
- Keep the project dependency-free: only libc and pthreads, and CUDA
  (the runtime and cuBLAS) only in a build with `make CUDA=1`, behind
  `src/gpu_dev.h`. The default build must not need it; `src/gpu_none.c`
  stands in. `src/gpu.cu` is C++ and includes nothing of fern's but
  `gpu_dev.h` and `state.h`. Run `make CUDA=1 test` on a GPU VM
  (`tools/sky/gpu-test.yaml`) after changing it. libedit (its own
  `histedit.h` API, not the readline one) is optional: the Makefile probes for
  it, and the code must build and work without it (`make LIBEDIT=`) behind
  `#ifdef FERN_LIBEDIT`.

## Tests

- `test/data/successors-golden.10-games.jsonl.gz` is copied from speedy.
  Never edit or regenerate it; a mismatch means fern's generator changed.
- Add rule cases to `test/test.c` with the `EXPECT(state, d1, d2, "plays|...")`
  and `CHECK(cond)` macros, and register new `test_*` functions in `main`.
- New `fern` commands or settings need a check in `test/smoke.sh`, including
  the error message (`line N: ...`) for bad input. Scripts stop at their
  first error.
- When you change `README.md`, `fern`'s `HELP` text or `config.json` keys,
  keep all three consistent.
- `README.md` documents the code. What the code has produced goes in
  `docs/results.md`: the best net of each rules, every benchmark and its
  net, and every net's scores and match results, fern's and other
  engines'. A new best net or benchmark updates that file, not the
  README. Measurements of the code itself stay in the README: speed
  (plies a second, the GPU tables) and checks that the code is right,
  such as `match` against gnubg and PureTD agreeing with their own
  published figures.
- The game at the prompt copies gnubg: its commands, its messages word for
  word, and its board. Check new behaviour against gnubg itself,
  1.08.003, which the agents' sandbox has as `gnubg -t -q`; piping a
  script into it works for most commands. The `andrewbaine/gnubg` docker
  image is the older 1.07.001.
