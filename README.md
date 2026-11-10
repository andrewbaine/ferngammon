# ferngammon

A backgammon engine in plain C, with no dependencies. So far: the rules, legal
move generation, the turn loop with the cube, a value net with TD self-play,
and a command reader for scripted training jobs. No match play yet.

Games are played under one of four rules: cubeless with gammons counting (the
default), double match point (no cube, gammons off), money play with the
Jacoby rule (gammons count only once the cube is turned), or cubeful with
gammons always counting. There are no beavers.

    make            # build/fern
    make test       # tests, including a scripted training job
    make asan       # tests under ASan and UBSan
    make tsan       # tests under TSan

`fern` reads commands, one per line, from stdin, `fern <file>` reads them from
a file, and `fern --exec <command>` runs one. A training job is a script:

    set doubling on
    set gammons jacoby
    set hidden 128,64
    set activation relu
    set episodes 2000000
    set threads 8
    set checkpoints /home/checkpoints
    train

`train` makes the checkpoints directory, which must not exist yet, and writes
`config.json` and the starting weights to it before the first game. It then
prints a line per checkpoint and writes `<games>.net` and `latest.net`.
`resume <dir>` continues a run from nothing but its directory: the settings
come from `config.json` (threads excepted, since that belongs to the machine)
and the weights from `latest.net`. To extend a finished run, raise `episodes`
in `config.json` and resume. SIGINT or SIGTERM makes training checkpoint and
stop. `load <file>` sets up `play` against a net, or starts a new run from its
weights. `help` lists the rest: `save`, `selfplay`, `bench`, `show`, `moves`.
The rules are two settings: `doubling on|off` and `gammons on|off|jacoby`.

Positions use gnubg's position ID format; the start is `4HPwATDgc/ABMA`.

## Layout

| File            | What it does                                        |
| --------------- | --------------------------------------------------- |
| `src/state.*`   | Game state, successors, pips, win value, IDs, diagram |
| `src/expand.*`  | Every successor of one roll, or of all 21           |
| `src/game.*`    | Rules, opening roll, cube actions, turn loop, scoring |
| `src/net.*`     | Value net, thread pool, one ply of TD self-play     |
| `src/rng.h`     | Seeded PCG32 and unbiased dice                      |
| `src/main.c`    | Command reader: scripts, training jobs, the prompt  |

## The one idea

A `GameState` (`src/state.h`) is 32 aligned bytes and is the only position type:
26 signed bytes of checkers, then turn, cube position, whether a double is
available, and how many times the cube has been turned (the cube stands at
`1 << cube_turns`). The last 2 bytes are reserved.

`checkers` is always from the side of the player on turn. `checkers[25]` is
that player's bar, `checkers[1..24]` the points, and `checkers[0]` the
opponent's bar. Positive counts are theirs, negative the opponent's. `turn` and
`cube` are absolute.

Nothing else knows about colours: code is only ever written for "the player on
turn". `expand` returns complete successor states with the turn already handed
over, and a pass is `state_next`. The bars sit at the ends of the array, so
entering is a move from 25 and bearing off is a move to 0 or below. Borne-off
checkers are not stored, so `memcmp` is state equality.

## Generating successors

`expand` does the work of one Bellman backup: every legal successor of all 21
rolls, each distinct state once, as a batch for an evaluator. Each roll has a
range of plays, each play points at a state, and a roll with no legal play has
one play, the pass. `expand_roll` does the same for one roll, for a game that
is only being played.

Successors are built by vector addition. Flipping is linear, so the parent is
flipped once and each step adds a change from a table built per position. The
masks of blocked points are also built once, since hits only remove blots and
nothing can become blocked during a turn. One hash table removes duplicates
both within a roll and across rolls.

The vector code uses compiler vector extensions rather than intrinsics, so it
needs GCC or Clang but no particular CPU. The default `-march=native` makes the
binary specific to the machine that built it.

## The cube

Equity is always for the player on turn with the cube at 1. The cube's level is
not part of any evaluation: `cube_turns` rides along in the state and scales
the final score. Its position is, because under cubeful rules the value of a
position includes the double the player on turn may offer.

The decisions are the usual comparisons. Let `hold` be the equity without
doubling and `owned` the equity of the same position with the cube in the
opponent's hands. The opponent takes a double when `2 * owned < 1`, since a
drop costs them a point, and the player doubles when what the opponent would
concede, `min(1, 2 * owned)`, beats `hold`. In training both equities come from
one-ply backups over the same successors, so a cubeful ply evaluates them twice
whenever a double is possible, and the position with the cube turned is trained
as well: a net that knows it can decide the cube without a search. The cube
stops at 4096.

Jacoby changes only the terminal value: a win with the cube still centered is
one point. The net sees the cube's position, so it can learn that a gammon is
worth nothing until the cube is turned, which is the whole of the rule.

## The net

The input is a table: each of the 26 checker counts, and the cube's position,
selects a learned vector of the first hidden layer's width, and the vectors are
added. Then dense layers and one linear output, the equity. `set hidden` gives
the widths and `set activation` the activations, `relu`, `sigmoid` or `tanh`,
one per layer or one for all. Widths are multiples of 16 so that every row
starts on a vector boundary at either lane width. The default is 128,64 relu.

Each layer is computed a block of up to 8 vectors of outputs at a time, with
the sums in registers and one broadcast input per step, which is where the
time goes. The sigmoid and tanh use a vector exponential good to about 1e-7.

## Training

A ply of self-play expands all 21 rolls, evaluates the successors across a pool
of threads, then chooses the move, updates the weights and plays on one thread.
There is one game and one set of weights, so a run with a seed gives the same
weights at any thread count. Threads divide the states; vector code handles one
state's neurons at a time. Set the vector width with `-DNET_LANES=16` for
AVX-512.

## Checkpoints

A checkpoint is a small header (rules, layer sizes, games trained) and the
weights as plain floats, written to a temporary file and renamed into place.
The float order does not depend on `NET_LANES`, so a checkpoint from an AVX2
build loads on an AVX-512 or arm64 one. Resuming continues the game count;
the dice differ from an uninterrupted run, which is fine for training.

## Testing

`test/test.c` has hand-checked rule cases, invariants, and a golden digest of
the generator's output. `test/reference.c` is a plain one-roll generator kept
only for testing, and `expand` must match it play for play and in the same
order, on random games and on odd boards. The digest was captured from a build
that matched gnubg's `GenerateMoves` directly, and `expand` reproduces it. If
the digest changes, the generator's behaviour has changed.

`make test` takes about 15 seconds.
