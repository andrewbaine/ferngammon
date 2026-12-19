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
    make -j8 test   # tests, including a scripted training job, 8 at once
    make asan       # tests under ASan and UBSan
    make tsan       # tests under TSan
    make gcc        # build and unit tests under gcc 13 in docker, or local gcc
    sh tools/sky/check.sh asan tsan gcc   # any of those three on a VM

`fern` reads commands, one per line, from stdin. At a terminal it gives a
prompt with line editing, if libedit was found at build time (macOS has it;
on Linux it is libedit-dev; `make LIBEDIT=` builds without). Commands typed there are kept in
`~/.fern_history`, or the file `FERN_HISTORY` names, so the up arrow recalls
them in later sessions too. `fern <file>` reads commands from a file, and
`fern --exec <command>` runs one. A training job is a script:

    set cube use off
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
duplicate or unknown keys. Its keys are `version` and the names of the
training settings, as `set` takes them (`cube use`, `hidden`, `alpha`,
`schedule end`, `train ply` and the rest), with what the run records
beside them: `from` and `from games` for a run started from loaded
weights, `start` for a schedule's first game, and `bearoff` and `bearoff
hash` for the database it trains with, from `load bearoff`. The
checkpoint's rules, encoding, widths and activations must match it. A failed resume leaves the live net and settings
unchanged. To extend a finished run, raise `episodes` in `config.json` and
resume. SIGINT or SIGTERM makes training checkpoint after its current ply
and stop. Match and sampling jobs cancel between plies, discarding incomplete
results. A signal stops further script commands and exits with `128 + signal`
(130 for SIGINT, 143 for SIGTERM). At the interactive prompt, Ctrl-C instead
returns to the prompt; SIGTERM still exits. `load weights <file>` gives the game at the prompt a net to play and
hint with, or starts a new run from its weights. `help` lists the rest:
`save weights`, `selfplay`, `bench`, `match`, `moves`, and the game's commands.
`help <prefix>`, such as `help set cube`, lists only the commands that start
with it, each with its notes; a prefix no command starts with is an error.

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

`set match reference <net>`, a checkpoint or `puretd:<export>` of the
match's rules, takes the luck of the dice out as well, the estimator of
PureTD's `experiments/head_to_head/variance.py` with beta 1. Every roll
but the opening one is worth, to the player on roll, the reference's
value of its best play less the mean of that over the 21 rolls, times
the cube, with the cube as it stands for the roll (after a take). A
game's luck is the sum from a's side; its adjusted score is its points
less its luck. The luck has mean 0 whoever plays, so the adjusted ppg
estimates the same thing with a smaller error, the more so the better
the reference values positions: a final line gives a's luck a game and
the adjusted ppg, each with its error by pairs, and the progress lines
the adjusted ppg too. Both games of a pair are valued, so a match takes
about twice as long with a 512,512 reference. `set match reference off`
(the default) turns it off. PureTD's published head-to-head figures are
adjusted so, with its 4-layer net of the rules as the reference.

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
  grown, saved, put on the GPU or measured by `noise`. Its weights are
  copied into fern's layout, widths padded to vectors by zeros, and run
  through fern's batched kernels, giving PureTD's values (to the bit in
  fern's build; to 1e-6 where multiply-adds fuse otherwise): about
  58,000 values a second on one laptop core (AVX2) at 512,512,256,256,
  against 38,000 for PureTD's own scalar pass and 100,000 for fern's
  512,512, whose 260,000 multiply-adds a position are 0.57 of its
  460,000.

- `pubeval`: Tesauro's linear benchmark of 1993, the opponent of much of
  the published work since TD-Gammon (`src/pubeval.c`). It plays the
  checkers only: it never doubles and always takes. A weak yardstick, but
  the one with the longest record, and it costs nothing.

As a check of the plumbing, PureTD's 4-layer cubeful net scores +0.067
(se 0.019) a game against gnubg 0-ply here over 20,000 jacoby games, and
its prob5 net +0.058 (se 0.009) cubeless; PureTD reports +0.097 and
+0.049, by a luck-adjusted estimator over 400,000 games. With that
estimator here (`set match reference`, each net its own reference;
fern at 2b19e7f, seed 21, 4,000 games), the cubeful net
scores +0.0996 (se 0.0045) jacoby, raw +0.131 (se 0.046), and prob5
+0.0510 (se 0.0018) cubeless, raw +0.049 (se 0.020): both within 1.3
errors of PureTD's, and each error a tenth of the raw one, worth 100
times the games. gnubg 0-ply beats pubeval by about 0.6 points a game.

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
The cube with gammons off is not a game. A game keeps the rules it
started with, which its net and bearoff database must match: changing one
during a game says so, and takes effect from the next game. gnubg's
`set cube use` takes effect at once, since its one net values a position
under any cube; a fern net, and a bearoff database, is of one rules, and
`load weights` sets the rules to its own, so a game whose rules changed
under it would have no net that fits and be played by the random mover.
gnubg's own `set jacoby on` waits in the same way, for the next session,
and its `show jacoby` names both rules, the one in play and the next.

The game is played at the prompt as in gnubg, under the session's rules, with
gnubg's commands and gnubg's words: `new game` (or `new session`, which also
clears the score), `roll`, `move 13/8 6/5` or just `13/8 6/5` (a source
on its own plays one die from there, whichever the other moves leave:
`13(2) 6(2)` or `13 13 6 6` with 3-3, `24/18 13` with 6-5, `3 2` for
`3/off 2/off`; where the dice could go either way round to different
positions, as in `8 6` with 3-1, it is refused), `double`, `take`,
`drop`, `play` to make the computer move, `end game` to let it play out the game,
`resign` (`single`, `gammon` or `backgammon`, a single game if not said)
to offer to end it for that many points times the cube, answered by
`accept` or `reject` (`agree` and `decline` answer only a resignation),
and `hint`, which before a resignation is answered says whether to accept
it. A resignation scores what the same win at the end would: under
jacoby with the cube in the middle a gammon is a single game. `hint`
shows it as gnubg's does, in points at a cube of 1, so a gammon resigned
there is +1.000 at any cube. gnubg 1.08 then scores it as a gammon (8
points at a cube of 4), against its own `hint` and its own "wins a single
game"; fern scores what `hint` showed (4 points). You are X, gnubg's player 1, at the bottom; fern is
O, player 0, playing the loaded net, which must have been trained under the
session's rules. With no net loaded, O picks a legal play at random, never
doubles, always takes and accepts every resignation, and `hint` is
refused. With one, fern accepts a resignation worth at least what the net
expects of the game at 0-ply, as `hint` shows it, and on its own roll,
before the cube and dice, offers a human the smallest resignation that
gives up no more than that, within 0.01; never what was declined since
the game last moved. `set player` makes either
side human or fern, or renames it; `set board`, `set turn`, `set dice` and
`set cube` set up a position, and `set matchid` reads a gnubg Match ID
back, as fern draws it: the cube, who is on roll, whose decision it is,
the dice, a resignation and the score, the Position ID unchanged. It
refuses an ID of a match, of Crawford or with the cube when the cube is
not in use; a double waiting stays waiting, where gnubg steps back to the
offer; `show board`, `pipcount`, `cube`, `dice`,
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

When a game ends, fern offers to go back over your errors, and the next
game waits for `new game`. `quiz` asks them one by one, in the order you
made them: the board comes up as it stood, with what you chose and what it
lost, and you answer as in a game, with a play, `double`, `roll` (without
doubling), `take` or `drop`. A choice that still loses the threshold is
told what it loses, and you try again; one that does not passes, and then
the quiz shows your choice in the game, the new one and the best. `give up`
shows the answer, `end quiz` leaves, and `quiz` starts again from the top
until the next game starts. `hint` is refused during a question. Both sides'
errors are asked, by name, when both were human; resignations, plays with
only one legal choice and what fern plays for you after `end game` are not.
With no errors nothing is said and the next game starts at once.

`set quiz <threshold>` says what an error is, with the tutor's losses and
levels, and `set quiz off` stops the quiz; the default is `doubtful` at an
interactive terminal or in the browser, and off in a script, whose next
game an offer would hold back. `set quiz ply <n>` is the depth choices are
judged at, 0 to 4 (default 0): at 0-ply by the numbers the tutor and `hint`
give, and deeper by the search, over the plays `score`'s default filter
keeps and the one you chose. `show quiz` tells both, and what is missing if
there can be no quiz, such as a net of the game's rules. Changing either
setting, the net or the bearoff database leaves a quiz under way.

A thread judges each choice as soon as it is made, while the game goes on,
so the game's end waits only for what is left; Ctrl-C ends the wait, and
`quiz` takes it up again. In the browser a wait of over a second is told
over the board, with a button, Stop waiting, that ends it; Ctrl-C at the
terminal ends `gui` itself.

In the browser the quiz's lines go over the board and into the terminal
in colours of their own, the tutor's being yellow: a question or word of
the quiz blue, a miss red, a pass green and an answer given up orange.
Beside the board, from the offer until the next game, a new threshold,
depth, net or database, the quiz is listed a question to a row: the
position as a small board, what was played and what it lost, how the
question went (asked now, passed, passed after misses, given up) in the
same colours, and once it is answered the best and what passed. The best
of a question not yet answered stays hidden. Every answer of the server
carries the list as `quiz`, null when there is none.

How long judging takes, by `tools/quiz-time.py` with a 512,512,512 jacoby
net on a 16-cpu Linux sandbox that was busy with other work (load 11 to
28), so an idle machine should do better. Seconds a decision are the
median over games, with the least and most; the wait at the game's end is
for games played at once, with no time to think, the worst case:

| ply | games | s a decision           | wait, median | wait, most |
|-----|-------|------------------------|--------------|------------|
| 0   | 20    | 0.0027 (0.0019-0.0037) | 0.001        | 0.004      |
| 1   | 20    | 0.036 (0.017-0.066)    | 1.3          | 2.5        |
| 2   | 5     | 2.0 (0.8-3.1)          | 94           | 120        |

With 2 s of thought a choice, over 3 games, the wait was at most 0.012 s at
1-ply, and at 2-ply 0.25 s in the median and 107 s at most. Deeper was
timed on one decision only, the first play of a game, which is dearer than
most: 0.0064 s at 0-ply, 0.14 at 1, 6.4 at 2, 286 at 3 and 8170 (2 h
16 min) at 4. So 3 and 4-ply are for leaving to run, not for play.

    tools/quiz-time.py <net> --ply 0,1 --games 20
    tools/quiz-time.py <net> --ply 2 --games 5
    tools/quiz-time.py <net> --ply 1,2 --games 3 --think 2
    tools/quiz-time.py <net> --ply 0,1,2,3,4 --games 1 --decisions 1

`gui [port]` moves the prompt to a browser, at `http://127.0.0.1:<port>/`
(default 8086), over a board drawn from each board the game draws, until
Ctrl-C or `quit` there. Up and Down recall the lines typed there, and
Ctrl-R searches them backwards as readline does (Escape or Ctrl-G gives
up the search). The page keeps the last 1000 in the browser's
localStorage, so they come back after a reload or a restart of fern:
apart from `~/.fern_history`, and apart for each host and port the page
is opened at. The page keeps the game's Position ID and Match ID
in its URL, as `?pos=<id>&match=<id>`, so that a reload after fern
restarts, or a bookmark, finds the game again: on loading, if fern's game
is not that one, the page starts a game if there is none and sends `set
board` and `set matchid`. A refusal, such as a cube in a session without
one, is printed and leaves the URL as it was. The URL holds only the
position, the cube, the dice, a resignation and the score: not the game
record, the rules, the net, the players' names or any setting. Each
command that moves the game on adds a page to the browser's history, so
Back and Forward step through the game, a command at a time: the page
sets the entry's game in fern as a reload does. fern keeps no game
record to step through; the two IDs are all of a game it needs, the
session's score included, but for the count of games played, which a
step back past a game's end does not undo. A roll after stepping back
throws new dice. Stepping back from a game's end, or from its quiz, gives
up the quiz, as it starts a new game to put the position in.

Only the page itself may drive fern: a request whose `Host` is not
`127.0.0.1:<port>` or `localhost:<port>`, or whose `Origin`, if it has
one, is not `http://` and one of those, is refused with 403. Another
site open in the browser, or a hostname rebound to 127.0.0.1, cannot
send fern commands, which can read and write files.

fern runs one command at a time, and answers nothing else meanwhile, but
for a command that has waited over a second for the quiz's judging. Then
`GET /state` has a `"judging"` that says so, with the command's number as `"command"` and
the `"frames"` and
`"text"` of what the command has drawn and printed so far, so that the
page shows a game's last moves and who won before the wait is over;
`POST /stop` ends the wait, and another command, as from a second tab, is
refused with 503. A page loaded during the wait, as by a reload, shows
what the command has drawn and printed too. The command's answer goes
only to the page that sent it, so fern keeps the answer of the last
command that waited, and `GET /state?command=<number>` has its `"frames"`
and `"text"` once the wait is over: the page loaded during the wait asks
for them, and shows what the command printed after it.

fern serves the embedded page by default. To edit the page while
playing, start `FERN_GUI_HTML=src/gui.html build/fern --exec gui` from the
repository root. Edit the file and refresh the browser: fern reads it on
each `GET /`, without restarting the game. If the file cannot be read,
refresh again after fixing it.

To work on fern's side of it, `tools/gui-dev.sh [setup] [port]` rebuilds
fern and restarts it in the gui whenever a file in `src/` or the Makefile
changes, serving `src/gui.html` as above. `setup` is a fern script run
first on each start, such as `load weights <net>`; the port (default
8086) stays the same, so the page's URL keeps working. It needs
[watchexec](https://watchexec.github.io/). The page polls `GET /state`
once a second, and `/state` carries an id that each `gui` picks when it
starts: when the id changes, the page reloads itself, and its URL puts
the game back.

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
their paired difference, overall and split by class of position (contact,
pips behind, checkers back, the cube's place), each loss in the split
capped at `set score cap` if it is set; either may be
`puretd:<export>`, a PureTD net deciding as it does in play, at 0-ply. And `score-run <bench> <dir> [<every>]` scores a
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
  out by PureTD's 4-layer net of the rules (`jobs/sky/puretd-bench.sh`)
  and, for money, by its stronger 5-layer one
  (`jobs/sky/puretd-5lw-bench.sh`), and, once they are made, from
  gnubg's rolled out by gnubg. These lean away from fern, so a lead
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
about 0.013 points a game under money and 0.005 at dmp
(`docs/results.md`, "In play").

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
| `src/judge.*`      | What each choice of a game lost, on a thread of its own, for the quiz (`docs/quiz.md`) |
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
| `src/gpu_dev.h`    | What `gpu.c` asks of the device side, `gpu.cu` or `gpu_none.c` |
| `src/gpu_none.c`   | The device side in a build without CUDA: no device    |
| `src/config.*`     | The flat JSON of a run's `config.json`                |
| `src/rng.h`        | Seeded PCG32 and unbiased dice                        |
| `src/log.*`        | `log_line`: log lines stamped with the local time     |
| `src/hash.h`       | FNV-1a for checkpoint, benchmark and build identities |
| `src/stop.h`       | Cancellation flag shared by signal handlers and threads |
| `src/main.c`       | Command reader: scripts, training jobs, the prompt    |
| `test/test.c`      | Unit tests, invariants, golden digest; runs them by name |
| `test/unit.sh`     | One unit test of a build, as `make -j test` and `asan` run them |
| `test/reference.*` | Plain one-roll move generator, used only as an oracle |
| `test/successors.c` | Successor goldens from speedy (`test/data/`)         |
| `test/smoke.sh`    | End-to-end scripted training job against `build/fern` |
| `test/gnubg-ports.sh` | Two ferns' gnubgs never share a port, nor does fern talk to itself; Linux with gnubg only |
| `test/gnubg-ports.c` | What it preloads, to make both faults certain           |
| `test/rollout-launch.sh` | `rollout-launch.sh` and `sample-launch.sh`: inputs put in the bucket by the job, a sample taken from a finished run, other inputs and mixed builds refused |
| `test/sky-api.sh`  | `tools/sky/api.sh` against stand-ins for the server |
| `test/analysis.sh` | `score-hours.sh`, `contrast.sh`, `compare.sh` and `chart.sh` on a made-up experiment, with stand-ins for the bucket, gnuplot and fern |
| `test/launch.sh`   | `launch.sh` names the runs sky failed to launch, and fails; refuses unknown names |
| `test/names.sh`    | Run names and `launch.sh`'s checks against `jobs/runs.tsv` |
| `test/fingerprint.sh` | Dirty source or new flags change a build's identity |
| `test/agents-size.sh` | `AGENTS.md` is at most 24 KiB, so that Codex, which stops at 32 KiB, reads it whole |
| `test/signals.sh`  | `fern`'s signal handling, signalling only its own children |
| `test/pbt-signals.sh` | `tools/pbt.sh`'s signal handling, in its own session |
| `test/session.c`   | `test-session`: runs a signal test in a session of its own |
| `test/bearoff_probe.c` | `bearoff-probe`: a bearoff database in use; not a test |
| `test/ply_agree.c` | `ply-agree`: where 2-ply play differs from 0-ply's, in 0-ply self-play and on a benchmark; not a test |
| `tools/fingerprint.c` | A build's identity: hash of compiler, flags and sources |
| `tools/gcc.sh`     | `make gcc`: the tree built and tested under gcc 13 in docker, or the local gcc |
| `tools/embed.c`    | A file as a C array: how `gui.html` gets into `fern`  |
| `tools/gui-dev.sh` | The gui's dev loop: rebuild and restart fern on each change |
| `tools/quiz-time.py` | How long the quiz takes to judge a decision, and the wait at a game's end, at each depth |
| `tools/hooks/`     | Git hooks: no commits on main, push main on a land; `tools/install-hooks.sh` installs them |
| [`docs/experiments/`](docs/experiments/README.md) | Experiment records, template and worked example |
| [`docs/agents/`](docs/agents/beads.md) | How agents follow AGENTS.md: beads, landing, experiments and the cloud, benchmarking |
| `tools/sky/launch.sh` | Training runs as SkyPilot spot jobs                |
| `tools/sky/arm*`   | One arm of an experiment on a VM, run by `launch.sh`; `arm-gpu.yaml` on a GPU |
| `tools/sky/contrast.sh` | Two arms at the end of their runs, paired by seed |
| `tools/sky/score-hours.sh` | An experiment's runs scored at equal training hours |
| `tools/sky/compare*` | Two arms paired by seed at equal hours, with matches; `compare-job*` on a VM |
| `tools/sky/bench*` | `bench` on a VM, by backup, cube and threads         |
| `tools/sky/check*` | `make asan`, `tsan` and `gcc` on a VM, by `make -j`, with the tree as it stands |
| `tools/sky/gpu-*`  | GPU VMs: `gpu-check` the VM, `gpu-test` `make CUDA=1 test` and bench, `gpu-learn-rate` the learner's speed, `gpu-same` whether a type trains as g6.4xlarge does |
| `tools/sky/ply-rate.yaml` | `train`'s speed on a GPU VM at each `train ply`, from the best nets |
| `tools/sky/api.sh` | Brings up the SkyPilot API server's container before a launch |
| `tools/sky/server.md` | The SkyPilot API server: login, AWS, version, setting it up |
| `tools/sky/iam/`   | The AWS policies of the API server and its clusters |
| `tools/beads/server.md` | The beads database server: its users and passwords, changing them, backup and restore |
| `tools/aws/host-s3/` | The Mac's default AWS identity: a role that may read and write `s3://fern-runs` and no more |
| `tools/aoe/s3-read/` | Read-only `s3://fern-runs` for aoe sandboxes: the role's policies, the host hook that hands out twelve hours of it, and how to start a collector |
| `tools/sky/names.sh` | Run names; `jobs/runs.tsv`, every id and what it is |
| `tools/sky/inputs.sh` | Puts a sample's or rollout's inputs in the bucket, from its job, a rollout's sample from a finished sample run if told to, and refuses a clash with the run's |
| `tools/sky/rollout*` | Rollout shards as SkyPilot spot jobs (`docs/rollouts.md`) |
| `tools/sky/sample*` | A rollout's sample as a SkyPilot spot job (`docs/rollouts.md`) |
| `tools/sky/stages*` | A curriculum of runs as one SkyPilot spot job       |
| `tools/sky/chart.sh` | An experiment's losses by training hour, as a chart |
| `tools/sky/bearoff*` | Bearoff database builds as SkyPilot spot jobs; `bearoff-probe*` runs `bearoff-probe` |
| `tools/pbt.sh`     | Population based training of the rates, driving fern  |
| `tools/gnubg/`     | gnubg's loss on a benchmark, scored as `score` scores a net: `run.sh` drives `choose.py` inside gnubg, `score.py` scores its choices |
| `tools/puretd-export.py` | A PureTD checkpoint as the export `puretd:` reads, without torch |
| `jobs/`            | Training jobs, run from a worktree into `../runs/`    |
| `.pi/prompts/`     | The agents' `/work` (take up a bead) and `/ltp` (land the plane), for Pi |
| `.claude/commands/` | The same two for Claude Code: symlinks to `.pi/prompts/`, so edit them there |
| `.agents/skills/`  | The same two for Codex, as skills called `$work` and `$ltp`: each tells the agent to follow its `.pi/prompts/` file |
| `docker/agent/`    | The aoe sandbox image for agents: Claude Code, Codex, Pi, bd, SkyPilot, AWS CLI, gnubg, GitHub's host keys, all pinned |
| `docker/sky-server/compose.yaml` | The SkyPilot API server's container (`tools/sky/server.md`) |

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

To train under cubeful or Jacoby rules, start from a trained cubeless or
dmp net that already plays the checkers. Load its weights before starting
the new run. From random weights, self-play under the cube can collapse
into a drop attractor in which every game ends at the first double, leaving
the net no checker play to learn from. In the
[December 18 pilot](docs/experiments/early1024.md#design-2026-12-18),
a 512,512 Jacoby net (adam 1e-4, batch 1024, 256 slots, sampled, seed 2101)
dropped 95% of doubles at 1,000 games, 99% at 20,000 and 100% from
40,000 on. Its TD error reached zero from 160,000 games, and its probe
against random stayed at 72.5% wins from 100,000. Cubeful gave the same
figures through 100,000 games. Under cubeless rules, the same settings
won every probe game by 20,000 games.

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

PureTD's `perspective196` carries the same information as tesauro and no
more. Its bars and borne-off counts are the same up to sign,
and fern's 5 cube inputs cover its 3 and its cube-action bit. The one
difference is each point's count: PureTD's is a thermometer, n >= 1, n >= 2,
n >= 3, (n - 3) / 2, so a stack of 4 or more shares the inputs of a
3-stack, while tesauro's is one-hot, with n - 3 alone above 3. Emitting
the 3-slot as well above 3, which gives tesauro PureTD's thermometer, made
no measurable difference: 128 relu dmp nets, two seeds, 150k to 200k games
each, scored -0.0003 against tesauro at 0-ply on `bench-dmp512` and
`bench-dmp256` (+/- 0.0004 or more), and no input is missing.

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
best play. Threads divide the states: a batch is cut into one part a thread,
and the threads claim the parts one at a time until none is left, so that a
ply waits for its parts and never for a thread. A thread the system is not
running takes no part, and the others do its work. Vector code handles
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

`threads` defaults to the physical cores on macOS and to every processor
elsewhere. On an idle c7i.4xlarge (8 cores, 16 hyperthreads, 2026-12-17,
medians of 5 `bench` runs) 16 threads were level with 8: 512,512,256 relu
by Bellman 1,352 plies/s against 1,313 and by sampled 4,551 against 4,644,
256,256 by sextet 17,427 against 16,979, and 32,16 by Bellman 28,953
against 29,601, by sampled 180,604 against 202,187. So the default is
sound on a machine fern has to itself. On one it shares, set `threads` to
no more than the cores that are free: beside 8 busy loops the same machine
made 21,890 plies/s on 32,16 at 8 threads and 19,084 at 16, and 804 and 676
on 512,512,256. Before 2026-12-17 each thread had a fixed share of the
batch, and those two were 453 and 353 at 12 and 16 threads, and 151 and
114: one thread waiting for a processor held up every ply.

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

A GPU arm (`tools/sky/arm-gpu.yaml`) runs on a g6.4xlarge or a
gr6.4xlarge in us-east-1 or us-east-2, and a spot recovery may move it
from one to the other. Both are an L4 with 16 vCPUs of AMD EPYC 7R13; gr6
has twice the memory and, on 2026-12-19, about half the spot price
($0.53 to $0.65 an hour against $0.99 to $1.05). Since a GPU run is
deterministic per device model and fern is built `-march=native`, a type
joins only once `tools/sky/gpu-same.yaml` trains to the same bits on it as
on g6.4xlarge: on 2026-12-19 100,000 games of 512,512,256,256 by
`gpu learn` gave the same checkpoints and states on both, twice each. No
other type has been checked. In us-east-1 the account's quota of G spot
vCPUs, which gr6 counts against too, stopped a fifth of these VMs on
2026-12-19 (`MaxSpotInstanceCountExceeded`), so gr6 helps only in
us-east-2, which ran short of capacity (`InsufficientInstanceCapacity`).

Measured on a g6.4xlarge (an NVIDIA L4 and 16 vCPUs), 512,512,256,256,
4096 slots, adam, batch 1024, in plies a second:

| backup  | CPU, 64 slots | `gpu on` | `gpu learn` |
| ------- | ------------: | -------: | ----------: |
| sampled | 2,600 to 9,300 | 6,200  | 215,000     |
| sextet  | 2,800 to 4,500 | 6,100  | —           |
| bellman | 1,300 to 1,600 | 5,200  | 23,300      |

Measured again on 2026-12-09 on an L4 (`tools/sky/gpu-learn-rate.yaml`,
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
worked best: sampled or sextet early, Bellman to finish. On the GPU at
batch 1024, late in a run, a Bellman finish gained nothing over sextet,
and sampled fell behind (`docs/experiments/backup1024.md`). A run changes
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
The next turn decides its cube by them and trains toward them, and
evaluates nothing for it. The cube update is toward `En`, the ply's
toward `Hn` of the position the cube left. At 2-ply each target is the
mean of the 2-ply backup and the 1-ply one the search made on its way
(`E1`, `H1`): `H2` alone cannot see an error common to every value,
which passes through its two negations unchanged, while `H1` takes it
away. And the play pushes that error down: the move is chosen by the
very backup the next turn trains toward, so the play kept is likeliest
to be one whose backup erred low for the side that then trains on it,
and on average its target sits below the net's value. Training toward
`H2` alone lets the push carry the error off until the net puts off
finishing its games and runs away; the mean, which pulls it back, is
left with a small one.
The decisions stay at 2-ply. `set train target h1` trains instead
toward `H1` and `E1` alone, which are 0-ply's Bellman backups, so that
only the play is 2-ply's, and `set train target h2` toward `H2` and `E2`
alone, the target that drifted; `mean` is the default
(`docs/train-ply.md`, "Which backup"). Nothing off the game's path is trained. The backup setting has nothing to
estimate, so it must be `bellman`.

Every slot's candidates are searched together, a tree level at a time
(`src/lookahead.*`), in batches of up to a few million positions for the
pool or the GPU; the values equal `src/search.*`'s to the bit, and a run
is the same at any thread count. `config.json` records the three
settings when the ply is above 0, and the target at 2, and the training
state carries the backups, so a resumed run goes on exactly; one resumed at another ply
searches what it was not carried. On this laptop (8 threads), 128,64
cubeless trains at about 12,800 plies/s at 0-ply, 1,200 at 1-ply and 97
at 2-ply, and cubeful at 2-ply at about 31, where each turn searches the
cube's turned half too: some 330,000 positions a ply.

On the GPU (a g6.4xlarge, an L4 and 16 vCPUs, `set gpu learn`, adam),
training on from each rules' best 512,512,256 net, in plies a second and
thousands of games an hour (`tools/sky/ply-rate.yaml`, 2026-12-11, one
run each, so to about 10%):

| rules    | 0-ply sextet, 4096 slots | 0-ply bellman, 4096 | 1-ply, 4096 | 2-ply, 256 | 2-ply, 1024 |
| -------- | -----------: | -----------: | ---------: | --------: | --------: |
| cubeful  | 66,600 (5,870) | 20,300 (1,790) | 3,040 (268) | 85 (7.5) | 62 (5.5) |
| jacoby   | 64,600 (6,110) | 20,100 (1,900) | 2,980 (282) | 87 (8.2) | 62 (5.9) |
| cubeless | 72,800 (4,570) | 21,900 (1,380) | 5,580 (350) | 293 (18.4) | 276 (17.3) |
| dmp      | 68,800 (4,100) | 20,800 (1,240) | 4,500 (268) | 238 (14.2) | 214 (12.8) |

So a 2-ply ply costs about 780 times a 0-ply sextet one with the cube,
and about 270 times without it. Fewer slots are faster at 2-ply: the
batches are large already, and more slots only make the targets older.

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
`cube0c/cube0-s1/run/9279906.net` (`docs/results.md`) valued 0.03% of the positions
it met past 3, all where the result was already certain, so for a net
like it the clamp changes little.

### Optimizers and the rest

The defaults are what fern has always done, so that each change from them
is an experiment to measure, with `match` or `tools/pbt.sh`, rather than a
guess. Every setting is in `config.json`, and `resume` reads it back; a run
from before a setting existed gets its default.

`show <setting>` reads back what `set` set, as `config.json` holds it:
`show alpha` prints `0.003`, `show optimizer` `"sgd"`. `show jacoby`,
`show seed` and `show threads` say it in gnubg's words, as in `This money
session is played without the Jacoby rule.` (the game in progress, else
the setting) and `New money sessions are played with the Jacoby rule.`
(the setting). `hidden`, `activation` and
`encoding` are the loaded net's when there is one, since a run from it
keeps its shape, and `load weights` sets the rules to its own. `show
settings` prints every setting as one JSON object: `config.json`'s keys
first, in its order and all of them, whether or not a run would write
them, then those it does not hold (`checkpoints`, `gnubg`, `match
reference` and the bearoff, sample, rollout and score settings). The
same code writes `config.json`, so the two cannot disagree.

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
  of the batch's start, are averaged into one step. A checkpoint does not
  step a partial batch: its net has learned from every full batch, and its
  `<games>.state` keeps the rest, so where a run checkpoints does not
  change how it trains. Updates are those of consecutive plies of the one
  game, so a batch is correlated, not a random sample.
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

A net is measured by `score` on a rollout benchmark (`docs/rollouts.md`):
a file of hard decisions, each with every candidate's equity rolled out.
The score is the loss: the equity the net gives up per decision against
the rollout's best choice, in points per unit of the cube, at `set score
ply 0` unless said otherwise, and averaged over the benchmark's decisions
weighted by how often sampling met them. 0 is perfect. It is a loss on
hard decisions only, the ones where the choices were close, so it is far
larger than a loss per move over whole games, and it is not gnubg's error
rate. A score belongs to its benchmark: compare nets on the same one.

A benchmark is of one rules, its header's `net.rules`, and `score`
refuses a net of any other. It is sampled and rolled out by one net, so
it grades other nets by that net's judgement and favours nets that play
like it. A net is best judged on a benchmark from another line of
training. When a net becomes the best of its rules, roll out a benchmark
from it; the older ones stay as independent judges and as a record.

**`docs/results.md` is the record of what has been made:** the best net
of each rules (dmp, cubeless, cubeful and money), every benchmark with
its net, settings and place in `s3://fern-runs/rollouts/`, which
benchmark judges which rules, and every net of note scored on them
beside gnubg and PureTD, in play as well. A new best net, a new
benchmark or a new score goes there, not here.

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
optimizer's moments, step count and partial batch, the GPU learner's
included. The partial batch is its updates' states and targets, which a
resume makes again on the checkpoint's weights, the ones they were made
on; they carry over between the CPU and the GPU learner, and a
`set batch` no larger than they are steps them at once. A new run
writes `0.state`; `resume` loads the state of latest.net's games, so a run
stopped and resumed trains exactly as one that was not, on the same build
and machine, to the bit. A state names its checkpoint by the hash of its
file, and one that is not of latest.net, or of another optimizer or number
of slots, is refused. A run from before states were kept resumes as every
run did then, its dice from the seed and the games and its moments from
zero, with a warning. A state from before the 1-ply backups were kept
(`fernlst1`) loads, searching again any slot that carried 2-ply ones.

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

`make test` runs `build/test`, the speedy goldens (`build/test-successors`)
and the scripts in `test/`: `smoke.sh`, `gnubg-ports.sh` (skipped, with a
line saying so, off Linux or without gnubg), `signals.sh`,
`pbt-signals.sh`, `fingerprint.sh`, `names.sh`, `launch.sh`,
`rollout-launch.sh`, `sky-api.sh`, `analysis.sh` and `agents-size.sh`
(`AGENTS.md` is at most 24 KiB: Codex reads no more than 32 KiB of it
and a global file together, and drops the rest silently). One after another
they take about two and a half minutes on an idle 8-core laptop
(i9-9880H), most of it in `build/test` and `smoke.sh`, and much longer
on a loaded machine. `make asan` takes about 15 minutes and `make tsan`
about 37.

`build/test` runs every test in one process, or only those named on its
command line (`build/test rollout_file lookahead`); `build/test --list`
names them all, from the table at the foot of `test/test.c`. `make
test`, `make asan` and `make tsan` run each test as a process of its own
(`test/unit.sh`, one line each), beside the scripts, each part a target
of its own, so that `make -j` runs them all at once; plain `make` runs
them one after another. Each script works in its own `mktemp`
directory, so they run side by side. The longest go first, since under
`-j` the last to start sets the end. `test-units` (and `asan-units`,
`tsan-units`) fails if `build/test --list` names a test the Makefile
would not run. A part runs alone as its target: `make test-smoke`,
`make test-unit-lookahead`. GNU make 4's `-O` keeps each part's output
together.

On the 16-core machine the agents share, at a load of 16 to 37 from
other work, `make -j8 test` took 157, 288 and 339 seconds where `make
test` from before the split took 342, 523 and 632, run in turn in one
sitting (December 2026): about half. `rollout_file` alone took 230
seconds there, before it was cut down (below).

On a machine shared with other work they still take several times as
long. `tools/sky/check.sh asan tsan gcc`, any of the three, runs them on
an on-demand 32-core VM of SkyPilot's (`tools/sky/check.yaml`), with
the tree as it stands, uncommitted changes and all, by `make -k -j32 -O`.
The log streams back as it is written, it exits with make's status, and
it takes the cluster `fern-check-<worktree>` down at the end, or when
stopped; `KEEP=1` leaves it up for a quick second check, and it goes
down after 10 idle minutes. It needs `sky` logged in to the server, not
S3. The VM builds with Ubuntu 22.04's gcc 11. On a c6i.8xlarge in
December 2026, `make asan` took 277 seconds there, and 459 from launch
to the end, provisioning included, for about $0.20; `make tsan` and
`make gcc` together took 1449 seconds, 1560 in all, for about $0.60.
On the 16-core machine the agents share, at a load of 30, `make -j16
asan` took 1848 seconds, nearly all of it `rollout_file`'s, which rolled
out a sample of 112 records about three times over. It now rolls out 9:
at a load of 35 there, it took 111 seconds under ASan (the median of
three) in place of 1876 (one run), and 11.6 in a release build in place
of 260 (medians of three), in December 2026.

`make asan` needs gcc or clang 18 or newer. Under the sanitizers, clang 14
and 15 leave some of the net's multiply-adds unfused, in some kernels and
not others, so `net_values` and `net_value` round differently. 60 of the
exact float equalities between batched and one-at-a-time values then fail,
with no sanitizer report (Ubuntu's clang 14 and 15 on a Xeon 8488C, at
`-march=native` and at `x86-64-v3` alike, December 2026). The same clang
passes without the sanitizers, or with `-ffp-contract=off`, and clang 18
and gcc 12 pass with them. Release builds are not affected. Clang 16 and 17
are untested.

The Mac builds with clang, and some faults and warnings show only under
gcc on Linux. gcc 13 warns of a `snprintf` that may truncate where clang
does not. And macOS's allocator hands out better-aligned blocks than
glibc's, so an under-aligned heap `GameState` (malloc promises 16 bytes,
it needs 32) passes on the Mac and faults on Linux under gcc 13, which
uses aligned stores. `make gcc` (`tools/gcc.sh`) copies the tree as it
stands into docker's `gcc:13`, builds `fern` and the tests from clean
with warnings as errors, and runs `build/test` and the successor goldens.
It takes about five minutes, most of it `build/test`, which runs slower
in docker than on the Mac. Where there is no docker, as in the agents'
sandboxes, it builds a copy of the tree in a temporary directory with
the machine's own gcc instead, if that is GNU gcc on Linux, and says
so: a newer gcc than 13, but glibc's allocator and the same flags. After changing an allocation, add the
alignment sanitizer, which stops at the first misaligned access whether
or not it faults; it takes about 20 minutes:

    GCC_ALIGN=1 make gcc
