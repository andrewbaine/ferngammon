# AGENTS.md

ferngammon is a backgammon engine in plain C11 with no dependencies: rules,
move generation, the cube, a TD-trained value net, and a command reader
(`fern`). Read `README.md` first. It is the design document and explains the
state layout, the cube maths, the net and the checkpoint format.

## Your worktree

You are started in a git worktree of your own, beside the others in
`ferngammon/`, and `main/` is the worktree of main. The worktree is the
session's: aoe makes it before you start and removes it after. Never add,
move or remove a worktree, and never edit, build or commit in another
one, `main/` included: a pre-commit hook refuses commits on main. Keep
searches inside your own worktree; `..` holds other branches and the runs.

Each issue gets a branch of its own, named after it, made from main
inside your worktree. Work on one issue at a time: claim it, branch,
land, close, and only then take the next.

    bd update fg-xxx --claim
    git switch -c fg-xxx main         # git switch fg-xxx to resume one
    ...                               # commit, land (below)
    bd close fg-xxx --reason "landed in <commit>"

A small fix with no issue gets a short branch named for what it does.
Switch only from a clean tree whose branch has landed or is left for
later. Commit on the issue's branch, each commit passing `make test`.

You land your own work. Merges to main are fast-forward only, so main's
history is a straight line of commits that each passed `make test`. Land
when the work is done, or when a piece of it stands on its own and is
worth having on main; passing tests alone is not a reason to land.
Rebase onto main, check `make test` still passes there, and fast-forward
main:

    git rebase main
    make test
    git -C ../main merge --ff-only <branch>

If the merge fails, main has moved on: rebase again and retry. Never use
`--no-ff` or a plain merge that would make a merge commit. Once the
issue's work has all landed, close it and delete its branch
(`git branch -d fg-xxx`, which refuses a branch that has not landed;
do not force it).

If you stop before an issue is done, leave it where the next agent can
find it: commit what you have on its branch (it need not land), record
what is done and what is left with `bd update fg-xxx --append-notes`,
and `bd unclaim fg-xxx` if you are giving it up. The branch name is the
issue id, so whoever takes it next resumes with `git switch fg-xxx` in
their own worktree.

## Runs

- Training runs go in the shared `ferngammon/runs/`, which is `../runs`
  from a worktree, so a run outlives the worktree that started it.
  `set checkpoints ../runs/<name>`. Never put runs inside a worktree.
- Cloud runs are launched by `tools/sky/launch.sh` and named as README.md
  says ("Run names"). Give every new id a row in `jobs/runs.tsv`, saying
  what the arm is and what tells it from its siblings: launch.sh refuses
  an arm whose row is missing or disagrees.

## Issues

Work is tracked with beads (`bd`), not in markdown TODO lists or comments.
The database is `ferngammon/.beads/`, an embedded Dolt store outside git,
with the prefix `fg`. `bd` finds it from any worktree, so every worktree
sees the same issues. Never run `bd init` in a worktree. Run `bd prime` at
the start of a session for the full command reference.

    bd ready                          # open issues with no blockers
    bd show fg-xxx                    # one issue and its dependencies
    bd create "title" -t task -p 2 -d "why, and what is to be done"
    bd update fg-xxx --claim          # take it before starting work
    bd close fg-xxx --reason "..."    # when its branch has landed
    bd dep add fg-xxx fg-yyy          # fg-xxx waits on fg-yyy

- Priorities are 0 to 4 (0 critical, 4 backlog). Types are `bug`,
  `feature`, `task`, `epic` and `chore`.
- Make an issue before writing code for anything beyond a small fix, and
  name its branch after its id, as "Your worktree" above says. Put the
  issue id in the commit message that closes it.
- File what you find but will not fix now as a new issue, rather than a
  comment in the code or more commits on the branch you are on.
- Do not install bd's git hooks (`bd hooks install`): they would replace
  `tools/hooks/pre-commit`, and the embedded store needs no sync.

## Build and test

    make            # build/fern
    make test       # build/test, the speedy goldens, test/smoke.sh
    make asan       # tests under ASan + UBSan
    make tsan       # tests under TSan
    make clean

`make test` takes about 100 s: `build/test` about 30 s and `test/smoke.sh`
about 70 s, most of it in the smoke test's one cubeful training job.
README.md ("Building") explains the build: objects, flags, ccache.

- Run `make test` after every change. Also run `make asan` after changes to
  `expand.c`, `state.c` or `net.c`, and `make tsan` after changes to the thread
  pool, `net_pool_eval`, `lockstep.c`, `lookahead.c` or `match_play`.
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
  `tools/gnubg/run.sh` and `score.py`, its choices kept beside the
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
  word, and its board. Check new behaviour against gnubg itself, which runs
  as `docker run -it andrewbaine/gnubg`; piping a script into
  `docker run -i --rm andrewbaine/gnubg` works for most commands.
