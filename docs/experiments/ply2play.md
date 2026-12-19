# ply2play: what 2-ply play would change in fern's self-play

## Question and design — 2026-12-19

How much would playing at 2-ply in self-play change what fern trains on,
on which turns, and at what cost? 2-ply play is much stronger than 0-ply,
and a play the net undervalues is never made in 0-ply self-play, so the
positions after it are never trained. A 2-ply search that sees past such
errors makes the play, and the net then trains on what follows. Full
2-ply training costs 250 to 800 times the games of 0-ply (README,
"Training at n-ply"), so the useful form is probably 2-ply play on only
the turns where it changes the move. This measures where those are. It
is local only: no training, no cloud.

`ply-agree` (`test/ply_agree.c`, `make build/ply-agree`) measures it in
two ways:

- **self**: games of 0-ply self-play, played exactly as training and
  `sample` at ply 0 play them, with each examined turn decided again at
  2-ply as `train ply 2` would decide it, without changing the game. The
  play is the best by `-E2` among the candidates 0-ply's filter keeps
  (8 within 0.16, `train play-candidates` and `play-delta`), the cube by
  `H2` and `H2(^)`. Its gain is the 2-ply equity 0-ply's choice gives up,
  by the search's own values. One turn in k is examined, from an offset
  that varies by game, to buy more games for the time.
- **bench**: `score`'s details at ply 0 and ply 2 on a rollout benchmark,
  joined record by record, so the gain of each changed decision is the
  rollout's.

Turns are split by the 0-ply gap between the two best plays, by how many
candidates the filter keeps, by the board (`score`'s classes) and by the
0-ply deficit of 2-ply's pick. Standard errors resample whole games.

Nets: fern's money best, `deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net`
(jacoby, 512,512,256,256), and its cubeless best,
`deep4/cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net` (512,512,256).
Benchmarks: `bench-mgadam` and `puretd-jacoby` for the first,
`bench-cl512` and `puretd-cubeless` for the second.

Everything is in `../runs/ply2play/`: the binaries used (`ply-agree`,
the seed 1 runs, `ply-agree2` with the deficit split, `ply-agree3` for the
bench tables), `score.sh` and its details and logs, `self-*.txt` and
`bench-*.txt`. The self runs:

    ply-agree  self <jacoby net>   400 1 6 3    # self-jacoby.txt
    ply-agree2 self <jacoby net>   400 2 6 3    # self-jacoby-s2.txt
    ply-agree  self <cubeless net> 400 1 6 4    # self-cubeless.txt
    ply-agree2 self <cubeless net> 400 2 6 4    # self-cubeless-s2.txt

## Results — 2026-12-19

### How often 2-ply plays differently in self-play

400 games for each net and seed, one turn in 3 (jacoby) or 4 (cubeless)
examined: 4,942 and 5,045 turns jacoby, 5,551 and 5,616 cubeless. Seeds 1
and 2 agree within their errors throughout; seed 2 is shown, seed 1 in
brackets where it matters.

A turn can change only where the filter keeps two or more candidates:
68% of turns under both rules. The rest have one legal play (16%
jacoby, 22% cubeless) or a gap past 0.16 (14%, 11%).

| | jacoby | cubeless |
| --- | ---: | ---: |
| turns the filter keeps 2+ | 0.684 ± 0.008 | 0.671 ± 0.008 |
| of those, 2-ply plays differently | 0.179 ± 0.007 (0.198) | 0.183 ± 0.007 (0.185) |
| so, of all turns | 0.12 (0.14) | 0.12 (0.13) |
| 2-ply gain a change, by its own values | 0.0103 ± 0.0007 | 0.0080 ± 0.0005 |
| 2-ply gain a turn, of all turns | 0.00127 ± 0.00010 (0.00133) | 0.00098 ± 0.00007 (0.00099) |
| positions a searched turn | 131,000 | 37,600 |
| positions a candidate | 25,700 | 7,100 |

By the 0-ply gap between the two best plays (seed 2, jacoby | cubeless):

| gap | share of turns | changed | gain a change |
| --- | ---: | ---: | ---: |
| 0-0.005 | 0.140 \| 0.155 | 0.48 \| 0.47 | 0.0073 \| 0.0054 |
| 0.005-0.01 | 0.074 \| 0.081 | 0.31 \| 0.29 | 0.0105 \| 0.0093 |
| 0.01-0.02 | 0.092 \| 0.100 | 0.18 \| 0.18 | 0.0136 \| 0.0115 |
| 0.02-0.04 | 0.132 \| 0.120 | 0.09 \| 0.05 | 0.017 \| 0.018 |
| 0.04-0.08 | 0.135 \| 0.118 | 0.02 \| 0.01 | 0.021 \| 0.028 |
| 0.08-0.16 | 0.112 \| 0.097 | 0.007 \| 0.004 | 0.04 \| 0.01 |

The gap sorts the turns: half of the turns within 0.005 change, and
almost none past 0.04, though a change there is worth more.

What searching only the turns below a gap would catch (seed 2, jacoby |
cubeless):

| gap below | share of turns | share of changes | share of 2-ply gain | share of positions |
| --- | ---: | ---: | ---: | ---: |
| 0.005 | 0.14 \| 0.16 | 0.55 \| 0.60 | 0.39 \| 0.41 | 0.22 \| 0.26 |
| 0.01 | 0.21 \| 0.24 | 0.73 \| 0.79 | 0.58 \| 0.63 | 0.36 \| 0.41 |
| 0.02 | 0.31 \| 0.34 | 0.87 \| 0.94 | 0.76 \| 0.84 | 0.52 \| 0.59 |
| 0.04 | 0.44 \| 0.46 | 0.97 \| 0.98 | 0.93 \| 0.95 | 0.74 \| 0.77 |
| 0.08 | 0.57 \| 0.57 | 0.99 \| 1.00 | 0.97 \| 1.00 | 0.91 \| 0.91 |

Errors on the shares are 0.01 to 0.02 for changes and 0.02 to 0.05 for
gain. Close turns are also the expensive ones: they keep the most
candidates (6.3 a turn below 0.01, 3 past 0.08), so the share of
positions falls much more slowly than the share of turns.

How far down 0-ply's ranking 2-ply's pick lies, which is what a narrower
filter would cut (seed 2, jacoby | cubeless):

| pick within this of 0-ply's best | share of changes | share of 2-ply gain | candidates a searched turn at this delta |
| --- | ---: | ---: | ---: |
| 0.01 | 0.65 \| 0.71 | 0.47 \| 0.50 | 1.73 \| 1.81 |
| 0.02 | 0.81 \| 0.89 | 0.68 \| 0.74 | 2.14 \| 2.27 |
| 0.04 | 0.95 \| 0.97 | 0.90 \| 0.92 | 2.83 \| 3.01 |
| 0.08 | 0.99 \| 1.00 | 0.97 \| 1.00 | 3.79 \| 4.05 |
| 0.16 | 1 \| 1 | 1 \| 1 | 5.10 \| 5.33 |

A filter of delta d both picks the turns (gap below d) and narrows the
search on them, and still catches every change whose pick is within d,
so these shares are a lower bound for it.

By candidates kept, the change rate climbs from 9% at two to 28-31% at
eight, the filter's cap, which is 22-24% of turns and about two fifths
of the gain. By board, races change often (18-22% of turns) but
for little (0.002-0.003 a change); the contact classes change on 10-18%
of turns for about 0.01 each, with no class standing out.

**The cube (jacoby).** A cube decision was met on about 69% of examined
turns. Of those not close at 0-ply (`sample`'s rule: within 0.16 of
another action), 2-ply changed none, 0 of about 6,080 over both seeds.
Of the close ones (1.1 a game examined, 12-14% of cube decisions) the
doubler changed on 4.5-5.9% for 0.010-0.011 a change, and the taker on
5.7-6.2% of close takes for 0.04-0.05.

### Checked by rollouts on the benchmarks

The self-play gains above are 2-ply's own values, which are biased up
where the search picks the play it overrates. The benchmarks' rollouts
check them. `score` at ply 0 and ply 2, all of each benchmark (moves
alone in brackets), and the move decisions joined by `ply-agree bench`:

| benchmark | ply 0 | ply 2 | moves 2-ply changes | rollout gain a move | a change |
| --- | ---: | ---: | ---: | ---: | ---: |
| `bench-mgadam` | 0.0030 (0.0031) | 0.0012 (0.0013) | 0.162 ± 0.010 | 0.0019 ± 0.0003 | 0.012 ± 0.002 |
| `puretd-jacoby` | 0.0025 (0.0026) | 0.0006 (0.0007) | 0.175 ± 0.012 | 0.0019 ± 0.0002 | 0.012 ± 0.001 |
| `bench-cl512` | 0.0019 | 0.0007 | 0.185 ± 0.010 | 0.0013 ± 0.0002 | 0.008 ± 0.001 |
| `puretd-cubeless` | 0.0020 | 0.0004 | 0.193 ± 0.010 | 0.0017 ± 0.0002 | 0.009 ± 0.001 |

The gain a change is on the decisions where neither ply picked a play
outside the record's candidates (17 to 36 of each benchmark's ~2,000 at
either ply). 2-ply takes 58-80% off the move loss, and a change gains
about what 2-ply's own values said in self-play (0.008-0.012 a change by
rollouts, 0.008-0.010 by the search), so the changes are real
improvements, not the search fooling itself. The cube agrees: on
`bench-mgadam` 2-ply changed 7.5% of doubles for 0.0010 a double and 8%
of takes; on `puretd-jacoby` 7% of doubles for 0.0022 a double.

Where the rollout gain lies, by the 0-ply gap of each benchmark move
(mgadam | puretd-jacoby | cl512 | puretd-cubeless):

| gap below | share of moves | share of changes | share of rollout gain |
| --- | ---: | ---: | ---: |
| 0.005 | 0.21 \| 0.22 \| 0.27 \| 0.24 | 0.52 \| 0.51 \| 0.66 \| 0.59 | 0.35 \| 0.24 \| 0.47 \| 0.26 |
| 0.01 | 0.30 \| 0.33 \| 0.38 \| 0.36 | 0.68 \| 0.70 \| 0.81 \| 0.76 | 0.50 \| 0.47 \| 0.66 \| 0.52 |
| 0.02 | 0.44 \| 0.49 \| 0.53 \| 0.52 | 0.84 \| 0.87 \| 0.94 \| 0.92 | 0.74 \| 0.68 \| 0.90 \| 0.80 |
| 0.04 | 0.65 \| 0.67 \| 0.70 \| 0.68 | 0.97 \| 0.96 \| 0.98 \| 0.99 | 0.93 \| 0.88 \| 1.00 \| 0.92 |

with errors of 0.03-0.07 on the gain shares. A benchmark holds only hard
decisions, so its shares of moves are larger than self-play's shares of
turns, but the shares of change and gain below each gap match
self-play's to within their errors.

### What it would cost on an L4

From README's ply-rate table (L4, 256 slots at 2-ply): a full 2-ply ply
searches, on average, 0.68 of turns at 131,000 and 37,600 positions and
the rest at one candidate, about 98,000 positions a ply jacoby and 27,800
cubeless; at 87 and 293 plies a second that is 1.2e-7 s a position for
both rules. A rule that searches only the turns where the filter at
delta d keeps two or more, and only those candidates, costs that a
position for its share of positions, on top of the 0-ply ply (64,600 and
72,800 plies/s, 38 and 57 plies a game). On a jacoby 2-ply turn the cube
must be searched too, unless the turn before carried it: 28,000
positions on the 69% of turns with a cube decision, included below.
Positions are taken to scale with the candidates searched; the rates are
good to about 10% and these estimates to about 20%.

| rule | jacoby positions a ply | plies/s | games/h | cubeless positions a ply | plies/s | games/h | share of 2-ply gain |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 0-ply sextet | 0 | 64,600 | 6,110k | 0 | 72,800 | 4,570k | 0 |
| close turns, d = 0.01 | 22,400 | 380 | 36k | 5,500 | 1,440 | 90k | ≥ 0.47 \| 0.50 |
| close turns, d = 0.02 | 33,800 | 250 | 24k | 8,400 | 950 | 60k | ≥ 0.68 \| 0.74 |
| close turns, d = 0.04 | 51,800 | 160 | 16k | 12,800 | 630 | 40k | ≥ 0.90 \| 0.92 |
| full 2-ply (train ply 2) | 98,000 | 87 | 8.2k | 27,800 | 293 | 18.4k | 1 |

So searching only close turns does not make 2-ply play cheap. The close
turns are where the candidates are, so even the cheapest rule worth
having costs about 50 (cubeless) to 170 (jacoby) times a 0-ply sextet
ply, and is only 2 to 5 times cheaper than full 2-ply training. One
searched close turn at d = 0.02 costs about 225 (cubeless) to 840
(jacoby, with its cube) times a 0-ply ply, so to spend half the time on
them, a close turn would be searched with probability of about 1.3%
(cubeless) or 0.4% (jacoby).

## Conclusions

- 2-ply play would change about one turn in eight of fern's self-play
  under both rules (12-14% of all turns, 18-20% of those with two or more
  candidates), gaining about 0.001 a turn by 2-ply's values; by the
  rollouts, it takes 58-80% off fern's move loss on all four benchmarks.
  That is a real change in what fern would train on.
- Which turns: the 0-ply gap between the two best plays sorts them.
  Turns below 0.02 are a third of all turns and hold 87-94% of the
  changes and 76-84% of the gain; below 0.04, 44-46% of turns and over
  90% of both. Past 0.08 nothing changes. A filter of delta 0.02-0.04,
  in place of 0.16, keeps 70-90% of the gain while searching 40-55% of
  the candidates.
- The cube: no cube decision that is not close at 0-ply changed at 2-ply
  (0 of about 6,080), so only close cube decisions need searching.
- The cost: close turns are the expensive turns, so 2-ply play on them
  costs 2-5 times less than full 2-ply training, not a hundred times
  less: 24k to 60k games an hour on an L4 at d = 0.02, against 4.6-6.1M
  at 0-ply.

The obvious proposal, close-turn 2-ply play (search at 2-ply only the
turns 0-ply's filter at a delta of 0.02 to 0.04 finds close), was
rejected on 2026-12-19, and is not to be built. Training at 2-ply may
let the net's 0-ply values diverge, because it learns that only the
2-ply measure needs to be right. Picking the searched turns by 0-ply's
closeness makes that worse: they are where 0-ply's own choice is wrong
(87-94% of the changes), so search would replace exactly the plays
whose consequences would otherwise correct the 0-ply values they came
from. The afterstates 0-ply overrates there would never be played, and
nothing would pull their values down. A mix of 2-ply turns into 0-ply
self-play, if any, picks its turns without regard to 0-ply's ranking.
