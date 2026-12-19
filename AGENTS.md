# AGENTS.md

ferngammon is a backgammon engine in plain C11 with no dependencies: rules,
move generation, the cube, a TD-trained value net, and a command reader
(`fern`). Read `README.md` first. It is the design document and explains the
state layout, the cube maths, the net and the checkpoint format.

This file holds the rules every session must follow. How to follow some
of them is in `docs/agents/`, and you must read the one for an activity
before you do it:

- [docs/agents/beads.md](docs/agents/beads.md): before choosing,
  claiming or filing a bead.
- [docs/agents/landing.md](docs/agents/landing.md): before your first
  landing in a session, and when a rebase, merge or branch delete
  misbehaves.
- [docs/agents/experiments.md](docs/agents/experiments.md): before
  claiming a bead that reads S3, launching a cloud job, or working on an
  experiment's bead.
- [docs/agents/benchmarking.md](docs/agents/benchmarking.md): before
  measuring speed or strength, scoring a net, or adding a benchmark.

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
  record; `bd list --status in_progress --assignee <worktree>` shows
  nothing; and you need nothing from the user. A session that only
  answered a question, with no bead, ends 🟢 too.

When in doubt between two lights, use the redder one. Never end a
message with "let me know if..." or anything else after the light.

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
  bead yourself (`docs/agents/beads.md`). Never ask the user's leave
  to create or claim a bead.
- Questions, explanations and discussion need no bead unless they are a
  tracked piece of research. When one turns into a change, make and
  claim its bead before changing anything.
- **Ownership.** A bead has at most one owner, and you own at most one
  bead at a time. Your actor is your worktree's directory name; pass
  `--actor <worktree>` to every `bd` command that claims, releases or
  closes a bead, and check that you hold none before claiming. Claim
  it, and see the claim succeed, before you start. If the claim fails
  because someone else holds it, leave that bead alone: take another if
  you were free to choose, or else tell the user. Never take over a
  bead someone else holds, with `--force`, `bd reclaim` or otherwise,
  even one in progress under the shared user name.
- Anyone may comment on any bead and add dependencies or relations
  between beads, whoever owns them.
- Keep your bead current as you go: progress, decisions, findings and
  blockers, with `bd update fg-xxx --append-notes` or `bd comment`. A
  note is due at each of these points, not only at the end:
  - after claiming, before the first edit: a link to your aoe session
    (`docs/agents/beads.md`), then the plan;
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
  open work as its question in words. Commit messages and the bd
  examples here (`fg-xxx`) are not project files.
- **The Dolt server behind bd is shared infrastructure, not yours.**
  Never run `bd init`, never start, stop, migrate or reconfigure the
  server (`bd dolt ...`, `bd config set`, `bd migrate`), and never
  install or remove bd's git hooks or sync through git. If `bd` cannot
  reach it or says `Access denied`, tell the user.

## One bead, start to finish

A session takes one bead from start to finish, then stops:

    bd search / bd create             # find or make the bead, or
                                      # choose one (docs/agents/beads.md)
    bd update fg-xxx --claim --actor <worktree>
    git switch -c fg-xxx main         # git switch fg-xxx to resume one
    ...                               # implement, test, commit
    ...                               # land the plane (below)

Then stop and wait. Do not take another bead unasked, and do not end
the pi session. What to work on is chosen at the start of a session, by
the agent that will do it: never at the end of one, for someone else.

## Your worktree

You are started in a git worktree of your own, beside the others in
`ferngammon/`, and `main/` is the worktree of main. The worktree is the
session's: aoe makes it before you start and removes it after. Never add,
move or remove a worktree, and never edit, build or commit in another
one, `main/` included: a pre-commit hook refuses commits on main. Keep
searches inside your own worktree; `..` holds other branches and the runs.
Your worktree may start behind main: before your first bead, bring it up
to main and reread this file if it changed.

- Every bead gets a branch of its own, named after its id, made from
  main inside your worktree. Commit on it, each commit passing `make
  test` unless the change is docs only ("Build and test"), with the
  bead's id in the message.
- You land your own work. Merges to main are fast-forward only, so
  main's history is a straight line of commits that each passed `make
  test` or changed only docs. Never use `--no-ff` or a plain merge that
  would make a merge commit. Land when the work is done, or when a
  piece of it stands on its own and is worth having on main; passing
  tests alone is not a reason to land.
- Once the bead's work has all landed, close it and delete its branch
  with `git branch -d`, never forced.
- If you stop before a bead is done, commit what you have on its branch
  (it need not land), record what is done and what is left in its
  notes, and unclaim it if you are giving it up. Never close a bead
  whose work is not done.

`docs/agents/landing.md` has the commands, the sandboxes' rebase
quirk and a landing worked through.

## Land the plane

A session ends by landing the plane: the bead closed or handed over,
main pushed, the tree clean, and the user told what was done. Work down
this list in order. A step that does not apply is passed over on
purpose, not forgotten. Where `bd prime`'s close protocol differs, this
list wins.

When the user says "land the plane", "ltp" or "LTP", in any case and
as the whole message, work down this list now, whatever you were
doing. If the bead's work is done, land it; if not, stop early as
below, and do not rush the work to finish it. With no bead claimed,
steps 1 and 9 still apply: file what is left and report.

1. **File what is left.** Every loose end you found, follow-up, bug or
   idea, becomes a bead, linked with `bd dep add` if it bears on yours.
   Nothing is left only in your head, a code comment or the report.
   Each new bead's description says why it matters, what done looks
   like and where to start (the files, functions, runs); its priority
   is what you would defend; its labels say the effort it needs and
   whether it reads S3 (`docs/agents/beads.md`). If your work changes
   how much an existing bead matters, or shows it done or moot, say so
   on that bead and change its priority.
2. **Run the gates** that "Build and test" asks for, with no new
   warnings. Never land a failure: fix it, or stop early and say why.
3. **Commit.** Everything on the bead's branch, the bead's id in each
   message, a note in the bead of what each commit does. `git status`
   is clean.
4. **Land.** Rebase onto main, test again, fast-forward main, and see
   main level with origin/main (`docs/agents/landing.md`).
5. **Record what git does not hold.** Runs in `../runs`, files on S3,
   cloud jobs and their clusters go in the bead's notes. A job still
   running has a collect bead.
6. **Write the closing note.** What was done, the results with their
   numbers and errors, where they live, and the commits on main.
7. **Close the bead.**
   `bd close fg-xxx --reason "landed in <commit>" --actor <worktree>`.
8. **Clean up** until 🟢's conditions hold ("Ending a message"): the
   branch deleted, no stash, stray file or unrecorded process of yours.
9. **Report.** Tell the user the bead's id and title, what was done,
   the test results, the commits landed on main, any concerns, and the
   beads you filed and priorities you changed, quoting the bead's
   notes. Recommend no bead to take up next and write no prompt for
   one. End with the light: 🟢 if steps 1 to 8 are all done and you
   need nothing, else 🔴 with what you need. Then stop and wait. Do not
   take another bead.

Stopping before the bead is done is landing too, on the branch rather
than on main. Do steps 1, 2, 3 and 5, then what "Your worktree" says
for stopping early, with a note of what is done and what is left in
place of the closing note. The report says the bead is unfinished; its
notes say what is left, so that whoever chooses it next resumes with
`git switch fg-xxx`.

## Runs and the cloud

- Training runs go in the shared `../runs`, never inside a worktree.
  Never rename a run. Every new cloud run id gets a row in
  `jobs/runs.tsv`.
- Before claiming a bead whose work reads S3 from your session, check
  that `aws s3 ls s3://fern-runs/` lists the bucket. If it does not, do
  not claim it.
- Every session may launch SkyPilot jobs, whatever its S3 access: never
  decline a launch for want of it. You may spend about $30 per session,
  all its jobs together, without asking. Estimate the cost first and put
  it in the bead's notes; ask the user before going over.
- An experiment is an epic labelled `experiment` with a document in
  `docs/experiments/`, and goes through design, launch, collect,
  measure and verdict beads (`docs/agents/experiments.md`).

## Build and test

    make            # build/fern
    make -j8 test   # build/test, the speedy goldens, the test/*.sh scripts
    make asan       # tests under ASan + UBSan
    make tsan       # tests under TSan
    make gcc        # build and unit tests under gcc 13 in docker, or local gcc
    make clean

`make test` runs `build/test`, the speedy goldens, and `test/smoke.sh`,
`gnubg-ports.sh`, `signals.sh`, `pbt-signals.sh`, `fingerprint.sh`,
`names.sh`, `launch.sh`, `rollout-launch.sh`, `sky-api.sh`,
`analysis.sh` and `agents-size.sh`, each unit test and each script a target of its own, so
that `make -j8 test` runs them at once; plain `make test` runs them one
after another. One after another they take about 2.5 min on an idle
i9-9880H laptop, and several times that on a loaded machine; `-j8`
about halves it, `rollout_file` setting the end. `make asan`
takes about 15 min and `make tsan` about 37 min: give the shell timeouts
to match.
README.md ("Building") explains the build: objects, flags, ccache.
`agents-size.sh` fails when this file passes 24 KiB, since Codex reads
no more than 32 KiB: move how-tos into `docs/agents/`, never the limit.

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
  Any session can launch it ("Runs and the cloud"): put the cost in the bead's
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

## Benchmarking

How to measure, and how to set fern beside gnubg and PureTD, is in
`docs/agents/benchmarking.md`. These rules define what is measured:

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
- Every claim of speed or strength comes with its error, its conditions
  and what makes it again. Compare runs at equal training hours
  (`timeline.tsv`), on a benchmark of their rules.

## Layout

README.md ("Layout") has a table of every source file and tool. Keep it
up to date when you add, remove or rename one.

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
- `src/gnubg.c` talks to gnubg as a separate program. Never link gnubg
  or copy its code into fern (`docs/licensing.md`).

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
