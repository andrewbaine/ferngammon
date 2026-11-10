# AGENTS.md

ferngammon is a backgammon engine in plain C11 with no dependencies: rules,
move generation, the cube, a TD-trained value net, and a command reader
(`fern`). Read `README.md` first. It is the design document and explains the
state layout, the cube maths, the net and the checkpoint format.

## Build and test

    make            # build/fern
    make test       # build/test plus test/smoke.sh, about 15 s
    make asan       # tests under ASan + UBSan
    make tsan       # tests under TSan
    make clean

- Run `make test` after every change. Also run `make asan` after changes to
  `expand.c`, `state.c` or `net.c`, and `make tsan` after changes to the thread
  pool or `net_pool_eval`.
- The build must stay free of warnings under `-Wall -Wextra -Wpedantic`.
- The code needs GCC or Clang because it uses vector extensions
  (`__attribute__((vector_size))`), not intrinsics. Do not add intrinsics or
  any `#include <immintrin.h>`-style code that ties it to one CPU.
- `-march=native` is the default, so binaries only run on the machine that
  built them. `-DNET_LANES=16` targets AVX-512. The default is 8.
- Everything under `build/` is generated and gitignored.

## Layout

| Path               | Contents                                              |
| ------------------ | ----------------------------------------------------- |
| `src/state.*`      | `GameState`, flipping, pips, win value, gnubg IDs, diagram |
| `src/expand.*`     | Every legal successor of one roll or all 21           |
| `src/game.*`       | Rules variants, opening roll, cube actions, turn loop |
| `src/net.*`        | Value net, thread pool, TD self-play ply, checkpoints |
| `src/rng.h`        | PCG32 and unbiased dice                               |
| `src/main.c`       | Command reader (`set`, `train`, `resume`, `play`, ...) |
| `test/test.c`      | Unit tests, invariants, golden digest                 |
| `test/reference.*` | Plain one-roll move generator, used only as an oracle |
| `test/smoke.sh`    | End-to-end scripted training job against `build/fern` |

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
  threads. `test_net_threads` checks this.
- **The checkpoint float order does not depend on `NET_LANES`.** Files must
  stay portable between AVX2, AVX-512 and arm64 builds. Checkpoints are written
  to a temporary file and renamed into place. Keep that.
- Hidden widths are positive multiples of 16 (`NET_WIDTH_STEP`), so that rows
  stay vector-aligned.
- Position IDs use gnubg's format. The start position is `4HPwATDgc/ABMA`.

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
- Keep the project dependency-free: only libc and pthreads.

## Tests

- Add rule cases to `test/test.c` with the `EXPECT(state, d1, d2, "plays|...")`
  and `CHECK(cond)` macros, and register new `test_*` functions in `main`.
- New `fern` commands or settings need a check in `test/smoke.sh`, including
  the error message (`line N: ...`) for bad input. Scripts stop at their
  first error.
- When you change `README.md`, `fern`'s `HELP` text or `config.json` keys,
  keep all three consistent.
