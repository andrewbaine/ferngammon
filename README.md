# ferngammon

A backgammon engine in plain C, with no dependencies. So far: the rules, legal
move generation, the turn loop with the cube, a value net with TD self-play,
and a command reader for scripted training jobs. No match play yet.

Games are played under one of four rules: cubeless with gammons counting (the
default), double match point (no cube, gammons off), money play with the
Jacoby rule (gammons count only once the cube is turned), or cubeful with
gammons always counting. There are no beavers.

**Measure first.** Every change to fern is kept or dropped on a number:
how fast it trains and plays, or how well its nets decide. A number
without its error, its conditions and a way to make it again is not a
measurement, and a claim without one is not a result. "Measuring" below
says how each is taken and when a difference is real.

    make            # build/fern
    make test       # tests, including a scripted training job
    make asan       # tests under ASan and UBSan
    make tsan       # tests under TSan

`fern` reads commands, one per line, from stdin. At a terminal it gives a
prompt with line editing, if libedit was found at build time (macOS has it;
on Linux it is libedit-dev; `make LIBEDIT=` builds without). Commands typed there are kept in
`~/.fern_history`, or the file `FERN_HISTORY` names, so the up arrow recalls
them in later sessions too. `fern <file>` reads commands from a file, and
`fern --exec <command>` runs one. A training job is a script:

    set cube use on
    set jacoby on
    set hidden 128,64
    set activation relu
    set episodes 2000000
    set threads 8
    set checkpoints /home/checkpoints
    train

Every log line, on stdout or stderr, starts with the local time in ISO 8601,
such as `2026-11-11T10:54:55-0500`: training progress, `loaded`, `bench`,
`selfplay`, and every error and warning. Output that is data (`moves`,
`help`) and the game at the prompt are not log lines.

`train` makes the checkpoints directory, which must not exist yet, and writes
`config.json` and the starting weights to it before the first game. It then
prints a line per checkpoint and writes `<games>.net` and `latest.net`.
`resume <dir>` continues a run from nothing but its directory: the settings
come from `config.json` (threads excepted, since that belongs to the machine)
and the weights from `latest.net`. The JSON must be complete and have no
duplicate or unknown keys; the checkpoint's rules, encoding, widths and
activations must match it. A failed resume leaves the live net and settings
unchanged. To extend a finished run, raise `episodes` in `config.json` and
resume. SIGINT or SIGTERM makes training checkpoint after its current ply
and stop. Match and sampling jobs cancel between plies, discarding incomplete
results. A signal stops further script commands and exits with `128 + signal`
(130 for SIGINT, 143 for SIGTERM). At the interactive prompt, Ctrl-C instead
returns to the prompt; SIGTERM still exits. `load weights <file>` gives the game at the prompt a net to play and
hint with, or starts a new run from its weights. `help` lists the rest:
`save weights`, `selfplay`, `bench`, `match`, `moves`, and the game's commands.

`match <a> <b> <games> [<every>]` plays two engines against each other
and prints a log line of a's points per game, its standard error, and a's
share of wins. Three more say where the points came from: for each side,
the games it won by a drop, a single game, a gammon and a backgammon,
each with its points over all the games; and a's points a game from the
games where the cube was turned. With `<every>`, a long match also logs the same figures for
the games finished so far after each `<every>` of them, with the time an
even pace leaves. Those are the pairs that happen to have finished first,
so they vary with the thread count; the final line does not. Games come in pairs on the same dice with the sides swapped, so most
of the luck cancels: an engine against itself scores exactly 0, and 4000
games measure a difference to about 0.02 points. The dice come from
`seed`; the games are split across `threads` without changing the result.
A side is a fern checkpoint or one of the reference engines below. Two
nets must be of the same rules, and the match is played under them; with
no fern net in it, under the session's.

### Reference engines

A net's strength means most against engines others know. `match` plays
three, each as its own decisions would have it at the depth given, so
that fern's numbers can be set beside published ones.

- `gnubg`, or `gnubg:<plies>` for 0 to 7 plies (default 0): GNU
  Backgammon, run as a program of its own through its external player
  interface (`src/gnubg.c`). Each thread starts a `gnubg -t -q -r` that
  serves a socket on the loopback, and fern sends it a FIBS board line
  per decision; it answers with its play, or double or roll, or take or
  drop, decided by its own nets, move filters and cube logic. Nothing of
  gnubg is in fern. Cubeless, jacoby and cubeful games are money play
  (cubeless with the cube off and gnubg's cubeless move choice); dmp is a
  1-point match. No beavers, no Crawford. `set gnubg <path>` names the
  program if it is not `gnubg` on the PATH; any 1.07 or later works.
  0-ply runs at about 0.6 ms a decision. gnubg at 0-ply plays the same
  for the same dice every time, so the match is as reproducible as one
  between nets.
- `puretd:<export>`: a net of PureTD (Alex Strehl's, MIT), the other
  open-source engine trained by self-play alone, and the one fern is
  most like. `src/puretd.c` runs its nets and decides as its C API
  does at 0-ply: its perspective196 encoding, the play its net likes
  least for the opponent, and its money cube, which doubles when twice
  the value with the cube turned beats holding, and takes when that is
  at most 1. Checked against PureTD's own library on positions of random
  games, the values agree to 1e-5 and every move and cube decision is
  the same, but for exact ties, which the two break in their own orders.
  Its dmp nets play dmp, its cubeless and prob5 nets cubeless, and its
  cubeful nets jacoby or cubeful. A net is read from PureTD's flat export,
  which `tools/puretd-export.py` makes from a checkpoint with nothing but
  Python's standard library, or PureTD's own `export_weights.py` with
  torch, which writes the same format:

      python3 -I tools/puretd-export.py \
          ../../puretd/best_models/cubeful_money_512_512_256_256.pt \
          ../runs/puretd/cubeful-4l.bin

  `load weights puretd:<export>` makes one the session's net, so that it
  plays at the prompt, hints, samples and rolls out benchmarks of its own,
  and is scored, with fern's search and rollouts on its values: an
  equity for the player on turn at cube 1 (2 P(win) - 1 for a dmp net),
  with its cube decision input set where that player may double, as
  PureTD sets it. It takes the session's rules if it plays them, else
  its own (a cubeful export jacoby, as PureTD's were trained). The cube
  is then decided by fern's 0-ply rule on its values, which differs from
  PureTD's own only at exact ties (it takes at 1, fern drops) and in
  jacoby's too-good doubles from the centre; and it gives successors its
  cube input without fern's cube cap. A benchmark made so names it
  `net.file puretd:<export>`, `net.encoding puretd`, and `net.hash` hashes
  the export's bytes. With no weights of fern's it cannot be trained,
  grown, saved, put on the GPU or measured by `noise`. Its forward pass is
  PureTD's, one position at a time: about 40,000 values a second on one
  laptop core at 512,512,256,256, against 100,000 for fern's batched
  512,512, so its rollouts take about 2.5 times as long.

- `pubeval`: Tesauro's linear benchmark of 1993, the opponent of much of
  the published work since TD-Gammon (`src/pubeval.c`). It plays the
  checkers only: it never doubles and always takes. A weak yardstick, but
  the one with the longest record, and it costs nothing.

As a check of the plumbing, PureTD's 4-layer cubeful net scores +0.067
(se 0.019) a game against gnubg 0-ply here over 20,000 jacoby games, and
its prob5 net +0.058 (se 0.009) cubeless; PureTD reports +0.097 and
+0.049, by a luck-adjusted estimator over 400,000 games. gnubg 0-ply
beats pubeval by about 0.6 points a game.

The four rules make a curriculum, each adding to what the one before must
learn: dmp (the chance of winning), cubeless (gammons too), cubeful (the
cube's position), jacoby (gammons that count only once the cube is turned).
`train` may start from a loaded net of an earlier stage, with the same
encoding: the run counts its games from 0, and `config.json` records the
checkpoint it came from as `from` and `from games`. Moving on to the cube,
the inputs of an owned cube start with the centered cube's trained weights,
since a net trained without the cube has never seen them. `jobs/` has a job
per stage, `dmp128`, `cubeless128`, `cubeful128` and `jacoby128`, each
writing a `-tes` run so that it does not collide with the retired
tesauro+derived runs of the same name in `../runs/`.

Once a net beats the random mover every time, the probe in the progress
lines stops saying anything. It plays 200 games at each checkpoint on the
training threads, each game on its own dice, so its figures are the same
at any thread count. `compare <file|dir> <n> [games]` plays a
checkpoint against the `n` numbered checkpoints before it in its directory,
newest first, or a run's newest when given the directory, 10000 games each
by default. Games are in pairs on the same dice with the sides swapped, so
much of the luck cancels; each line gives the head's win rate and points
per game, with the standard error measured from the pairs. The dice come
from `seed`, the work is spread over `threads`, and the result does not
depend on the thread count. The session's loaded net is left alone.
The rules are three settings, each `on` or `off`: `cube use` (default off),
`gammons` (default on) and `jacoby` (default off), which needs the other two.
The cube with gammons off is not a game.

The game is played at the prompt as in gnubg, under the session's rules, with
gnubg's commands and gnubg's words: `new game` (or `new session`, which also
clears the score), `roll`, `move 13/8 6/5` or just `13/8 6/5` (and in
the bearoff `3 2` for `3/off 2/off`), `double`, `take`, `drop`, `play` to
make the computer move, `end game` to let it play out the game,
`resign` (`single`, `gammon` or `backgammon`, a single game if not said)
to offer to end it for that many points times the cube, answered by
`accept` or `reject` (`agree` and `decline` answer only a resignation),
and `hint`, which before a resignation is answered says whether to accept
it. A resignation scores what the same win at the end would: under
jacoby with the cube in the middle a gammon is a single game, as gnubg's
`hint` values it, though gnubg 1.08 then scores it 2 points. You are X, gnubg's player 1, at the bottom; fern is
O, player 0, playing the loaded net, which must have been trained under the
session's rules. With no net loaded, O picks a legal play at random, never
doubles, always takes and accepts every resignation, and `hint` is
refused. With one, fern accepts a resignation worth at least what the net
expects of the game at 0-ply, as `hint` shows it. `set player` makes either
side human or fern, or renames it; `set board`, `set turn`, `set dice` and
`set cube` set up a position; `show board`, `pipcount`, `cube`, `dice`,
`turn`, `score` and `player` report. The prompt says whose turn it is, as
`(name)`, or `(No game)`. The board is gnubg's, Match ID included, and each
play and cube action is told on a line of its own, as gnubg tells them. A
refused command is told the same way, and does not stop a script. A new game
starts when one ends. There is no match play yet, and no beavers.

`hint` lists the net's plays for the roll, best first, with their equities;
before the roll it gives the cube decision. Both are at 0-ply, the net's
values of the positions each choice leads to, and labelled so as gnubg
labels the same thing.

`set tutor <threshold>` tells you, the moment you choose, of every choice
that loses that much equity or more by the loaded net: your play, double
or no double, take or drop. It says what the choice lost and what was
best, as in `Tutor (blunder): 13/9 8/7 loses 0.124; the best play was
13/9 24/23.`, and the game goes on. The threshold is a loss, from 0.001
to 3, or a level: `blunder` 0.08, `bad` 0.04 or `doubtful` 0.02, each
half the one above. A told choice is named by the worst level it reaches.
`set tutor off` (the default) stops it, and `show tutor` says how it is
set. Losses are the net's at 0-ply, the same as `hint` shows, so the
tutor is only as good as the net: without one fitting the game's rules it
says nothing. gnubg's tutor warns before a play and asks to confirm it;
fern's tells after, and does not stop the game. In the browser (`gui`)
the tutor's line also goes over the board until the next command.

Positions use gnubg's position ID format; the start is `4HPwATDgc/ABMA`.

`bearoff build <C> <P> <file>` solves a bearoff database under the
session's rules: the exact equity of every race in which each side has at
most `C` checkers left, all on its own points 1 to `P` (`P` at most 12, so
the sides never meet). `load bearoff <file>` puts it to use in the game at
the prompt, `hint` and `rollout`, which must be of its rules, and `unload
bearoff` takes it away. See
"Bearoff databases" below.

`sample <games> <out>` starts a rollout benchmark of the loaded net
(`docs/rollouts.md`): self-play at `set sample ply` (default 2) that writes
every hard decision it meets to `out`, a fernbm 2 sample file, and the games
that met each one to `out.games`. Both paths must be new: neither is ever
overwritten. Provenance is published first and the sample last, so a visible
sample always has its provenance. A move decision is hard when another play
is within `set sample delta` of the best at 0-ply, and a cube decision when
its 0-ply equities are within `set sample cube-delta` of a different action.
The file is the same at any thread count, and more games or wider deltas
only add to it. Sampling and rollouts require an unchanged loaded checkpoint;
after training or growing the net, save its weights and load that checkpoint
first, so the recorded hash identifies the weights actually used.

`rollout <sample> <out> [<i>/<k>]` rolls those decisions out with the same
net and writes the benchmark: every candidate, and no double against double
and take, played `set rollout games` times (a multiple of 1296, so the
first two rolls are every pair once) on the same dice, with the net's luck
taken out (`set rollout vr`) and optionally stopped after `set rollout
truncate` plies. Each record is appended when it is done, so running the
same again continues; `i/k` takes every k-th record from the i-th, for
shards. The result is the same at any thread count and in any shard.
`merge <out> <sample> <shard>...` joins the shards back in the sample's
order, and `tools/sky/rollout-launch.sh` runs the shards as SkyPilot spot
jobs (`docs/rollouts.md`).

`score <bench>` measures the loaded net, at `set score ply` for its moves
and its cube alike, against a
benchmark of its rules: the mean equity it gives up per decision, for moves,
doubles and takes, with standard errors over whole games when the sample's
provenance is beside the benchmark. `score <bench> <a.net> <b.net>`
compares two nets on the same decisions, with the much smaller error of
their paired difference; either may be `puretd:<export>`, a PureTD net
deciding as it does in play, at 0-ply. And `score-run <bench> <dir> [<every>]` scores a
run's checkpoints, each against the one before.

The loss at 0-ply, the default `set score ply 0`, is fern's key metric:
every model is benchmarked there first. Deeper scores may be shown beside
it, but not instead of it, since search hides a weak net. 0-ply means one
thing for every decision: look at the positions each choice leads to, as
the net values them, and take the best. The cube is no exception.

## Measuring

fern is built by experiment: a change of code, recipe or shape is worth
what it measurably buys. Two things are measured, speed and strength, and
both must be reliable (the same experiment gives the same number, within
a known error) and predictable (the error is known before the result, so
the size of a run can be chosen to resolve the difference sought).
Everything fern does is deterministic for a seed at any thread count, so
any number can be made again exactly but for the clock.

**Speed.** `bench <threads> [plies]` trains from random weights for a
fixed number of plies under the session's settings and logs plies a
second and where the time went. The work is the same every time, so only
the clock varies, and how much depends on the machine:

- One thread repeats closely: five runs of 256,256 Bellman on this
  laptop (i9-9880H) gave 1,099 to 1,107 plies/s, +/- 0.4%. Many threads
  on a shared machine do not: the same at 8 threads, with a load of 3,
  gave 4,143 to 4,953, +/- 9%. Time on an idle machine, or on a VM of
  one's own (`tools/sky/bench.sh`, `tools/sky/gpu-learn-rate.yaml`).
- Run each figure at least three times and give the median and the
  spread. Compare before and after on the same machine in the same
  sitting, alternating them, never against a figure from another day or
  another VM. The first run on a fresh VM can be low (the GPU table's
  warm-up).
- Give the conditions with the figure: the CPU or GPU, threads, shape,
  backup, cube, slots, `gpu`, and the commit. The build is part of them:
  `-march=native`, `NET_LANES`, and `FPFLAGS`, without which gcc runs
  the net at half speed. Rollouts record their build in `build-cc`.
- A speed-up must change no result: training, sampling and rollouts give
  the same bits as before, or the change says why not (`make test`).

Speed matters to strength because runs are compared at equal training
hours (`timeline.tsv`), not equal games: a faster trainer is a stronger
recipe if it learns as much a game.

**Strength.** The key measure is a net's loss at 0-ply on a rollout
benchmark of its rules, by `score` ("Benchmarks"): the equity it gives
up a decision against the rollout's best choice. 0-ply first, always;
search hides a weak net. A benchmark is only as fair as who made it:
its decisions come from one engine's self-play and its equities from
that engine's rollouts, so it favours that engine and its line of
training. So there are three kinds of judge, each stronger than the
last:

- the best benchmark of the rules, rolled out by fern's best net, which
  grades its own net and line up to 0.0005 high;
- fern's older benchmarks, from other lines of training;
- other engines' benchmarks: positions from PureTD's self-play rolled
  out by PureTD's 4-layer net of the rules (fg-7xk.5), and from gnubg's
  rolled out by gnubg (fg-7xk.2). These lean away from fern, so a lead
  there is a lead.

The error is known in advance. A net's loss on a benchmark of about
2,000 decisions has a standard error of 0.0002 to 0.0010; two nets
compared by `score <bench> <a> <b>` on the same decisions, a paired
error of 0.0002 to 0.0006. Training adds its own noise: checkpoints of
one run 25k games apart differ by more than the paired error, and twin
runs of another seed by up to 0.0005. So a difference is real when:

- it is paired, on the same benchmark, at 0-ply;
- it is at least two paired errors;
- it holds over several checkpoints (`tools/sky/score-hours.sh -k`) and
  over seeds;
- it has the same sign on every benchmark of the rules, the independent
  ones included.

In play, `match` gives points a game on paired dice. It is a game
result, beside the loss and never in place of it: 40,000 games resolve
about 0.013 points a game under money and 0.005 at dmp ("Against gnubg
and PureTD").

**Records.** Write down with every figure what makes it again: the
commit, the command or job, the seed, the nets by key and hash, and the
benchmark by name. A benchmark names its net by hash and its build in
its header, and its `.games` file gives errors over whole games; keep
both beside it in `s3://fern-runs/rollouts/`.

## Building

Everything under `build/` is generated. Each source compiles to its own
object under `build/obj/`, `build/asan/` or `build/tsan/`, so a change
rebuilds only what it touches, header changes included (`-MMD`).
`make -j8` builds in parallel.

The code uses compiler vector extensions (`__attribute__((vector_size))`)
rather than intrinsics, so it needs GCC or Clang but no particular CPU.
`-march=native` is the default, so a binary runs only on the machine that
built it. `-DNET_LANES=16` targets AVX-512; the default is 8.
`FPFLAGS` (default `-ffp-contract=fast`) is kept apart from `CFLAGS`, so a
build that sets its own `CFLAGS` still fuses multiply-adds: gcc without it
runs the net at half the speed. Rollouts record it in `build-cc`.

Objects go through ccache when it is on the PATH, and every worktree of
the repository shares the one cache, so a fresh worktree builds from it
in about a second. Debug info would record each worktree's path and so
miss the cache, so the Makefile maps the source directory to `.` with
`-fdebug-prefix-map`, twice, as make and as the shell see it, which differ
under a symlink. `make CCACHE=` builds without ccache.

## Layout

| Path               | Contents                                              |
| ------------------ | ----------------------------------------------------- |
| `src/state.*`      | `GameState`, flipping, pips, win value, gnubg IDs     |
| `src/expand.*`     | Every legal successor of one roll or all 21; play notation |
| `src/game.*`       | Rules, opening roll, cube actions, turn loop, scoring |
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
| `src/config.*`     | The flat JSON of a run's `config.json`                |
| `src/rng.h`        | Seeded PCG32 and unbiased dice                        |
| `src/log.*`        | `log_line`: log lines stamped with the local time     |
| `src/main.c`       | Command reader: scripts, training jobs, the prompt    |
| `test/test.c`      | Unit tests, invariants, golden digest                 |
| `test/reference.*` | Plain one-roll move generator, used only as an oracle |
| `test/successors.c` | Successor goldens from speedy (`test/data/`)         |
| `test/smoke.sh`    | End-to-end scripted training job against `build/fern` |
| `tools/embed.c`    | A file as a C array: how `gui.html` gets into `fern`  |
| `tools/hooks/`     | Git hooks; `tools/install-hooks.sh` installs them     |
| `tools/sky/launch.sh` | Training runs as SkyPilot spot jobs                |
| `tools/sky/names.sh` | Run names; `jobs/runs.tsv`, every id and what it is |
| `tools/sky/rollout*` | Rollout shards as SkyPilot spot jobs (`docs/rollouts.md`) |
| `tools/sky/sample*` | A rollout's sample as a SkyPilot spot job (`docs/rollouts.md`) |
| `tools/sky/stages*` | A curriculum of runs as one SkyPilot spot job       |
| `tools/sky/chart.sh` | An experiment's losses by training hour, as a chart |
| `tools/sky/bearoff*` | Bearoff database builds as SkyPilot spot jobs      |
| `tools/pbt.sh`     | Population based training of the rates, driving fern  |
| `tools/gnubg/`     | gnubg's loss on a benchmark, scored as `score` scores a net |
| `tools/puretd-export.py` | A PureTD checkpoint as the export `puretd:` reads, without torch |
| `jobs/`            | Training jobs, run from a worktree into `../runs/`    |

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

The decisions are the usual comparisons, made at 0-ply like every other
decision: by the net's values of the positions each choice leads to. Let
`hold` be the net's value of the same position with the double declined,
the same checkers and cube with no double available, and `owned` its value
with the cube turned and in the opponent's hands. Each is one of the cube's
five inputs. The opponent takes a double when `2 * owned < 1`, since a drop
costs them a point, and the player doubles when what the opponent would
concede, `min(1, 2 * owned)`, beats `hold`. The cube stops at 4096.

Training makes the same decision and trains it toward the value of the
action taken: `hold` if it holds, `2 * owned` if it doubles and is taken,
and 1 if it doubles and is dropped, as PureTD does. A drop ends the game;
otherwise the turn goes on from the position the action left, which is
trained like any other, by the run's backup. So the net learns `hold` and
`owned` from the turns that reach them, and every backup stays as cheap
under the cube as without it.

The cube was once decided at 1-ply, from backups over all 21 rolls,
while the moves were chosen at 0-ply. That split each turn between two
depths, gave every net a second way to decide that no other decision had,
and left the inputs of the declined double untrained. It is gone. The rule
now is that a turn is decided at one depth, its cube with its play:
training, play, `hint`, `sample`, `rollout` and `score` at 0-ply all decide
the cube at 0-ply, and at n-ply, as `sample` and `score` search, decide it
at n-ply. Training at n-ply decides the cube at n-ply.
Runs since are `config.json` version 3. `resume` refuses a cubeful run
from before, or any run whose `config.json` says `"cube ply"`, since its
cube was trained the other way; its checkpoints still load, and a new run
can start from one. A run without the cube resumes, as nothing changed for
it. Nets trained at 1-ply play the cube badly at 0-ply, and benchmarks of
version 1 (`fernbm 1`), whose cube was decided at 1-ply, are refused.

The pilot that settled it, `jobs/sky/cube0.sh`, trained one net from the
same cubeless start each way for 8 hours. At 0-ply the net trained at
0-ply lost a third or less of what the one trained at 1-ply lost on
doubles, and about 0.0095 against 0.0127 over all decisions, on three
cubeful benchmarks sampled by different nets. With no backups at the
cube it also played 3.7 times as many games.

Jacoby changes only the terminal value: a win with the cube still centered is
one point. The net sees the cube's position, so it can learn that a gammon is
worth nothing until the cube is turned, which is the whole of the rule.

## The net

The input is the sibling project speedy's `tesauro` encoding, followed by 5
inputs for the cube's position: 196 features, a Tesauro-style block of 8 per
point, the two bars, then each side's borne-off count / 15, as speedy's
`TesauroEncoder` has them (`src/encode.c`). `set encoding tesauro` names it;
it is the only one, and the default.

The first layer is a dense layer over the features that are not zero, about
20 of them. Then dense layers and one linear
output, the equity. `set hidden` gives the widths and `set activation` the
activations, `relu`, `sigmoid` or `tanh`, one per layer or one for all.
Widths are multiples of 16 so that every row starts on a vector boundary at
either lane width. The default is 128,64 relu.

Two encodings are retired. fern's first, a learned table per point and
checker count, lost to speedy's. `tesauro+derived` added gnubg's borne-off
thermometer and 22 hand-crafted contact features, ported from gnubg's
`CalculateHalfInputs`; it was removed for now, which also takes out the only
code derived from gnubg (`docs/licensing.md`). Checkpoints and runs of either
are refused with the reason; their checkpoint values, 0 and 1, are never
reused.

Each layer is computed a block of up to 8 vectors of outputs at a time, with
the sums in registers and one broadcast input per step, which is where the
time goes. The sigmoid and tanh use a vector exponential good to about 1e-7.

A batch of positions, such as a ply's successors, goes through the dense
layers together (`net_values`). Positions one at a time make each weight
loaded feed a single multiply-add, so a net that does not fit in the cache
waits on memory. Together, a block of a layer's outputs has its column of
weights packed contiguously, 128 inputs at a time so that it stays in L1,
then 6 positions at a time are summed against it in registers (8 by 3
vectors under AVX-512, which has twice the registers). Each position's sums
keep the order of the one-at-a-time path, so the values are the same to the
bit. The inner loops are fused multiply-adds: the Makefile passes
`-ffp-contract=fast`, which clang does anyway and gcc does not, and without
which gcc's build runs at half the speed.

## Training

A ply of self-play expands all 21 rolls, evaluates the successors across a pool
of threads, then chooses the move, updates the weights and plays on one thread.
There is one game and one set of weights, so a run with a seed gives the same
weights at any thread count. The opening position is neither evaluated nor
trained: its roll is already thrown and never a double, so its value before
the roll is one the game never uses. Its ply only plays the thrown roll's
best play. Threads divide the states; vector code handles
one state's neurons at a time. Set the vector width with `-DNET_LANES=16` for
AVX-512.

The update uses the pool too. Its forward pass is made by the caller's
thread alongside the batch, and the rows of each dense layer of 32,768
weights or more are split among the threads. A core that writes weights the
others have just read must first take every cache line back from them,
which alone costs several times the arithmetic; shared, the lines move in
parallel. Each row's gradient is read before its weights move and the rows
are independent, so the split changes no bit. A row whose input is 0, as
relu makes about half of them, is not written at all.

Measured on a Sapphire Rapids Xeon (`c7i`, AVX-512, `NET_LANES=16`),
512,512,256,256 relu trains by Bellman at 216 plies/s on one thread and
2,030 on 16 cores, against 97 and 836 before these changes; sextet 3,570
and sampled 5,100 on 16. 256,256 by Bellman makes 6,100 on 16 cores. On a
c7i.2xlarge (4 cores, 8 hyperthreads) the hyperthreads now help: 8 threads
train 512,512,256,256 at 840 plies/s and 4 at 750. An AMD Genoa (`c7a`, 32
cores, no hyperthreads) is slower per core but scales further, to 2,060 on
32 threads.

### Games in lockstep

`set slots <S>` trains S games at once, in S slots that each move a ply
every step (`src/lockstep.*`). A game that ends starts again in its slot,
so every step has S plies. Their cube decisions go through the net as one
batch, their expansions are shared among the threads by slot, and all
their successors go through the net as one batch, which is what a GPU, or
a CPU on a net too big for its cache, wants. The updates then go through
the trainer one slot after another, so `set optimizer` and `set batch` work
as with one game, and a batch of S updates holds plies of S different games
rather than consecutive plies of one.

The cube's updates are made first, then every ply's successors are
evaluated on the weights after them, then each slot's update, move and
dice in slot order. A run stops at exactly its last game: the moment it
ends, before any other slot's update, whatever the others were doing. The
same goes for checkpoints, so `<games>.net` has learned from the plies up
to the end of that game and from none after.

Each slot throws its own dice from the seed and its number, slot 0's
being the seed's. So a run is the same at any thread count, and one slot,
the default, trains exactly as before. `config.json` records `"slots"`
when it is not 1. On this laptop (8 threads), 512,512,256,256 by sampled
gains about 20% from 64 slots, and by Bellman about 15%: on a CPU the
gain is the batching of the updates' forward passes and of small batches,
since a Bellman ply's batch was already large. The GPU is what slots are
for (`docs/batching-plan.md`).

### The GPU

`make CUDA=1` builds fern with CUDA (`src/gpu.cu`, cuBLAS), for NVIDIA
devices from the A10G (sm_86) through the H100 (sm_90). The default build
has no CUDA in it, and refuses `set gpu` with a message saying so.

`set gpu on` evaluates a lockstep's batches on the GPU: the states go up,
32 bytes each, are encoded there, and go through the layers as matrix
products, and one value each comes back. The CPU still expands every
position and makes every update, one after another as before. The GPU's
sums round otherwise than the CPU's, to about 1e-7, so a run on it is its
own run, and `config.json` says `"gpu"`.

`set gpu learn` moves the learner there too. The GPU holds the weights,
and the updates of a step are kept in slot order; each time `set batch` of
them are in, it takes one optimizer step from their mean gradient, as the
trainer does with a batch, then copies the weights back only for a
checkpoint. This changes what training does: with S slots and a batch of
B, every target of a step was made on the weights as the step began, up
to S / B - 1 steps behind. `test_gpu` checks the GPU's values, and its
steps for each optimizer, against the CPU's.

Measured on a g6.4xlarge (an NVIDIA L4 and 16 vCPUs), 512,512,256,256,
4096 slots, adam, batch 1024, in plies a second:

| backup  | CPU, 64 slots | `gpu on` | `gpu learn` |
| ------- | ------------: | -------: | ----------: |
| sampled | 2,600 to 9,300 | 6,200  | 215,000     |
| sextet  | 2,800 to 4,500 | 6,100  | —           |
| bellman | 1,300 to 1,600 | 5,200  | 23,300      |

Measured again on 2026-12-09 (fg-mo6, `tools/sky/gpu-learn-rate.yaml`,
main 18aa1e4), `gpu learn` only, the same settings, by shape, with the
cube on and off:

| shape           | sampled           | sextet          | bellman         | sextet / bellman |
| --------------- | ----------------: | --------------: | --------------: | ---------------: |
| 512,512         | 147,000 / 345,000 | 60,700 / 63,100 | 16,600 / 17,400 | 3.7              |
| 512,512,256     | 251,000 / 286,000 | 54,700 / 57,200 | 17,000 / 17,700 | 3.2              |
| 512,512,512     | 192,000 / 227,000 | 40,500 / 42,000 | 11,700 / 12,100 | 3.5              |
| 512,512,256,256 | 221,000 / 262,000 | 46,100 / 51,000 | 14,500 / 15,400 | 3.2              |

Bellman's 14,500 at 512,512,256,256 is well below the 23,300 above, of
an older build; sampled's agrees. Sampled's first figure, 512,512's
147,000 with the cube, is lower than its others and may be the bench's
warm-up.

With `gpu on` the CPU's updates, about 150 µs a ply, are the limit; with
`learn`, under Bellman, the GPU's evaluation is, at about 75 ns a
position. `bench` logs where each step's time went.

The update is TD(0) with no eligibility trace. By default the target is
the expectation over all 21 rolls, so there is little dice noise for a
trace to smooth.

`set backup` chooses how the target is estimated from the rolls. All three
are unbiased; they trade variance for cost.

- `bellman`, the default: all 21 rolls, exact, about 350 evaluations a ply.
- `sextet`: six rolls, speedy's balanced design. For a random order
  ABCDEF of the faces it averages AA BC CD DE EF FB. Each double comes up
  with weight 1/36 and each non-double 2/36, as they should, and every
  face is on exactly two of the twelve dice with exactly one double, so
  how good each face is, and the bonus of a double, cancel in every draw.
  speedy measured it at a twentieth of a single roll's variance for about
  a quarter of the full backup's cost.
- `sampled`: the one roll thrown, as TD-Gammon did. The thrown roll is
  expanded to be played in any case, so this costs little beyond that.

The move played is the same under each, so only the target differs. On
this laptop, one thread, the retired tesauro+derived 128-unit net trained
at 594 plies/s by Bellman, 2,083 by sextet and 12,649 sampled; tesauro is
faster, since it has no contact features to compute. speedy found volume first and exactness last
worked best: sampled or sextet early, Bellman to finish. A run changes
backup by editing `"backup"` in `config.json` and resuming; it is written
there only when it is not `bellman`. `set alpha` is the learning rate, one for every layer, or a list with
one per hidden layer and one for the output, input layer first: `set alpha
0.004,0.002,0.001` for `set hidden 128,64`. The gradient flows back unscaled
and each rate is applied only where its layer's weights move. `config.json`
records one rate as a number and several as a list.

### Training at n-ply

`set train ply <n>`, 0 (the default) to 2, decides every turn of
self-play at n-ply, as `sample` decides it (`docs/train-ply.md`): the cube
by `Hn` and `Hn(^)`, held or turned, and the play by the n-ply value of
each candidate the filter keeps, the best by 0-ply and up to `set train
play-candidates` (8) others within `set train play-delta` (0.16) of it.
A ply is one turn, so the cube is decided at the depth of the play: the
rule is that training at n-ply decides the cube at n-ply.

The search that chooses a play has already made the full backups of the
position it leads to, `Hn` and, where the opponent may double, `Hn(^)`.
The next turn decides its cube by them and trains toward them, so its
target is the lowest-variance backup there is, one ply deeper than
Bellman's at 2-ply, and evaluates nothing for it. The cube update is
toward `En`, the ply's toward `Hn` of the position the cube left. Nothing
off the game's path is trained. The backup setting has nothing to
estimate, so it must be `bellman`.

Every slot's candidates are searched together, a tree level at a time
(`src/lookahead.*`), in batches of up to a few million positions for the
pool or the GPU; the values equal `src/search.*`'s to the bit, and a run
is the same at any thread count. `config.json` records the three
settings when the ply is above 0, and the training state carries the
backups, so a resumed run goes on exactly; one resumed at another ply
searches what it was not carried. On this laptop (8 threads), 128,64
cubeless trains at about 12,800 plies/s at 0-ply, 1,200 at 1-ply and 97
at 2-ply, and cubeful at 2-ply at about 31, where each turn searches the
cube's turned half too: some 330,000 positions a ply.

`set clamp on` clamps every TD target to what a position can be worth
under the run's rules with the cube at 1: 3, a backgammon, or 1 under
dmp. A double is taken only below 1, so the cube never lifts an equity
past that. The output stays linear and unclamped, and the moves and the
cube are still decided on the net's own values: only the target moves,
so training never bootstraps toward a value no game can reach, and the
gradient is never cut off. NaN passes the clamp, so a diverged run still
stops. The default is off, as before; `config.json` has `"clamp": "on"`
only when it is on, and each checkpoint's line then ends with the share
of targets it moved. In 2000 games of self-play
`cube0c/cube0-s1/run/9279906.net` ("Nets") valued 0.03% of the positions
it met past 3, all where the result was already certain, so for a net
like it the clamp changes little.

### Optimizers and the rest

The defaults are what fern has always done, so that each change from them
is an experiment to measure, with `match` or `tools/pbt.sh`, rather than a
guess. Every setting is in `config.json`, and `resume` reads it back; a run
from before a setting existed gets its default.

- `set optimizer sgd|momentum|adam`, default sgd. momentum is heavy-ball,
  `v = momentum * v + g; w += rate * v`, by `set momentum` (default 0.9).
  adam is Kingma and Ba's, with bias correction, by `set adam beta1` (0.9),
  `set adam beta2` (0.999) and `set adam epsilon` (1e-8). momentum and
  beta1 are separate settings because they are different numbers:
  momentum sums the whole gradient into its velocity and beta1 averages
  it, so the same value makes steps about `1 / (1 - beta1)` times apart in
  size, and a value tuned for one would mislead the other. The per-layer
  rates of `set alpha` apply to all three.
- `set batch <n>`, default 1: the gradients of n updates, at the weights
  of the batch's start, are averaged into one step. A partial batch is
  stepped before each checkpoint. Updates are those of consecutive plies of
  the one game, so a batch is correlated, not a random sample.
- `set schedule constant|linear|cosine`, default constant: the rates over
  the run's games, a factor on every layer's alpha. linear and cosine run
  from 1 at the run's first game down to `set schedule end` (default 0.1)
  at `episodes`, and stay there past it. `set warmup <games>`, default 0,
  multiplies that by a ramp from 0.1 to 1 over the run's first games, for
  a new head on a trained net. The factor depends on the games alone, so a
  resumed run steps at the rate it would have had; `config.json` keeps the
  schedule and `"start"`, the games the run began at. Raising `episodes`
  to extend a run stretches what is left of its schedule over the longer
  run. Each checkpoint's line ends with the factor, as `rate x0.5250`.
- `set weight-decay <d>`, default 0: each step shrinks every weight by
  `rate * d` of itself, decoupled from the gradient as in AdamW.
- `set init <scale>|he|xavier`, default 0.1: a new net's weights are
  uniform on -scale..scale, or per layer on He's `sqrt(6 / fan in)` or
  Glorot's `sqrt(6 / (fan in + fan out))`, where the input layer's fan in
  is all its rows. Biases start at 0. A loaded net keeps its weights.

sgd with batch 1 and no decay updates in place, touching only the rows a
position uses, which is fast. Anything else keeps a gradient the size of
the net, and momentum and adam keep one or two moments as well, and each
step sweeps all of them: at batch 1 that costs much more than the update.
The moments are saved with each checkpoint, in its `<games>.state`
("Checkpoints"), so a resumed run goes on with them. A PBT generation
loads only its parent's weights, as a new run, so it starts them from
zero.

Each checkpoint's line ends with two measures of the updates since the last
one. `td` is the rms TD error, target minus V(s). `step` is how far an update
moved V(s) toward its target, as a fraction of the error, to first order: the
sum over layers of rate times the squared gradient. Its mean and max are
the real size of the learning rate, which a rate alone does not give, since
gradients differ by net and grow as a net trains. One update overshoots past
1, and past 2 leaves the position further off than it was. A run that
diverges logs the same measures and the last few updates' error and step.
Away from plain sgd the step is measured once a batch's step is taken: the
sum of how far each V(s) moved times its error, over the sum of the errors
squared, the same for the whole batch. It can be negative, when the
batch's other updates pull a position away from its target.

### How noisy the gradient is

`noise <positions>` plays the loaded net against itself as training does
and measures the gradient each update would take, (T - V(s)) dV/dw, with
T the Bellman target. The sextet's and the sampled roll's targets differ
from T by dice alone, and their variance about it is exact from the same
expansion: over the 21 rolls for sampled, over all 720 orders of the faces
for the sextet. So one pass gives every backup's gradient noise.

For each weight layer and the whole net it reports |G|^2, the squared mean
gradient, and the noise scale tr(Sigma) / |G|^2 (McCandlish et al., 2018)
of each backup. Below about that batch, doubling the batch nearly doubles
what a step can do; above it, little. |G|^2 is corrected for its own
estimate's noise, which it also reports: when the correction is near
|G|^2, more positions are needed. The design effect is how much the
positions of one game are worth less, or more, than independent ones.
Cube decisions are samples too, with no dice in their targets.
`docs/batching-plan.md` is what the numbers are for.

### Population based training

`tools/pbt.sh` searches for the rates by population based training, driving
fern from outside. A population of runs trains a generation at a time.
After each generation every member plays a `match` against a fixed
reference net. The bottom quarter then copy the weights and rates of a
member from the top quarter, and multiply each rate by 0.8 or 1.25, or
sometimes draw it afresh. A member whose training diverges counts as the
worst. Every member of every generation is a fern run of its own, made by
`load weights` of its parent's `latest.net` and `train`, so nothing is overwritten.
`lineage.tsv` records them all, each with the `td` and `step` of its
last checkpoint interval, so a schedule that wins by stepping near the
edge of stability shows as such. `schedule.tsv` holds the rates along the
best final member's line of descent, which is the schedule to train with.

    caffeinate -ims tools/pbt.sh ../runs/pbt-tes128 jobs/pbt-tes128.conf

The configuration, `jobs/pbt-tes128.conf` here, is a shell file that lists
every setting: `setup` makes the first generation's nets, and `training`,
such as `set optimizer adam`, applies to every generation. Run the script again with just the directory to continue an
interrupted population, or to go on after raising `generations` in its
`pbt.conf`.

### Growing a net

A big net can be grown from a trained small one rather than trained from
random weights, as in Net2Net (Chen, Goodfellow and Shlens, 2015). `widen`
and `deepen` act on the loaded net, and the new net computes what the old
one did, so a `train` that follows starts where it left off:

    load weights ../runs/tes128/1000000.net
    widen 256           # 128 -> 256
    deepen 1            # 256 -> 256,256
    set checkpoints ../runs/tes256x2
    train

`widen` gives each hidden layer a width at least what it was. A new unit
copies a unit of its layer, chosen by `seed`, and the copies share its
weights out in random proportions that sum to 1: the next layer sees the
same sums to within rounding, and as the shares differ, so do the copies'
gradients, and training pulls them apart. Any activation is kept. `deepen`
adds a layer after the hidden layer given, as wide, with identity weights,
zero biases and relu; that is exact only after a relu layer, so it refuses
any other. `deepen <after> <width>` makes the new layer narrower, as
`deepen 2 256` grows 512,512 to 512,512,256, PureTD's 3-layer shape; it
goes only before the output, which is linear, so each new unit sums a
group of the last layer's units whose output weights share a sign, and
the net's values are as they were to rounding. The grown net keeps its game count, and its run records the
checkpoint it came from as `from`.

## Benchmarks

**The best benchmark of each rules is rolled out by its best net** (see
"Nets"). It is the one to judge that rules by:

| rules | best benchmark | rolled out by, the best net | in `s3://fern-runs/rollouts/` |
| ----- | -------------- | --------------------------- | ----------------------------- |
| cubeful | `bench-gadam` | `optsplit2/gadam-s1/run/35879906.net` | `gadam-cubeful/` |
| money | `bench-mgadam` | `gpurules/mgadam-s2/run/26640000.net` | `mgadam-money/` |
| cubeless | `bench-cl512` | `gpurules/cl-s1/run/29350937.net` | `cl-cubeless/` |
| dmp | `bench-dmp512` | `gpurules/dmp-s1/run/27070609.net` | `dmp512-dmp/` |

A rollout is only as good as the net that plays it out, and a sample
only as apt as the net whose play it follows, so the strongest net
makes the truest benchmark. It still favours its own net and that net's
line: a net that agrees with its own rollouts gains on them (below). So
judge a candidate first on the best benchmark of its rules, and put an
older benchmark from another line beside it. When a net becomes the best
of its rules, roll out a benchmark from it, and it becomes the best
benchmark; the older ones stay as independent judges and as a record.

**PureTD's benchmarks** (fg-7xk.5, `jobs/sky/puretd-bench.sh`) are the
first not of fern's making: for each rules, 2,000 hard decisions from
the self-play of PureTD's strongest net, its 512,512,256,256 of the
rules (`cubeful-4l` for jacoby and cubeful, `prob5-4l` for cubeless,
`dmp-4l`), sampled at 2-ply and rolled out by the same net under the
settings below, loaded as `puretd:<export>`. They go to
`s3://fern-runs/rollouts/puretd-<rules>/`. Once they are in, fern's
nets, PureTD's and gnubg at 0, 1 and 2-ply are scored on them, and a
fern net is judged ahead of PureTD only if it is ahead there too.

A net is measured by `score` on a rollout benchmark (`docs/rollouts.md`):
a file of hard decisions, each with every candidate's equity rolled out.
The score is the loss: the equity the net gives up per decision against
the rollout's best choice, in points per unit of the cube, at `set score
ply 0` unless said otherwise, and averaged over the benchmark's decisions
weighted by how often sampling met them. 0 is perfect. It is a loss on
hard decisions only, the ones where the choices were close, so it is far
larger than a loss per move over whole games, and it is not gnubg's error
rate. A score belongs to its benchmark: compare nets on the same one.

A benchmark is sampled and rolled out by one net, so it grades other nets
by that net's judgement and favours nets that play like it. A net is best
judged on a benchmark from another line of training.

**Rules.** A benchmark is of one rules, its header's `net.rules`, and
`score` refuses a net of any other. Eleven are in use, of four rules:

- **cubeful** (`bench-gadam`, `bench-ref`, `bench-cube0`, `bench-c3m`):
  the cube in play, gammons and backgammons counting whether or not the
  cube was turned, no Jacoby rule;
- **money**, the `jacoby` rules (`bench-mgadam`, `bench-money`,
  `bench-mc0`): the cube in play, and a gammon or backgammon counting
  only once the cube is turned, so a win with the cube still centred is
  one point;
- **cubeless** (`bench-cl512`, `bench-cl256`): no cube, gammons and
  backgammons counting;
- **dmp** (`bench-dmp512`, `bench-dmp256`): no cube, only the win
  counting.

None has beavers. A net is scored only on benchmarks of its own rules:
not a money net on a cubeful benchmark, nor a cubeful net on a money one.

**Positions.** Each holds the hard decisions met in self-play of its
net from the opening position, both sides playing at 2-ply: every play
and every cube action chosen by a 2-ply search over the plays a 0-ply
filter keeps, the best 8 within 0.16. Every game starts from the
standard opening, so the positions are what that net's play reaches, in
the proportions it reaches them, and nothing is subsampled. A decision
is kept when it is close at 0-ply:

- **cube:** wherever the player on roll may double, kept if double and
  no double, or take and drop, are within 0.16 of each other by 0-ply;
- **move:** for the roll thrown, kept if a second play is within 0.16 of
  the best by 0-ply; the candidates rolled out are the best play by
  0-ply and up to 7 more within 0.16 of it.

A decision met more than once, as the opening rolls are, is written once
with a weight of how often it was met, and is scored at that weight.

**Rollouts.** Each candidate, and for a cube decision no double and double
and take, is played out 1296 times by the same net at 0-ply, checkers and
cube alike, to the end of the game: untruncated, so a game is scored as it
ended, with no net's estimate at a leaf. The first two rolls of each
block of 1296 games are every pair of rolls once, every alternative of a
decision throws the same dice, and the net's luck is taken out
(variance reduction). A decision records only where the cube lies
(centred, the mover's or the opponent's), not its level: each rollout
starts with the cube at 1 wherever it lies, so the equities are per unit
of the cube, and only doubles made inside the rollout raise it.

The cubeful benchmarks, the best first:

| | `bench-gadam` | `bench-ref` | `bench-cube0` | `bench-c3m` |
| --- | --- | --- | --- | --- |
| net | `optsplit2/gadam-s1/run/35879906.net`, the best | `reference/cubeful256-5500000.net` | `cube0c/cube0-s1/run/9279906.net` | `cube0c/cube0-s1/run/3000000.net` |
| net written (UTC) | 2026-12-05 07:07 | 2026-11-17 03:45 | 2026-11-19 05:10 | 2026-11-19 00:01 |
| net hash | `bd3ff6d8525e9fec` | `23d1c0a9ea59cb7b` | `613cf5c9167d4164` | `c9743fac89b82a11` |
| net hidden | 512,512 | 256,256 | 256,256 | 256,256 |
| line of training | cube0c run cube0-s1, widened (optsplit2); cube at 0-ply | money256 run c2, cubeful stage; cube at 1-ply | cube0c run cube0-s1; cube at 0-ply | cube0c run cube0-s1; cube at 0-ply |
| sample seed | 3700 | 3300 | 3200 | 3400 |
| games played | 67 | 65 | 73 | 67 |
| plies | 2893 | 2589 | 2763 | 2652 |
| cube decisions met, kept | 1977, 221 | 1822, 250 | 1972, 254 | 1873, 248 |
| move decisions met, kept | 2252, 1822 | 2144, 1802 | 2262, 1847 | 2208, 1824 |
| records (repeats merged) | 2001 | 2005 | 2042 | 2025 |
| decisions scored (all, double, take) | 2126, 221, 83 | 2114, 250, 62 | 2196, 254, 95 | 2148, 248, 76 |
| rollout seed | 3701 | 3301 | 3201 | 3401 |
| in `s3://fern-runs/rollouts/` | `gadam-cubeful/` | `ref256-cubeful/` | `cube0c-cubeful/` | `cube0c3m-cubeful/` |

The money benchmarks, the best first:

| | `bench-mgadam` | `bench-money` | `bench-mc0` |
| --- | --- | --- | --- |
| net | `gpurules/mgadam-s2/run/26640000.net`, the best | `money256/c2/money/5500000.net` | `money0/mc0-s2/run/8310217.net` |
| net written (UTC) | 2026-12-05 21:19 | 2026-11-17 13:02 | 2026-12-03 01:05 |
| net hash | `b2ba64614532ea50` | `736b2b32bfaf878b` | `e7437766970d12b0` |
| net hidden | 512,512 | 256,256 | 256,256 |
| line of training | gpurules run mgadam-s2: `optsplit2/gadam-s1/run/35879906.net` trained on under jacoby; cube at 0-ply | money256 run c2, money stage; cube at 1-ply | money0 run mc0-s2: `cube0c/cube0-s1/run/9279906.net` trained on under jacoby; cube at 0-ply |
| sample seed | 4000 | 3500 | 3600 |
| games played | 74 | 72 | 73 |
| plies | 2811 | 2754 | 2823 |
| cube decisions met, kept | 1928, 227 | 1921, 216 | 1938, 232 |
| move decisions met, kept | 2291, 1837 | 2259, 1845 | 2249, 1835 |
| records (repeats merged) | 2010 | 2007 | 2011 |
| decisions scored (all, double, take) | 2153, 227, 89 | 2127, 216, 66 | 2154, 232, 87 |
| rollout seed | 4001 | 3501 | 3601 |
| in `s3://fern-runs/rollouts/` | `mgadam-money/` | `money256-money/` | `mc0-money/` |

The cubeless and dmp benchmarks, the best of each first. They have no
cube, so every decision is a move:

| | `bench-cl512` | `bench-cl256` | `bench-dmp512` | `bench-dmp256` |
| --- | --- | --- | --- | --- |
| net | `gpurules/cl-s1/run/29350937.net`, the best | `reference/cubeless256-5600000.net` | `gpurules/dmp-s1/run/27070609.net`, the best | `reference/dmp256-5600000.net` |
| net written (UTC) | 2026-12-05 21:53 | 2026-11-16 18:00 | 2026-12-05 21:54 | 2026-11-15 16:44 |
| net hash | `c3af202975546ff2` | `47d4d1a068ad32a6` | `384a05645a19a0db` | `6818c02c1aa69656` |
| net hidden | 512,512 | 256,256 | 512,512 | 256,256 |
| line of training | gpurules run cl-s1: `bench-cl256`'s net widened | money256 run c2, cubeless stage | gpurules run dmp-s1: `bench-dmp256`'s net widened | money256 run c2, dmp stage |
| rules | cubeless | cubeless | dmp | dmp |
| sample seed | 4100 | 3800 | 4200 | 3900 |
| games played | 55 | 56 | 46 | 49 |
| plies | 2946 | 3100 | 2911 | 2863 |
| move decisions met, kept | 2370, 2062 | 2411, 2086 | 2223, 2061 | 2213, 2048 |
| records (repeats merged) | 2024 | 2040 | 2022 | 2011 |
| decisions scored | 2062 | 2086 | 2061 | 2048 |
| rollout seed | 4101 | 3801 | 4201 | 3901 |
| in `s3://fern-runs/rollouts/` | `cl-cubeless/` | `cubeless256-cubeless/` | `dmp512-dmp/` | `dmp256-dmp/` |

A decision is counted each time it was met, so the scored counts exceed
the records. Every kept cube decision is scored as double or not, and as
take or drop too where the sampler doubled, which is why takes are few.
The settings common to all eleven, as the headers name them:

    sample.ply 2           sample.play-candidates 8   sample.play-delta 0.16
    sample.candidate-ply 0 sample.candidates 8        sample.delta 0.16
    sample.cube-screen-ply 0                          sample.cube-delta 0.16
    rollout.games 1296     rollout.stratified-rolls 2 rollout.vr on
    rollout.checker-ply 0  rollout.cube-ply 0         rollout.truncate off
    rollout.start-cube-turns 0

Each rollout ran on a Xeon 8488C at 16 lanes (AVX-512), built by gcc
11.4.0 with `-ffp-contract=fast`; `docs/rollouts.md` defines every field.

Net names in this section and the next are keys in `s3://fern-runs/`,
or runs there: `money0/mold-s2` is the run in `s3://fern-runs/money0/
mold-s2/`, and its checkpoint at 14,057,347 games is `money0/mold-s2/run/
14057347.net`. money256's stages keep their checkpoints without `run/`,
as `money256/c2/money/5500000.net`. `reference/cubeful256-5500000.net` is
a copy of `money256/c2/cubeful/5500000.net`, byte for byte. A net's
written time is when training saved it, from the timestamped line its
run's `train.log` has for that checkpoint; a copy has its source's time,
since copying resets the date S3 shows.

**Run names.** Cloud runs launched by `tools/sky/launch.sh` with an id
are named `<rules>-<id>-<parent>-<op><shape>-<backup>-s<k>`, as
`cbf-dkpbla-qocrihs1-d999-x-s1`: rules `dmp`, `cbl`, `cbf` or `jac`; a
six-letter id; the parent's id and seed, or `root`; `d`eepened (a layer
before the output), `w`idened, `c`ontinued or `n`ew; the shape, a hex
digit a hidden layer, its width's log 2 (`99` is 512,512, `AA`
1024,1024); the backups, `s`ampled, se`x`tet, `b`ellman, with the train
ply after `b` when not 0 (`xb1`). `tools/sky/names.sh` defines them.
Every id has a row in `jobs/runs.tsv`, which says what the arm is and
what tells it from its siblings. Arms without an id are named
`<arm>-<shape>-s<k>`, and runs before 2026-12-05 `<arm>-s<k>`.

**Which judge.** Each best benchmark grades its own net a little high:
its own net's twin of another seed scores 0.0000 to 0.0005 behind it on
it, though on the independent ones the twins are level. So:

- **cubeful:** judge by `bench-gadam`, with `bench-ref` beside it. Every
  cubeful net since `cube0c` is of the `cube0c/cube0-s1` line, as are
  `bench-gadam`, `bench-cube0` and `bench-c3m`; only `bench-ref`, of the
  money256 line, is from another.
- **money:** judge by `bench-mgadam`, with `bench-money` (the money256
  line) and `bench-mc0` (the `cube0c/cube0-s1` line) beside it. A net
  ahead on all three is ahead whichever judge is used.
- **cubeless and dmp:** judge by `bench-cl512` and `bench-dmp512`, with
  `bench-cl256` and `bench-dmp256` beside them. These rules have had one
  line of training each, money256's first stages and their widened
  continuations, so every benchmark of them is of the line it judges.

Each benchmark is in its directory of `s3://fern-runs/rollouts/` as
`bench.bm` and `bench.bm.games`, beside the sample, the net and the
shards. Copy one down with its `.games` file, which gives the standard
errors over whole games:

    aws s3 cp s3://fern-runs/rollouts/gadam-cubeful/bench.bm ../runs/bench-gadam/cubeful.bm
    aws s3 cp s3://fern-runs/rollouts/gadam-cubeful/bench.bm.games ../runs/bench-gadam/cubeful.bm.games

A single net's loss has a standard error of about 0.0002 to 0.0010 on
these, smaller for the stronger nets; two nets compared by `score <bench>
<a> <b>` have a paired error of about 0.0002 to 0.0006. Checkpoints of
one run 25k games apart can differ by more than that, so compare runs
over several checkpoints (`tools/sky/score-hours.sh -k`). The older
`bench256` files of cubeless and dmp are fernbm 1, whose cube was
decided at 1-ply, and `score` refuses them.

## Nets

**The best net of each rules on 2026-12-08**, each of which has rolled
out the best benchmark of its rules ("Benchmarks"):

| rules | best net | hidden | its loss at 0-ply on its own benchmark | previous best on it |
| ----- | -------- | ------ | -------------------------------------- | ------------------- |
| cubeful | `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net` | 512,512,512 | 0.0030 on `bench-gadam` | 0.0041, `optsplit2/gadam-s1/run/35879906.net` |
| money | `gpurules/mgadam-s2/run/26640000.net` | 512,512 | 0.0040 on `bench-mgadam` | 0.0073, `money0/mold-s2/run/14057347.net` |
| cubeless | `gpurules/cl-s1/run/29350937.net` | 512,512 | 0.0030 on `bench-cl512` | 0.0061, `reference/cubeless256-5600000.net` |
| dmp | `gpurules/dmp-s1/run/27070609.net` | 512,512 | 0.0021 on `bench-dmp512` | 0.0048, `reference/dmp256-5600000.net` |

All four are relu tesauro nets trained by one recipe on one NVIDIA L4:
adam at batch 1024 with 4096 slots (`set gpu learn`), sextet, a cosine
schedule from alpha 1e-4 to a tenth of it, in about 4 training hours
(`jobs/sky/optsplit2.sh`, `jobs/sky/gpurules.sh`). Each loses about half
what the best before it lost on its own benchmark, and is ahead on every
benchmark of its rules. The cubeful net has since had a third hidden
layer added and trained on by the same recipe (`jobs/sky/deep3.sh`); it
is still judged first by `bench-gadam`, which its parent rolled out, so
that benchmark favours the parent if anything.

Each net's loss at 0-ply on every benchmark of its rules, all decisions
(the doubles alone in brackets), the best benchmark first. Each is named
by its key, as in "Benchmarks":

| cubeful | written (UTC) | bench-gadam | bench-ref | bench-cube0 | bench-c3m |
| ------- | ------------- | ----------- | --------- | ----------- | --------- |
| `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net`, the best | 2026-12-08 00:34 | 0.0030 (0.0015) | 0.0064 (0.0028) | 0.0054 (0.0037) | 0.0051 (0.0036) |
| `deep3/cbf-gcfzth-qocrihs1-d999-x-s2/run/67559906.net`, its twin of another seed | 2026-12-08 | 0.0032 (0.0018) | 0.0064 (0.0030) | 0.0055 (0.0048) | 0.0052 (0.0042) |
| `optsplit2/gadam-s1/run/35879906.net`, the best before and their start | 2026-12-05 07:07 | 0.0041 (0.0028) | 0.0069 (0.0037) | 0.0059 (0.0044) | 0.0062 (0.0042) |
| `optsplit2/gadam-s3/run/35879906.net`, its twin of another seed | 2026-12-05 07:10 | 0.0046 (0.0032) | 0.0070 (0.0026) | 0.0065 (0.0043) | 0.0064 (0.0045) |
| `grow512b/w512-s1/run/14512311.net`, the best before that | 2026-12-04 08:31 | 0.0073 (0.0064) | 0.0089 (0.0037) | 0.0086 (0.0081) | 0.0084 (0.0082) |
| `cube0c/cube0-s1/run/9279906.net`, the start of both | 2026-11-19 05:10 | 0.0084 (0.0070) | 0.0096 (0.0038) | 0.0094 (0.0106) | 0.0094 (0.0102) |
| `reference/cubeful256-5500000.net` | 2026-11-17 03:45 | 0.0097 (0.0239) | 0.0119 (0.0229) | 0.0130 (0.0342) | 0.0121 (0.0340) |

| money | written (UTC) | bench-mgadam | bench-money | bench-mc0 |
| ----- | ------------- | ------------ | ----------- | --------- |
| `gpurules/mgadam-s2/run/26640000.net`, the best | 2026-12-05 21:19 | 0.0040 (0.0017) | 0.0088 (0.0045) | 0.0056 (0.0025) |
| `gpurules/mgadam-s1/run/26640000.net`, its twin of another seed | 2026-12-05 21:16 | 0.0040 (0.0020) | 0.0090 (0.0045) | 0.0054 (0.0020) |
| `money0/mold-s2/run/14057347.net`, the best before | 2026-12-03 01:07 | 0.0073 (0.0040) | 0.0110 (0.0042) | 0.0081 (0.0071) |
| `money256/c2/money/5500000.net`, its start | 2026-11-17 13:02 | 0.0100 (0.0289) | 0.0142 (0.0306) | 0.0116 (0.0382) |

| cubeless | written (UTC) | bench-cl512 | bench-cl256 |
| -------- | ------------- | ----------- | ----------- |
| `gpurules/cl-s1/run/29350937.net`, the best | 2026-12-05 21:53 | 0.0030 | 0.0032 |
| `gpurules/cl-s2/run/29089217.net`, its twin of another seed | 2026-12-05 21:57 | 0.0032 | 0.0035 |
| `reference/cubeless256-5600000.net`, the best before and their start | 2026-11-16 18:00 | 0.0061 | 0.0063 |

| dmp | written (UTC) | bench-dmp512 | bench-dmp256 |
| --- | ------------- | ------------ | ------------ |
| `gpurules/dmp-s1/run/27070609.net`, the best | 2026-12-05 21:54 | 0.0021 | 0.0030 |
| `gpurules/dmp-s2/run/27257794.net`, its twin of another seed | 2026-12-05 21:57 | 0.0021 | 0.0031 |
| `reference/dmp256-5600000.net`, the best before and their start | 2026-11-15 16:44 | 0.0048 | 0.0055 |

- **cubeful: `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net`.**
  `optsplit2/gadam-s1/run/35879906.net` with a third hidden layer of 512
  added before the output (`deepen 2`, which leaves its values as they
  were), trained on by the recipe above at alpha 5e-5 over 31.7M more
  games in 6.8 training hours (`jobs/sky/deep3.sh`, arm `dlo`). Paired
  with its parent it is ahead by 0.0011 +/- 0.0003 on `bench-gadam`,
  0.0005 +/- 0.0002 on `bench-ref`, 0.0006 +/- 0.0003 on `bench-cube0`
  and 0.0011 +/- 0.0004 on `bench-c3m`, 8 to 27%; its doubles lose less
  on all four. Every 512,512,512 arm of `deep3`, at alpha 5e-5, 1e-4 or
  2e-4 or with a warmup, ended 0.0005 to 0.0008 ahead of the parent
  trained on as long at 512,512, which barely moved: the third layer is
  the gain, not the extra training. The rate and warmup made little
  difference; `dlo-s1` is listed for the lowest loss on `bench-gadam`.
- **cubeful before it: `optsplit2/gadam-s1/run/35879906.net`, or
  `optsplit2/gadam-s3`'s, alike.** `cube0c/cube0-s1/run/9279906.net` widened to
  512,512 and trained cubeful by the recipe above over 26.6M games in
  3.6 training hours (`jobs/sky/optsplit2.sh`). Paired with
  `grow512b/w512-s1/run/14512311.net`, it is ahead by 0.0032 +/- 0.0004
  on `bench-gadam`, and by 0.0019 +/- 0.0006 on `bench-ref`, 0.0027 +/-
  0.0005 on `bench-cube0` and 0.0022 +/- 0.0006 on `bench-c3m`, 21 to
  31% on those three, which it did not make. Three seeds of it agree to
  within 0.0005 on each of those; `gadam-s1` is listed for its lead on
  `bench-ref` and `bench-cube0`, which is within noise of `gadam-s3`'s.
  On `bench-ref` the gain is in checker play; on the other two its
  doubles lose half as much. `optsplit2` found the gain to be adam and
  the GPU's games an hour together: each alone is about a third of it.
- **money: `gpurules/mgadam-s2/run/26640000.net`, or `gpurules/
  mgadam-s1`'s, alike.** jacoby: the best cubeful net,
  `optsplit2/gadam-s1/run/35879906.net`, trained on under the jacoby
  rules by the recipe above, 26.6M games in 3.4 training hours
  (`jobs/sky/gpurules.sh`, arm `mgadam`, "money from gadam"). Paired
  with `money0/mold-s2/run/14057347.net`, it is ahead by 0.0033 +/-
  0.0004 on `bench-mgadam`, and by 0.0022 +/- 0.0005 on `bench-money`
  and 0.0025 +/- 0.0005 on `bench-mc0`, 20 and 31% on those two, which
  it did not make. Its doubles lose a third as much on `bench-mc0` and
  as much on `bench-money`. The other money arm, `mold`, the best money
  net before widened to 512,512 and trained the same way, ended 0.0003
  behind it on both of those over two seeds: carrying the cubeful net
  over to money is as good a start, or better. The two seeds differ by
  0.0002 either way; `mgadam-s2` is listed for its lower loss on
  `bench-money`.
- **cubeless: `gpurules/cl-s1/run/29350937.net`, or `gpurules/cl-s2`'s,
  alike.** `reference/cubeless256-5600000.net` widened to 512,512 and
  trained cubeless by the recipe above, 23.8M games in 4 training hours
  (`jobs/sky/gpurules.sh`, arm `cl`). Paired with its start it is ahead
  by 0.0031 +/- 0.0004 on `bench-cl512` and 0.0032 +/- 0.0004 on
  `bench-cl256`, about half. `cl-s1` is ahead of `cl-s2` by 0.0003 +/-
  0.0002 on `bench-cl256`.
- **dmp: `gpurules/dmp-s1/run/27070609.net`, or `gpurules/dmp-s2`'s,
  alike.** `reference/dmp256-5600000.net` widened to 512,512 and trained
  dmp by the recipe above, 21.5M games in 4 training hours
  (`jobs/sky/gpurules.sh`, arm `dmp`). Paired with its start it is ahead
  by 0.0027 +/- 0.0002 on `bench-dmp512` and 0.0025 +/- 0.0004 on
  `bench-dmp256`, about half. The two seeds differ by 0.0001 +/- 0.0002.
  Its run stopped at 4 hours with the rate at 0.18 of its peak, not 0.1:
  the episodes were set by the cubeful rate of games, and dmp's games
  are longer. It may gain more by finishing the schedule, or at a
  higher rate, since dmp's values span a third of the others' range.
- **The best before, cubeful: `grow512b/w512-s1/run/14512311.net`, or
  `grow512b/w512-s2`'s, alike.** 512,512 relu, tesauro: `cube0c/cube0-s1/run/9279906.net`
  widened to 512,512 by `widen` and trained cubeful for 16 hours, sextet,
  alpha 0.0005 (`jobs/sky/grow512b.sh`). Paired with the net it grew
  from, each is ahead on all three benchmarks, by 0.0006 to 0.0012, and
  ahead of the same start trained 16 hours at 256,256 by 0.0006 on
  `bench-ref`. The gain is in checker play; the doubles are as good as
  before. It costs about 3 times as much a ply, in training and in play.
  The two seeds differ by 0.0001 +/- 0.0002 on `bench-ref`, so neither
  is the better; `w512-s1` is listed first for that 0.0001.
- **Its start, `cube0c/cube0-s1/run/9279906.net`.** 256,256 relu,
  tesauro: `reference/cubeless256-5600000.net` trained cubeful for 8
  hours with the cube at 0-ply (`jobs/sky/cube0.sh`). Its doubles lose a
  sixth of what `reference/cubeful256-5500000.net`'s do on `bench-ref`.
  Six more hours of training, by sextet or Bellman at alpha 0.001 or
  0.0005, did not improve it on `bench-ref`
  (`jobs/sky/finish256.sh`), though it gained about 0.0006 on the other
  two, which its own line made: at 256,256 it has stopped improving.
  Widened to 512,512 and trained 7 hours at alpha 0.001, it gained about
  0.0004 on `bench-ref` (`jobs/sky/grow512.sh`), but one seed diverged
  three times at that rate; `jobs/sky/grow512b.sh` above is the same at
  0.0005 for 16 hours.
- **The best before, money: `money0/mold-s2/run/14057347.net`, or
  `money0/mold-s1`'s, alike.** 256,256 relu, tesauro, jacoby. The
  `money0` experiment (`jobs/sky/money0-cube0.sh`) trained two starts for
  8 hours each under the jacoby rules with the cube at 0-ply, two seeds
  each:
  - arms `mold-s1` and `mold-s2` started from
    `money256/c2/money/5500000.net`, which learned the cube at 1-ply;
  - arms `mc0-s1` and `mc0-s2` started from
    `cube0c/cube0-s1/run/9279906.net`, cubeful, cube at 0-ply.

  The `mold` runs' doubles lose a fifth or less of what
  `money256/c2/money/5500000.net`'s do on both benchmarks. The `mc0`
  runs ended 0.0003 to 0.0004 behind the `mold` runs on both
  benchmarks, even `bench-mc0`, which `mc0-s2` made, so
  `money256/c2/money/5500000.net` was the better start then; `gpurules`
  found the reverse with the much stronger `optsplit2/gadam-s1` as the
  cubeful start.

**Against gnubg and PureTD.** Every benchmark has gnubg 1.07 at 0, 1
and 2-ply scored on it by `tools/gnubg/`, and PureTD's published nets
(`best_models/`) by `score <bench> puretd:<export> <net>`, each as it
plays, the same way and on the same decisions as fern's nets. PureTD
decides at 0-ply. All decisions, the doubles alone in brackets; gnubg's
choices are kept beside each benchmark as `gnubg-<ply>.txt`:

| cubeful | bench-gadam | bench-ref | bench-cube0 | bench-c3m |
| ------- | ----------- | --------- | ----------- | --------- |
| `optsplit2/gadam-s1/run/35879906.net`, fern's best | 0.0041 (0.0028) | 0.0069 (0.0037) | 0.0059 (0.0044) | 0.0062 (0.0042) |
| PureTD `cubeful_money_512_512_256_256` | 0.0043 (0.0073) | 0.0062 (0.0034) | 0.0056 (0.0047) | 0.0052 (0.0047) |
| PureTD `cubeful_money_512_512_256` | 0.0049 (0.0083) | 0.0079 (0.0037) | 0.0070 (0.0099) | 0.0058 (0.0072) |
| gnubg 0-ply | 0.0068 (0.0094) | 0.0088 (0.0051) | 0.0087 (0.0075) | 0.0077 (0.0084) |
| gnubg 1-ply | 0.0043 (0.0071) | 0.0064 (0.0033) | 0.0059 (0.0057) | 0.0059 (0.0080) |
| gnubg 2-ply | 0.0023 (0.0030) | 0.0048 (0.0020) | 0.0038 (0.0026) | 0.0035 (0.0023) |

| money | bench-mgadam | bench-money | bench-mc0 |
| ----- | ------------ | ----------- | --------- |
| `gpurules/mgadam-s2/run/26640000.net`, fern's best | 0.0040 (0.0017) | 0.0088 (0.0045) | 0.0056 (0.0025) |
| PureTD `cubeful_money_512_512_256_256` | 0.0022 (0.0010) | 0.0076 (0.0037) | 0.0038 (0.0010) |
| PureTD `cubeful_money_512_512_256` | 0.0037 (0.0015) | 0.0081 (0.0040) | 0.0057 (0.0015) |
| gnubg 0-ply | 0.0073 (0.0126) | 0.0110 (0.0049) | 0.0083 (0.0126) |
| gnubg 1-ply | 0.0052 (0.0123) | 0.0086 (0.0049) | 0.0070 (0.0162) |
| gnubg 2-ply | 0.0023 (0.0019) | 0.0067 (0.0033) | 0.0033 (0.0013) |

| cubeless | bench-cl512 | bench-cl256 |
| -------- | ----------- | ----------- |
| `gpurules/cl-s1/run/29350937.net`, fern's best | 0.0030 | 0.0032 |
| PureTD `cubeless_prob5_512_512_256_256` | 0.0015 | 0.0025 |
| PureTD `cubeless_money_512_512_256_256` | 0.0019 | 0.0029 |
| PureTD `cubeless_money_512_512_256` | 0.0025 | 0.0033 |
| gnubg 0-ply | 0.0040 | 0.0048 |
| gnubg 1-ply | 0.0026 | 0.0031 |
| gnubg 2-ply | 0.0011 | 0.0017 |

| dmp | bench-dmp512 | bench-dmp256 |
| --- | ------------ | ------------ |
| `gpurules/dmp-s1/run/27070609.net`, fern's best | 0.0021 | 0.0030 |
| PureTD `dmp_512_512_256_256` | 0.0019 | 0.0031 |
| PureTD `dmp_512_512_256` | 0.0028 | 0.0035 |
| gnubg 0-ply | 0.0037 | 0.0043 |
| gnubg 1-ply | 0.0020 | 0.0031 |
| gnubg 2-ply | 0.0012 | 0.0020 |

At 0-ply, PureTD's 4-layer nets are fern's equal or better on every
benchmark, though every one was made by a fern net. Paired decision by
decision with fern's best net, its 4-layer net less fern's is:

- cubeful: +0.0002 +/- 0.0010 on `bench-gadam`, -0.0008 +/- 0.0005 on
  `bench-ref`, -0.0003 +/- 0.0005 on `bench-cube0` and -0.0010 +/-
  0.0005 on `bench-c3m`. The gain is in checker play; its doubles are
  level, but for `bench-gadam`, where they lose 0.0045 +/- 0.0044 more.
- money: -0.0018 +/- 0.0003 on `bench-mgadam`, -0.0012 +/- 0.0006 on
  `bench-money` and -0.0018 +/- 0.0004 on `bench-mc0`: 14 to 45% less.
  Most of it is checker play; its doubles and takes are ahead too, but
  within two errors.
- cubeless: -0.0015 +/- 0.0002 on `bench-cl512` and -0.0007 +/- 0.0003
  on `bench-cl256` for its prob5 net, and -0.0011 and -0.0003 (+/-
  0.0002) for its equity net.
- dmp: -0.0002 +/- 0.0001 on `bench-dmp512` and +0.0001 +/- 0.0002 on
  `bench-dmp256`, level.

PureTD's 3-layer nets are behind its 4-layer ones everywhere. Against
fern's best they are behind on cubeful but for `bench-c3m`, and on dmp;
level on money; and on cubeless ahead on `bench-cl512` (-0.0005 +/-
0.0002) and level on `bench-cl256`. gnubg at 0-ply is behind fern's best
on every benchmark, by 0.0010 to 0.0033 by the losses alone, and its
doubles are worse on every benchmark with a cube. gnubg at 1-ply is
about level with fern's best at 0-ply, but behind on `bench-mgadam` and
`bench-mc0`; at 2-ply it is ahead on every benchmark. The benchmarks are
fern's own self-play rolled out by fern, so the comparison leans fern's
way, which makes PureTD's lead the more telling.

How much it leans can be bounded for one cause. A play outside a
record's candidates was never rolled out and is charged the record's
worst loss; the benchmark's own net never misses, but PureTD's 4-layer
nets and gnubg each miss 30 to 130 moves of about 2,000. Their misses
were charged 0.0001 to 0.0016 a move decision (PureTD) and 0.0003 to
0.0016 (gnubg 0-ply), and fern's best 0.0000 to 0.0013. On the move decisions where neither side missed, the
paired move loss of PureTD's 4-layer net less fern's best is -0.0010 on
`bench-gadam`, -0.0013 `bench-ref`, -0.0014 `bench-cube0`, -0.0014
`bench-c3m`; -0.0022 `bench-mgadam`, -0.0021 `bench-money`, -0.0021
`bench-mc0`; -0.0017 (prob5) `bench-cl512`, -0.0009 `bench-cl256`;
-0.0003 `bench-dmp512` and -0.0000 `bench-dmp256` (each +/- 0.0001 to
0.0006): PureTD's lead in checker play is the same or larger there, so
the charge does not explain it. gnubg 0-ply less fern's best on the same
footing is +0.0007 to +0.0023, behind on every benchmark; gnubg 1-ply
-0.0012 to -0.0001, a little ahead on most; and gnubg 2-ply -0.0033 to
-0.0011, ahead on all. The other lean, that the candidates and the
rollout are a fern net's, is not measured: that needs benchmarks of
each engine's own (fg-7xk).

**In play.** The same nets as sides in a game (`match`), each under its
own rules, 40,000 games with paired dice, seed 21, every side at 0-ply,
fern's points a game +/- its standard error (fern 8344ac9). These are
game results, beside the losses above and not in place of them:

| rules | fern's net | vs gnubg 0-ply | vs PureTD 4-layer |
| ----- | ---------- | -------------- | ----------------- |
| money | `gpurules/mgadam-s2/run/26640000.net` | +0.058 +/- 0.013 | -0.060 +/- 0.013 (`cubeful_money`) |
| cubeless | `gpurules/cl-s1/run/29350937.net` | +0.024 +/- 0.006 | -0.025 +/- 0.006 (`prob5`), -0.028 +/- 0.006 (`cubeless_money`) |
| dmp | `gpurules/dmp-s1/run/27070609.net` | +0.026 +/- 0.005 | -0.003 +/- 0.004 (`dmp`) |
| cubeful | `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net` | +0.079 +/- 0.013 | -0.024 +/- 0.013 (`cubeful_money`), +0.032 +/- 0.013 (3-layer) |
| cubeful | `optsplit2/gadam-s1/run/35879906.net`, its start | +0.053 +/- 0.013 | -0.041 +/- 0.013 (`cubeful_money`), -0.003 +/- 0.013 (3-layer) |

fern beats gnubg 0-ply under every rules, trails PureTD's 4-layer nets
under money and cubeless, and is level with it at dmp, as the losses
above have it. Cubeful (fern 2c8a693; PureTD's cubeful net is jacoby-
trained, played here without jacoby), the third layer of `deep3` closes
about half the gap to PureTD's 4-layer net and puts fern ahead of its
3-layer one; at 1-ply gnubg is level with it, -0.038 +/- 0.026 over
10,000 games. Every `deep3` arm's nets beat their 512,512 control and
their start in play, as on the benchmarks (`jobs/sky/deep3.sh`).

Where PureTD's lead comes from shows in how the games ended (`match`'s
breakdown, same games). Cubeless, it is gammons: each side wins about
14,400 single games, but PureTD wins 5,500 gammons to fern's 5,105,
-0.020 of the -0.025. Under money, gammons (-0.029) and singles (-0.025)
both trail, -0.048 of it from games where the cube was turned and only
-0.005 from drops, so it is the play in gammonish, cubed games rather
than the cube calls. At dmp, where a gammon counts as one game, PureTD
wins 2,988 backgammons to fern's 1,178 for nothing. On the cubeful
benchmarks deep3's third hidden layer (`deep3/...dlo-s1`) closes most
of PureTD's lead in checker play where neither missed: -0.0009 to
+0.0001 a move, where its parent `optsplit2/gadam-s1` trailed by 0.0010
to 0.0014;
whether depth does the same for money and cubeless is fg-t36.3.
It is not that fern's values are off in gammonish positions: on
`bench-cl512`'s 2,024 positions after each move record's best play,
`cl-s1`'s 0-ply equity is as close to the benchmark's rollout as
PureTD `prob5-4l`'s (rms 0.027 to 0.031, mean +0.005 to +0.004), and
against 200 games played out from each it is as close at every share of
gammons; PureTD's five probabilities are also on the mark, within 0.001
of the frequencies played out. So the cubeless gap is in which plays the
values pick, not in their level (fg-f61).

At 0-ply, paired decision by decision on `bench-cube0`, gnubg less
`cube0c/cube0-s1/run/9279906.net` (the benchmark's own) is -0.0007 +/-
0.0007 over all decisions: level on moves (-0.0000 +/- 0.0007), and
ahead on doubles (-0.0031 +/- 0.0025) and takes (-0.0068 +/- 0.0048). On
`bench-ref` gnubg is ahead of `reference/cubeful256-5500000.net`, the
benchmark's own, by -0.0031 +/- 0.0008, nearly all of it doubles. On
the fernbm 1 `bench256` files, which `score` refuses but whose moves
still stand, gnubg at 2-ply loses 0.0015 on cubeless and 0.0021 on dmp.

The other `reference/` nets in the bucket are copies of money256's
first two stages: `dmp256-5600000.net` of `money256/c2/dmp/5600000.net`
and `cubeless256-5600000.net` of `money256/c2/cubeless/5600000.net`.
`cube0c/cube0-s1` and money256's cubeful stage both started from the
cubeless one. The 128-wide
ones, `dmp128`, `cubeless128` and `tpd128`, and money128's nets, are of a
retired encoding and do not load.

## Bearoff databases

A database covers the positions where an invariant holds for both sides:
no checker on the bar or above point `P`, and at most `C` on the board.
Every play keeps it, since checkers only move down and off, so the
successors of a covered position are covered or end the game. The
database is solved from its own values and the rules alone, with no net at
its edge: the pairs are taken in order of the sum of the two pip counts,
which every play lowers, and each is the Bellman backup over the 21 rolls
of its successors, which come from `expand`, so the bearing-off rules are
the generator's own. The result does not depend on the thread count.

A side's positions are numbered by how many checkers it has, fewer
first, and within that by the combinatorial number system, so a side has
`N = C(C + P, P)` positions and keeps its number in every database of its
`P`. Pairs are stored in blocks by the two sides' checker counts, and the
blocks in shells by the larger count. So for every `k` up to `C`, the
database of `k` checkers is the start of the file of `C`: (14,6) is the
first half of (15,6), the half where neither side still has all its
checkers, which is where a race spends nearly all its time.

dmp and cubeless store one float a pair. Cubeful and jacoby store three,
side by side, by the cube's place, with the player on turn not doubling
now: centred, theirs, the opponent's. Where the player may double, lookup
decides from the stored values, as everywhere else in fern: a double is
taken when `2 * owned < 1`, and made when that beats holding. The solver
decides the same way, so the two agree to the bit. Values are like the
net's, the equity of the player on turn per unit of the cube, and the
cube's level does not enter. Under jacoby a gammon counts in every slot
but the centred one. Values agree with gnubg's own two-sided database to
the three places it prints. `build/test` checks every pair of several
databases under each of the four rules against the 1-ply backup of their
own values through `expand` and the game's scoring, P = 12 among them, and
that each smaller database is the start of a bigger one;
`FERN_BEAROFF_FULL=1 build/test` adds bigger ones, such as 15 checkers on
4 points, in about half an hour.

Lookup must be fast, for rollouts and play. One vector test checks the
invariant, a table read per point ranks each side, two find the block and
one gets the value: 17 to 23 ns a position on this laptop with the pages
in memory. The file, a 64-byte header and the floats, is mapped with
`mmap`, so a run reads only the pages it touches, and the system keeps
them. Self-play on an AWS VM with 64 GB and a local NVMe disk read 225 to
550 MB of a (15,6) file, 12 or 35 GB, in 3,000 to 10,000 games. Looking up
every successor of a ply took 30 to 150 us at first, from the disk, and 5
to 35 us after a thousand games, against 500 to 800 us for the net. Asking
the system to read the file ahead was tried and dropped: Linux read
nothing, and games touch too little of the file for it to matter. A file
holds `(N - 1)^2` pairs: with the cube, C=6 P=6 is
10 MB and C=9 P=6 is 300 MB; without it C=9 P=6 is 100 MB; C=15 P=6 is 12
GB without the cube and 35 GB with it, and the build needs that much
memory.

A database serves one rules. `load bearoff` refuses one of other rules
than the loaded net's or the game's in progress, `load weights` refuses a
net of other rules than the loaded database's, `new game` refuses to
start a game of other rules, and `match`, `compare` and `rollout` refuse
too.

Everything that plays or searches uses a loaded database the same way:
the database's value of any covered position in place of the net's, and
its cube equities in a covered position. So the player at the prompt,
`hint`, both sides of `match` and `compare`, training's probe, and the
search of `sample` and `score` all play those races perfectly. A rollout
stops a game at the first covered position and scores it by the exact
value. The player would play on from there perfectly, so this removes the
noise and the net's error from the rest of the game; the rollout's value
is then that of the net until the race is covered and perfect play after.
The benchmark's header names the database by `rollout.bearoff`, its
checkers, points and hash. `sample` skips the decisions of covered
positions, which the database answers exactly and which would only make a
benchmark easier, and its header names the database by `sample.bearoff`;
a rollout of that sample needs the same database loaded.

`set bearoff training` says how `train` uses the loaded database, which
must be of the run's rules:

- `off`, the default: not at all, exactly as without one.
- `backup`: wherever a successor is covered, the target takes its exact
  value, under every backup and for the cube's turned successors too, and
  moves are chosen by it. Games play on through covered races, whose
  targets are then exact, so the net learns them and plays well without
  the database.
- `stop`: the same targets, and each game ends at its first covered
  position, which goes untrained. That saves the plies of the race's end,
  but the net never learns the races the database covers, so it comes to
  need the database. Each progress line gives the share of games that
  ended there.

A net trained by `stop` records its requirement in its checkpoint: a
database of at least its checkers on at least its points, of its rules.
Where two databases overlap their values agree to the bit, so a bigger one
plays the required races exactly as the required one. `new game`, `match`,
`compare`, `sample`, `score`, `rollout` and training's probe refuse such a
net without one; `set bearoff requirement off` lets it play anyway, with a
warning each time, for measuring what it loses. `save weights`, `widen`
and `deepen` keep the requirement, and a run that starts from it under
other rules drops it. Checkpoints from before the requirement have none.

A run trained with a database records it in `config.json`, as `"bearoff"`,
the file, `"bearoff hash"` and `"bearoff training"`. `resume` loads the
file from there and refuses it if its hash has changed.

Big databases are built on SkyPilot spot VMs, one job per rules, into
`s3://fern-runs/bearoff/<rules>-<C>-<P>.db`:

    tools/sky/bearoff-launch.sh 15 6                  # all four rules
    tools/sky/bearoff-launch.sh 15 6 cubeful jacoby   # or some
    aws s3 cp s3://fern-runs/bearoff/cubeful-15-6.db ../runs/bearoff/

A job runs `tools/sky/bearoff.sh` on an `r7i.12xlarge` (384 GB, 48 vCPUs),
uploads the database with its log and the commit it was built at, and
marks it done; launching again skips a database that is done. A build has
no checkpoints, so a VM taken away starts it again.

## Checkpoints

A checkpoint is a small header (rules, layer sizes, encoding, games trained) and the
weights as plain floats, written to a temporary file and renamed into place.
The cube's five inputs are one-hot: centered or the mover's, each with or
without a double available this turn, and the opponent's, when the mover
can never double. Version 3 checkpoints (`fernnet3`) had a sixth, the
opponent's cube with a double available, which no position has; they load
with it dropped and keep their hash, and are saved as version 4
(`fernnet4`).
The float order does not depend on `NET_LANES`, so a checkpoint from an AVX2
build loads on an AVX-512 or arm64 one.

Beside each checkpoint of a run, `<games>.state` holds what else training
needs to go on: each slot's game, dice and place in its step, and the
optimizer's moments and step count, the GPU learner's included. A new run
writes `0.state`; `resume` loads the state of latest.net's games, so a run
stopped and resumed trains exactly as one that was not, on the same build
and machine, to the bit. A state names its checkpoint by the hash of its
file, and one that is not of latest.net, or of another optimizer or number
of slots, is refused. A run from before states were kept resumes as every
run did then, its dice from the seed and the games and its moments from
zero, with a warning.

## Testing

`test/test.c` has hand-checked rule cases, invariants, and a golden digest of
the generator's output. `test/reference.c` is a plain one-roll generator kept
only for testing, and `expand` must match it play for play and in the same
order, on random games and on odd boards. The digest was captured from a build
that matched gnubg's `GenerateMoves` directly, and `expand` reproduces it. If
the digest changes, the generator's behaviour has changed.

`test/successors.c` checks the generator against 18,963 positions from 10
games recorded by the sibling project speedy (`test/data/README.md`): each
must have exactly the recorded successors, and each of the 429,226 recorded
moves must read back, with `play_parse`, as the play that reaches its board.

The tesauro encoding is checked by hand on the points, bars and borne-off
counts, and its sparse form against its dense one on random boards.

`make test` takes about 100 seconds.
