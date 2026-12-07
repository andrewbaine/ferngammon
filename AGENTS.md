# AGENTS.md

ferngammon is a backgammon engine in plain C11 with no dependencies: rules,
move generation, the cube, a TD-trained value net, and a command reader
(`fern`). Read `README.md` first. It is the design document and explains the
state layout, the cube maths, the net and the checkpoint format.

## Worktrees

All development happens in git worktrees. The checkout is a bare repository
with one worktree per branch:

    ferngammon/
      .bare/        the repository (bare)
      .git          "gitdir: ./.bare", so git works from the top level too
      main/         the worktree of main
      <branch>/     a worktree per branch in progress
      runs/         training runs, shared by every worktree (not in git)
      .beads/       the issue tracker, shared by every worktree (not in git)

- Never edit or commit in `main/`. Make your own worktree, next to `main/`,
  from an up-to-date main:

      cd ferngammon
      git worktree add <name> -b <name> main
      cd <name>

- Merges to main are fast-forward only: no merge commits, so main's
  history is a straight line of commits that each passed `make test`.
  When your branch is done and `make test` passes in it, rebase it onto
  main, then fast-forward main from the `main/` worktree:

      git rebase main                       # in your worktree
      git -C ../main merge --ff-only <name> # fails unless a fast-forward
      git worktree remove <name>            # from the top level, then
      git branch -d <name>

  If the merge fails, main has moved on: rebase again and retry. Never
  use `--no-ff` or a plain merge that would make a merge commit.
  Don't remove a worktree from inside it: the agent there loses its
  working directory.
- Once per clone, from any worktree, set up what enforces this. Both live
  in the repository's shared config and hooks, so every worktree gets them:

      git config branch.main.mergeoptions --ff-only  # any merge into main
      sh tools/install-hooks.sh                      # the pre-commit hook

  The first makes even a plain `git merge` into main fast-forward only.
  The hook refuses commits made on main; the one that runs is the copy in
  the committing worktree's `tools/hooks/`. `git commit --no-verify` gets
  past it, for repairing main by hand only.
- A branch can be checked out in only one worktree at a time.
- Cloud runs launched by `tools/sky/launch.sh` with an id are named
  `<rules>-<id>-<parent>-<op><shape>-<backup>-s<k>`, as
  `cbf-dkpbla-qocrihs1-d999-x-s1`: rules `dmp`, `cbl`, `cbf` or `jac`; a
  six-letter id; the parent's id and seed, or `root`; `d`eepened (a layer
  before the output), `w`idened, `c`ontinued or `n`ew; the shape, a hex
  digit a hidden layer, its width's log 2 (`99` is 512,512, `AA`
  1024,1024); the backups, `s`ampled, se`x`tet, `b`ellman, with the
  train ply after `b` when not 0 (`xb1`).
  `tools/sky/names.sh` defines them. Every id has a row in
  `jobs/runs.tsv`, which says what the arm is and what tells it from its
  siblings; launch.sh refuses an arm whose row is missing or disagrees.
  Arms without an id are named `<arm>-<shape>-s<k>`, and runs before
  2026-12-05 `<arm>-s<k>`.
- Training runs go in the shared `ferngammon/runs/`, which is `../runs`
  from a worktree, so a run outlives the worktree that started it.
  `set checkpoints ../runs/<name>`. Never put runs inside a worktree.
- Issues live in the shared `ferngammon/.beads/` (see Issues below), so
  every worktree sees the same ones. Never run `bd init` in a worktree.
- Each worktree has its own `build/`. Objects go through ccache (see below),
  so a fresh worktree builds from the cache in about a second.

## Issues

Work is tracked with beads (`bd`), not in markdown TODO lists or comments.
The database is `ferngammon/.beads/`, an embedded Dolt store outside git,
with the prefix `fg`. `bd` finds it from any worktree. Run `bd prime` at the
start of a session for the full command reference.

    bd ready                          # open issues with no blockers
    bd show fg-xxx                    # one issue and its dependencies
    bd create "title" -t task -p 2 -d "why, and what is to be done"
    bd update fg-xxx --claim          # take it before starting work
    bd close fg-xxx --reason "..."    # when its branch has landed
    bd dep add fg-xxx fg-yyy          # fg-xxx waits on fg-yyy

- Priorities are 0 to 4 (0 critical, 4 backlog). Types are `bug`,
  `feature`, `task`, `epic` and `chore`.
- Make an issue before writing code for anything beyond a small fix, and
  name the branch after it where that reads well. Put the issue id in the
  commit message that closes it.
- File what you find but will not fix now as a new issue, rather than a
  comment in the code.
- Do not install bd's git hooks (`bd hooks install`): they would replace
  `tools/hooks/pre-commit`, and the embedded store needs no sync.

## Build and test

    make            # build/fern
    make test       # build/test, the speedy goldens, test/smoke.sh
    make asan       # tests under ASan + UBSan
    make tsan       # tests under TSan
    make clean

`make -j8` builds in parallel. `make test` takes about 100 s: `build/test`
about 30 s and `test/smoke.sh` about 70 s, most of it in the smoke test's
one cubeful training job.

- Run `make test` after every change. Also run `make asan` after changes to
  `expand.c`, `state.c` or `net.c`, and `make tsan` after changes to the thread
  pool, `net_pool_eval`, `lockstep.c`, `lookahead.c` or `match_play`.
- The build must stay free of warnings under `-Wall -Wextra -Wpedantic`.
- The code needs GCC or Clang because it uses vector extensions
  (`__attribute__((vector_size))`), not intrinsics. Do not add intrinsics or
  any `#include <immintrin.h>`-style code that ties it to one CPU.
- `-march=native` is the default, so binaries only run on the machine that
  built them. `-DNET_LANES=16` targets AVX-512. The default is 8.
- `FPFLAGS` (default `-ffp-contract=fast`) is kept apart from `CFLAGS`, so
  a build that sets its own `CFLAGS` still fuses multiply-adds. gcc without
  it runs the net at half the speed. Rollouts record it in `build-cc`.
- Everything under `build/` is generated and gitignored. Each source
  compiles to its own object under `build/obj/`, `build/asan/` or
  `build/tsan/`, so a change rebuilds only what it touches, header changes
  included (`-MMD`).
- Objects go through ccache when it is on the PATH, and every worktree
  shares the one cache. Debug info would record each worktree's path and so
  miss the cache, so the Makefile maps the source directory to `.` with
  `-fdebug-prefix-map`, always twice (as make and as the shell see it, which
  differ under a symlink). Keep the map flags the same in every worktree, or
  the cache stops being shared. `make CCACHE=` builds without ccache.

## Layout

| Path               | Contents                                              |
| ------------------ | ----------------------------------------------------- |
| `src/state.*`      | `GameState`, flipping, pips, win value, gnubg IDs     |
| `src/expand.*`     | Every legal successor of one roll or all 21; play notation |
| `src/game.*`       | Rules variants, opening roll, cube actions, turn loop |
| `src/net.*`        | Value net, thread pool, TD self-play ply, checkpoints |
| `src/encode.*`     | Speedy's tesauro input encoding                       |
| `src/table.*`      | The game at the prompt, gnubg's commands and board    |
| `src/gui.*`        | `gui`: the prompt in a browser over an SVG board; `gui.html` is the page |
| `src/match.*`      | Two engines head to head on paired dice (`match`, `compare`) |
| `src/gnubg.*`      | gnubg as a side of a match, over its external player socket |
| `src/puretd.*`     | PureTD's nets as a side, decided as its C API does    |
| `src/pubeval.*`    | Tesauro's pubeval as a side                           |
| `src/bench.*`      | Rollout benchmark files, fernbm 2 (`docs/rollouts.md`) |
| `src/bearoff.*`    | Bearoff databases: exact values of races of C checkers on P points |
| `src/search.*`     | The n-ply search, cube decided at every node          |
| `src/sample.*`     | Self-play that writes the hard decisions (`sample`)   |
| `src/rollout.*`    | Rollouts of a sample's decisions (`rollout`)          |
| `src/score.*`      | An engine's loss on a benchmark (`score`)             |
| `src/noise.*`      | How noisy a net's TD gradient is (`noise`)            |
| `src/lockstep.*`   | Self-play of S games a ply at a time (`set slots`)    |
| `src/lookahead.*`  | The n-ply search batched by tree level (`train ply`)  |
| `src/gpu.*`        | Values and learner on a GPU, under `make CUDA=1`      |
| `src/rng.h`        | PCG32 and unbiased dice                               |
| `src/log.*`        | `log_line`: timestamped log lines                     |
| `src/main.c`       | Command reader (`set`, `train`, `resume`, the game)   |
| `test/test.c`      | Unit tests, invariants, golden digest                 |
| `test/reference.*` | Plain one-roll move generator, used only as an oracle |
| `test/successors.c` | Successor goldens from speedy (`test/data/`)       |
| `tools/embed.c`    | A file as a C array: how `gui.html` gets into `fern` |
| `tools/hooks/`     | Git hooks; `tools/install-hooks.sh` installs them     |
| `tools/sky/rollout*` | Rollout shards as SkyPilot spot jobs (`docs/rollouts.md`) |
| `tools/sky/sample*` | A rollout's sample as a SkyPilot spot job (`docs/rollouts.md`) |
| `tools/sky/stages*` | A curriculum of runs as one SkyPilot spot job        |
| `tools/sky/chart.sh` | An experiment's losses by training hour, as a chart |
| `tools/sky/names.sh` | Run names; `jobs/runs.tsv`, every id and what it is |
| `tools/sky/bearoff*` | Bearoff database builds as SkyPilot spot jobs |
| `tools/pbt.sh`     | Population based training of the rates, driving fern  |
| `tools/gnubg/`     | gnubg's loss on a benchmark, scored as `score` scores a net |
| `tools/puretd-export.py` | A PureTD checkpoint as the export `puretd:` reads, without torch |
| `jobs/`            | Training jobs, run from a worktree into `../runs/`    |
| `test/smoke.sh`    | End-to-end scripted training job against `build/fern` |

## Benchmarking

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
- The game at the prompt copies gnubg: its commands, its messages word for
  word, and its board. Check new behaviour against gnubg itself, which runs
  as `docker run -it andrewbaine/gnubg`; piping a script into
  `docker run -i --rm andrewbaine/gnubg` works for most commands.
