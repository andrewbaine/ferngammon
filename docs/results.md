# Nets and benchmarks

What fern's training has produced: the best net of each rules, the
rollout benchmarks those nets made and are judged by, and how every net
of note scores on them, beside gnubg and PureTD. `README.md` documents
the code that makes and measures them: `train`, `sample`, `rollout`,
`score` and `match`, and "Measuring" for when a difference is real.
`docs/rollouts.md` defines the benchmark format.

Every loss here is at 0-ply (`set score ply 0`) unless it says
otherwise: the equity a net gives up per decision against the rollout's
best choice, on hard decisions only, so far larger than a loss per move
over whole games, and not gnubg's error rate. A loss belongs to its
benchmark: compare nets on the same one.

## Names

Net names in this file are keys in `s3://fern-runs/`,
or runs there: `money0/mold-s2` is the run in `s3://fern-runs/money0/
mold-s2/`, and its checkpoint at 14,057,347 games is `money0/mold-s2/run/
14057347.net`. money256's stages keep their checkpoints without `run/`,
as `money256/c2/money/5500000.net`. `reference/cubeful256-5500000.net` is
a copy of `money256/c2/cubeful/5500000.net`, byte for byte. A net's
written time is when training saved it, from the timestamped line its
run's `train.log` has for that checkpoint; a copy has its source's time,
since copying resets the date S3 shows.

Cloud runs are named as `README.md`'s "Run names" says, and
`jobs/runs.tsv` says what each arm is.

## The best nets

**The best net of each rules on 2026-12-18**, each judged first on the
best benchmark of its rules ("Benchmarks"):

| rules | best net | hidden | its loss at 0-ply on its own benchmark | previous best on it |
| ----- | -------- | ------ | -------------------------------------- | ------------------- |
| cubeful | `deep4/cbf-wceuoo-lzxbaus1-c9988-x-s2/run/130839906.net` | 512,512,256,256 | 0.0029 on `bench-gadam` | 0.0030, `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net` |
| money | `deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net` | 512,512,256,256 | 0.0030 on `bench-mgadam` | 0.0032, `deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/68400000.net` |
| cubeless | `deep4/cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net` | 512,512,256 | 0.0019 on `bench-cl512` | 0.0021, `deep256/cbl-rqqydw-afulmis1-d998-x-s1/run/63190937.net` |
| dmp | `deep4/dmp-pzppko-wgrofls2-d9988-x-s1/run/84310609.net` | 512,512,256,256 | 0.0015 on `bench-dmp512` | 0.0016, `deep256/dmp-wgrofl-velcfxs1-d998-x-s2/run/58030609.net` |

All four are relu tesauro nets trained by one recipe on one NVIDIA L4:
adam at batch 1024 with 4096 slots (`set gpu learn`), sextet, a cosine
schedule to a tenth of alpha (`jobs/sky/optsplit2.sh`,
`jobs/sky/gpurules.sh`). Each rules' 512,512 net, trained so for about
4 hours from alpha 1e-4, lost about half what the best before it lost.
Then each had a third hidden layer added (`deepen`, which leaves its
values as they were) and was trained on by the same recipe from alpha
5e-5 for about 7 hours: a layer of 512 for cubeful
(`jobs/sky/deep3.sh`), of 256, PureTD's 3-layer shape, for the other
three (`jobs/sky/deep256.sh`). Last, `jobs/sky/deep4.sh` trained the
512,512,256 nets on by the same recipe for about 7 hours more, deepened to
512,512,256,256 and, for money and cubeless, also as they were. There both
gained about alike, so it was the training and not the fourth layer
([deep4](experiments/deep4.md)). The cubeful net was then finished for 4
hours more from alpha 1e-5 (`jobs/sky/deep4f.sh`), sextet or Bellman
alike. Each is judged first by a benchmark a
512,512 ancestor rolled out, which favours that ancestor if anything.

## Benchmarks

**The best benchmark of each rules is rolled out by the best net of its
rules when it was made** (see "The best nets"; every rules' best has since
moved on, by a third hidden layer and more training). It is the one to judge
that rules by:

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

### Which judge

Each best benchmark grades its own net a little high:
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

### PureTD's benchmarks

PureTD's benchmarks (`jobs/sky/puretd-bench.sh`) are the
first not of fern's making: for each rules, 2,000 hard decisions from
the self-play of PureTD's main net of each rules, its 512,512,256,256
(`cubeful-4l` for jacoby and cubeful, `prob5-4l` for cubeless,
`dmp-4l`; PureTD's wide 768,768,256,256,256 nets for money and
cubeless, in its `best_models/experimental/`, are stronger, and are
scored here beside it), sampled at 2-ply and rolled out by the same net under the
settings below, loaded as `puretd:<export>`. They go to
`s3://fern-runs/rollouts/puretd-<rules>/`. fern's nets, PureTD's and
gnubg at 0, 1 and 2-ply are scored on them, and a fern net is judged
ahead of PureTD only if it is ahead there too.

Shards took about 21 minutes each on a c7i.48xlarge spot machine. They
are in `../runs/puretd-bench/<rules>/`, made and scored by
`../runs/puretd-bench/go.sh`.

`puretd-jacoby` (70 games, 2,158 decisions: 1,841 moves, 227 doubles,
90 takes). Loss at 0-ply unless named, paired errors about 0.0002-0.0004:

| player | all | move | double | take |
| ------ | --- | ---- | ------ | ---- |
| fern `deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net` at 2-ply | 0.0006 | 0.0007 | 0.0005 | 0.0000 |
| PureTD `cubeful-5lw` (768,768,256,256,256) | 0.0013 | 0.0013 | 0.0014 | 0.0014 |
| PureTD `cubeful-4l`, the sampler | 0.0016 | 0.0017 | 0.0015 | 0.0001 |
| gnubg 2-ply | 0.0016 | 0.0017 | 0.0007 | 0.0001 |
| PureTD `cubeful-3l-27a728cf` | 0.0027 | 0.0028 | 0.0022 | 0.0012 |
| fern `deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net` (512,512,256,256) | 0.0025 | 0.0026 | 0.0027 | 0.0001 |
| fern its twin, s2 | 0.0026 | 0.0028 | 0.0024 | 0.0001 |
| fern `deep4/jac-yfumjc-zijkois2-c998-x-s2/run/112390000.net` (512,512,256, trained as long) | 0.0027 | 0.0028 | 0.0027 | 0.0001 |
| fern its twin, s1 | 0.0029 | 0.0030 | 0.0028 | 0.0010 |
| fern `deep256/jac-zijkoi-tgxspds2-d998-x-s1/run/68400000.net` (512,512,256) | 0.0028 | | | |
| fern its twin, s2 | 0.0029 | | | |
| PureTD `cubeful-3l` (799f8c75), TD alone | 0.0030 | 0.0033 | 0.0015 | 0.0005 |
| fern `gpurules/mgadam-s2/run/26640000.net` (512,512), their parent | 0.0035 | 0.0037 | 0.0031 | 0.0001 |
| gnubg 1-ply | 0.0035 | 0.0034 | 0.0049 | 0.0005 |
| gnubg 0-ply | 0.0053 | 0.0054 | 0.0057 | 0.0021 |

The sampler scores best on its own benchmark: the rollouts are its play,
so the benchmark favours it, as fern's favour fern. On PureTD's own
ground, fern's 512,512,256 is level with PureTD's net of that shape
(paired, PureTD 3L less fern -0.0001 ± 0.0003) and ahead of gnubg 0 and
1-ply. On fern's benchmarks
the same deep256 net trails PureTD 3L by 0.0004-0.0009, so
neither benchmark makes the comparison come out differently.

`puretd-cubeful` (cubeful-4l with jacoby off, fern's training rules; 73
games, 2,179 decisions: 1,806 moves, 273 doubles, 100 takes):

| player | all | move | double | take |
| ------ | --- | ---- | ------ | ---- |
| PureTD `cubeful-5lw` (768,768,256,256,256) | 0.0016 | 0.0017 | 0.0014 | 0.0014 |
| PureTD `cubeful-4l`, the sampler | 0.0019 | 0.0021 | 0.0010 | 0.0013 |
| gnubg 2-ply | 0.0022 | 0.0020 | 0.0030 | 0.0029 |
| PureTD `cubeful-3l-27a728cf` | 0.0027 | 0.0027 | 0.0026 | 0.0022 |
| fern `deep4/cbf-wceuoo-lzxbaus1-c9988-x-s2/run/130839906.net` (512,512,256,256 finished), the best on fern's | 0.0028 | 0.0028 | 0.0027 | 0.0040 |
| fern its twin, s1 | 0.0029 | 0.0028 | 0.0028 | 0.0048 |
| fern `deep4/cbf-lzxbau-oscnlrs1-d9988-x-s1/run/113139906.net` (512,512,256,256) | 0.0029 | 0.0028 | 0.0030 | 0.0039 |
| fern its twin, s2 | 0.0030 | 0.0029 | 0.0031 | 0.0047 |
| fern `deep256/cbf-oscnlr-qocrihs1-d998-x-s1/run/77639906.net` (512,512,256) | 0.0031 | 0.0031 | 0.0030 | 0.0040 |
| fern its twin, s2 | 0.0031 | 0.0030 | 0.0031 | 0.0042 |
| fern `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net` (512,512,512), the best on fern's before | 0.0032 | 0.0030 | 0.0036 | 0.0047 |
| gnubg 1-ply | 0.0035 | 0.0033 | 0.0048 | 0.0024 |
| fern `optsplit2/gadam-s1/run/35879906.net` (512,512), their start | 0.0038 | 0.0037 | 0.0037 | 0.0061 |
| gnubg 0-ply | 0.0059 | 0.0058 | 0.0070 | 0.0048 |

Here PureTD 3L is ahead of fern's 512,512,256 by 0.0005 ± 0.0002
(paired; moves 0.0004 ± 0.0002, takes 0.0018 ± 0.0011). On fern's four
cubeful benchmarks the same net is level with it or ahead by up to
0.0015 (the deep256 table below). Each benchmark favours its maker by
roughly that much, so the two are level within about 0.001 either way. deep256 and deep3 are level here (+0.0001
± 0.0002), and the third layer is worth 0.0006-0.0007 over the 512,512
start, as on fern's benchmarks.

fern's takes (2026-12-10). On every take record of
`puretd-cubeful`, `bench-money` and `bench-mc0`, each net's 0-ply
double-take equity was put beside the rollout's (fern's deep256 512,512,256
of the rules, both seeds; PureTD `cubeful-3l-27a728cf` and `cubeful-4l`;
`../runs/takes-fg-1p1.8/`). fern's dt is not biased: every net's mean
signed error is about 0, and fern's mean absolute error is level with
PureTD 3L's on the money benchmarks (+0.0017 and +0.0040 ± 0.0046) and a
little worse on `puretd-cubeful` (+0.0090 ± 0.0044). Its extra loss comes
from a few large misses, wrong takes and wrong drops alike, and the two
worst make up 50 to 78% of it. Those misses come when the taker has a
checker on the bar: blitzes, closed boards and ace-point games. Over the
253 takes, fern less PureTD 3L is +0.0083 ± 0.0041 and +0.0099 ± 0.0044
(s1, s2; errors per record) a take on the 107 with the taker on the bar, and +0.0003 ± 0.0004
and +0.0015 ± 0.0009 on the other 146. The cube logic is not at fault. The
net values these positions badly, so better checker values, not a cube
change, will close the gap.

`puretd-cubeless` (`prob5-4l` with gammons, no cube; 57 games, 2,071
moves). Loss at 0-ply unless named:

| player | all |
| ------ | --- |
| fern `deep4/cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net` at 2-ply | 0.0004 |
| gnubg 2-ply | 0.0008 |
| PureTD `prob5-5lw` (768,768,256,256,256) | 0.0010 |
| PureTD `prob5-4l`, the sampler | 0.0013 |
| PureTD `prob5-3l` | 0.0018 |
| PureTD `cubeless-4l` | 0.0018 |
| fern `deep4/cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net` (512,512,256, trained on) | 0.0020 |
| fern its twin, s2 | 0.0022 |
| fern `deep4/cbl-whmppi-rqqydws1-d9988-x-s2/run/92490937.net` (512,512,256,256) | 0.0021 |
| fern its twin, s1 | 0.0023 |
| fern `deep256/cbl-rqqydw-afulmis1-d998-x-s1/run/63190937.net` (512,512,256) | 0.0022 |
| fern its twin, s2 | 0.0022 |
| gnubg 1-ply | 0.0023 |
| fern `gpurules/cl-s1/run/29350937.net` (512,512), their start | 0.0028 |
| gnubg 0-ply | 0.0041 |

PureTD 3L is ahead of fern's 512,512,256 by 0.0004 ± 0.0002 (paired,
both seeds), where on `bench-cl512` and `bench-cl256` the two are level.
The third layer is worth 0.0006 over the 512,512 start (PureTD 3L less
`cl-s1` -0.0010 ± 0.0002), as on fern's. PureTD's other 4L,
`cubeless-4l`, is level with its 3L here (+0.0000 ± 0.0001).
Unlike cubeful, gnubg 2-ply beats the sampler on its own ground, and
gnubg 1-ply is about level with fern's best.

`puretd-dmp` (`dmp-4l`, no gammons, no cube; 47 games, 2,077 moves):

| player | all |
| ------ | --- |
| gnubg 2-ply | 0.0011 |
| fern `deep4/dmp-pzppko-wgrofls2-d9988-x-s1/run/84310609.net` (512,512,256,256) | 0.0019 |
| fern its twin, s2 | 0.0019 |
| PureTD `dmp-4l`, the sampler | 0.0021 |
| fern `deep256/dmp-wgrofl-velcfxs1-d998-x-s2/run/58030609.net` (512,512,256) | 0.0022 |
| fern its twin, s1 | 0.0022 |
| fern `gpurules/dmp-s1/run/27070609.net` (512,512), their start | 0.0026 |
| gnubg 1-ply | 0.0026 |
| PureTD `dmp-3l` | 0.0032 |
| gnubg 0-ply | 0.0039 |

fern's 512,512,256 is ahead of PureTD 3L by 0.0011 ± 0.0002 and level
with the sampler, its 4L (4L less fern -0.0001 ± 0.0002, both seeds),
on the 4L's own ground. On `bench-dmp512` the figures were +0.0011 to
+0.0012 and +0.0002 to +0.0003: fern's lead at dmp is not the bias of
its own benchmarks. The 512,512 start is ahead of PureTD 3L too, by
0.0007 ± 0.0002.

On PureTD's benchmarks, then, fern's 512,512,256 is level with PureTD
3L under jacoby, 0.0004 to 0.0005 behind it cubeful and cubeless, and
0.0011 ahead of it at dmp, where it is level with PureTD's 4L. Under
every rules but dmp the sampler, PureTD's 4L, leads fern by about
0.001, part of it the benchmark's bias to its maker.

PureTD's wide 5-layer nets (2026-12-12, `../runs/puretd-5lw/score.sh`)
beat the sampler on its own ground: 5L less 4L is -0.0003 ± 0.0002
jacoby, -0.0003 ± 0.0002 cubeful and -0.0003 ± 0.0001 cubeless, all of
it in checker play (moves where neither missed -0.0005, -0.0004 and
-0.0003); their doubles and takes are level with the 4L's within two
errors. Against fern's best of the rules the 5L is ahead by 0.0016 ±
0.0002 jacoby (`deep256/jac-...-s2`), 0.0016 ± 0.0003 cubeful
(`deep3/cbf-...-s1`) and 0.0012 ± 0.0002 cubeless (`deep256/cbl-...-s1`).

`puretd-5lw-jacoby` (`jobs/sky/puretd-5lw-bench.sh`, 2026-12-17) is the
same for PureTD's strongest money net, the wide 5-layer `cubeful-5lw`,
which is stronger than any net behind the benchmarks above: its 2-ply
self-play, sample seed 3810, rolled out by itself at 1296 games a
candidate, seed 3811. 70 games, 2,717 plies, 2,004 records, 2,146
decisions: 1,855 moves, 207 doubles, 84 takes. The sample, the net and the
eight shards are in `s3://fern-runs/rollouts/puretd-5lw-jacoby/`; the
merged `bench.bm`, gnubg's choices and the logs are in
`../runs/puretd-5lw-bench/jacoby/`, made by `score.sh jacoby` and
`fern-nets.sh` in the directory above it. Seven of its shards took 40 to 46
minutes each on a c7i.48xlarge. Loss at 0-ply unless named (fern 1a1d83a's
sources), and paired with fern's best, the player less fern, all decisions:

| player | all | move | double | take | less fern's best |
| ------ | --- | ---- | ------ | ---- | ---------------- |
| PureTD `cubeful-5lw` (768,768,256,256,256), the sampler | 0.0017 | 0.0018 | 0.0005 | 0.0034 | -0.0014 +/- 0.0003 |
| gnubg 2-ply | 0.0021 | 0.0021 | 0.0021 | 0.0015 | -0.0011 +/- 0.0002 |
| PureTD `cubeful-4l` (512,512,256,256) | 0.0025 | 0.0026 | 0.0008 | 0.0046 | -0.0006 +/- 0.0002 |
| fern `deep4/jac-yfumjc-zijkois2-c998-x-s2/run/112390000.net` (512,512,256, trained as long) | 0.0030 | 0.0030 | 0.0020 | 0.0045 | -0.0002 +/- 0.0002 |
| fern its twin, s1 | 0.0032 | 0.0032 | 0.0019 | 0.0062 | +0.0001 +/- 0.0001 |
| fern `deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net` (512,512,256,256), fern's best | 0.0031 | 0.0032 | 0.0020 | 0.0044 | |
| fern its twin, s2 | 0.0031 | 0.0031 | 0.0024 | 0.0047 | -0.0000 +/- 0.0001 |
| PureTD `cubeful-3l-27a728cf` (512,512,256) | 0.0032 | 0.0033 | 0.0019 | 0.0044 | +0.0001 +/- 0.0002 |
| fern `deep256/jac-zijkoi-tgxspds2-d998-x-s1/run/68400000.net` (512,512,256) | 0.0033 | 0.0034 | 0.0021 | 0.0047 | +0.0001 +/- 0.0002 |
| fern its twin, s2 | 0.0034 | 0.0034 | 0.0026 | 0.0047 | +0.0003 +/- 0.0001 |
| gnubg 1-ply | 0.0038 | 0.0039 | 0.0035 | 0.0019 | +0.0007 +/- 0.0003 |
| PureTD `cubeful-3l` (799f8c75), TD alone | 0.0040 | 0.0043 | 0.0020 | 0.0022 | +0.0008 +/- 0.0002 |
| fern `gpurules/mgadam-s2/run/26640000.net` (512,512) | 0.0042 | 0.0042 | 0.0037 | 0.0048 | +0.0010 +/- 0.0003 |
| gnubg 0-ply | 0.0059 | 0.0061 | 0.0049 | 0.0031 | +0.0027 +/- 0.0004 |

The 5L judges as the 4L did. fern's best is behind the 5L by 0.0014 and
the 4L by 0.0006, level with PureTD's distilled 3-layer net, and ahead
of its TD-only one and of gnubg at 0 and 1-ply. The gap to the 4L is
0.0009 on `puretd-jacoby`, the 4L's own ground, and 0.0006 here, where
the 4L is not the judge, though its own engine's net still is. The 5L's lead over the 4L is
0.0008 +/- 0.0002 here, on its own ground, against 0.0003 on the 4L's.
fern's gaps to both are the same where neither side missed, -0.0013 and
-0.0006 (+/- 0.0002) a move, so the charge for misses does not make them.

## Every net on every benchmark

Each net's loss at 0-ply on every benchmark of its rules, all decisions
(the doubles alone in brackets), the best benchmark first. Each is named
by its key ("Names"):

| cubeful | written (UTC) | bench-gadam | bench-ref | bench-cube0 | bench-c3m |
| ------- | ------------- | ----------- | --------- | ----------- | --------- |
| `deep4/cbf-wceuoo-lzxbaus1-c9988-x-s2/run/130839906.net`, the best, 512,512,256,256 finished by sextet | 2026-12-17 14:14 | 0.0029 (0.0023) | 0.0060 (0.0030) | 0.0052 (0.0029) | 0.0051 (0.0033) |
| `deep4/cbf-wceuoo-lzxbaus1-c9988-x-s1/run/130839906.net`, its twin of another seed | 2026-12-17 01:28 | 0.0030 (0.0025) | 0.0060 (0.0028) | 0.0050 (0.0029) | 0.0051 (0.0035) |
| `deep4/cbf-uocguf-lzxbaus1-c9988-b-s1/run/118639906.net`, trained 4 h more by Bellman | 2026-12-17 06:55 | 0.0030 (0.0023) | 0.0060 (0.0033) | 0.0050 (0.0025) | 0.0051 (0.0033) |
| `deep4/cbf-uocguf-lzxbaus1-c9988-b-s2/run/118639906.net`, its twin of another seed | 2026-12-17 08:28 | 0.0030 (0.0023) | 0.0059 (0.0031) | 0.0051 (0.0030) | 0.0051 (0.0033) |
| `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net`, the best before | 2026-12-08 00:34 | 0.0030 (0.0015) | 0.0064 (0.0028) | 0.0054 (0.0037) | 0.0051 (0.0036) |
| `deep3/cbf-gcfzth-qocrihs1-d999-x-s2/run/67559906.net`, its twin of another seed | 2026-12-08 | 0.0032 (0.0018) | 0.0064 (0.0030) | 0.0055 (0.0048) | 0.0052 (0.0042) |
| `deep4/cbf-lzxbau-oscnlrs1-d9988-x-s1/run/113139906.net`, 512,512,256,256, the finishes' start | 2026-12-13 21:46 | 0.0032 (0.0027) | 0.0060 (0.0032) | 0.0052 (0.0028) | 0.0052 (0.0033) |
| `deep4/cbf-lzxbau-oscnlrs1-d9988-x-s2/run/113139906.net`, its twin of another seed | 2026-12-13 21:49 | 0.0032 (0.0027) | 0.0060 (0.0030) | 0.0054 (0.0032) | 0.0050 (0.0031) |
| `deep256/cbf-oscnlr-qocrihs1-d998-x-s1/run/77639906.net`, 512,512,256, their start | 2026-12-09 19:38 | 0.0031 (0.0017) | 0.0065 (0.0028) | 0.0055 (0.0034) | 0.0050 (0.0031) |
| `deep256/cbf-oscnlr-qocrihs1-d998-x-s2/run/77639906.net`, its twin of another seed | 2026-12-09 19:52 | 0.0033 (0.0026) | 0.0066 (0.0021) | 0.0058 (0.0031) | 0.0047 (0.0028) |
| `optsplit2/gadam-s1/run/35879906.net`, the best before and their start | 2026-12-05 07:07 | 0.0041 (0.0028) | 0.0069 (0.0037) | 0.0059 (0.0044) | 0.0062 (0.0042) |
| `optsplit2/gadam-s3/run/35879906.net`, its twin of another seed | 2026-12-05 07:10 | 0.0046 (0.0032) | 0.0070 (0.0026) | 0.0065 (0.0043) | 0.0064 (0.0045) |
| `grow512b/w512-s1/run/14512311.net`, the best before that | 2026-12-04 08:31 | 0.0073 (0.0064) | 0.0089 (0.0037) | 0.0086 (0.0081) | 0.0084 (0.0082) |
| `cube0c/cube0-s1/run/9279906.net`, the start of both | 2026-11-19 05:10 | 0.0084 (0.0070) | 0.0096 (0.0038) | 0.0094 (0.0106) | 0.0094 (0.0102) |
| `reference/cubeful256-5500000.net` | 2026-11-17 03:45 | 0.0097 (0.0239) | 0.0119 (0.0229) | 0.0130 (0.0342) | 0.0121 (0.0340) |

| money | written (UTC) | bench-mgadam | bench-money | bench-mc0 |
| ----- | ------------- | ------------ | ----------- | --------- |
| `deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net`, the best, 512,512,256,256 | 2026-12-14 05:14 | 0.0030 (0.0014) | 0.0077 (0.0037) | 0.0048 (0.0014) |
| `deep4/jac-wgntlx-zijkois2-d9988-x-s2/run/105340000.net`, its twin of another seed | 2026-12-13 22:05 | 0.0030 (0.0012) | 0.0078 (0.0037) | 0.0049 (0.0014) |
| `deep4/jac-tayczg-wgntlxs1-c9988-b-s1/run/111140000.net`, the best above trained 4 h more by Bellman | 2026-12-17 14:50 | 0.0029 (0.0012) | 0.0078 (0.0044) | 0.0047 (0.0013) |
| `deep4/jac-tayczg-wgntlxs1-c9988-b-s2/run/111140000.net`, its twin of another seed | 2026-12-17 18:06 | 0.0030 (0.0013) | 0.0079 (0.0044) | 0.0047 (0.0013) |
| `deep4/jac-gkebuk-wgntlxs1-c9988-x-s1/run/123840000.net`, the best above trained 4 h more by sextet | 2026-12-17 22:19 | 0.0030 (0.0011) | 0.0079 (0.0042) | 0.0047 (0.0011) |
| `deep4/jac-gkebuk-wgntlxs1-c9988-x-s2/run/123840000.net`, its twin of another seed | 2026-12-17 12:42 | 0.0029 (0.0006) | 0.0079 (0.0042) | 0.0046 (0.0014) |
| `deep4/jac-yfumjc-zijkois2-c998-x-s1/run/112390000.net`, 512,512,256 trained as long | 2026-12-13 22:11 | 0.0030 (0.0021) | 0.0082 (0.0041) | 0.0045 (0.0013) |
| `deep4/jac-yfumjc-zijkois2-c998-x-s2/run/112390000.net`, its twin of another seed | 2026-12-14 05:23 | 0.0031 (0.0011) | 0.0081 (0.0041) | 0.0049 (0.0015) |
| `deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/68400000.net`, the best before and their start | 2026-12-09 19:20 | 0.0032 (0.0009) | 0.0084 (0.0032) | 0.0048 (0.0013) |
| `deep256/jac-zijkoi-tgxspds2-d998-x-s1/run/68400000.net`, its twin of another seed | 2026-12-09 19:25 | 0.0034 (0.0014) | 0.0082 (0.0030) | 0.0045 (0.0015) |
| `deep3r/jac-oegffl-tgxspds2-d999-x-s2/run/59760000.net`, 512,512,512 | 2026-12-09 22:07 | 0.0031 (0.0012) | 0.0081 (0.0035) | 0.0049 (0.0015) |
| `deep3r/jac-oegffl-tgxspds2-d999-x-s1/run/59760000.net`, its twin of another seed | 2026-12-09 22:00 | 0.0032 (0.0015) | 0.0085 (0.0031) | 0.0049 (0.0018) |
| `gpurules/mgadam-s2/run/26640000.net`, the best before that and its start | 2026-12-05 21:19 | 0.0040 (0.0017) | 0.0088 (0.0045) | 0.0056 (0.0025) |
| `gpurules/mgadam-s1/run/26640000.net`, its twin of another seed | 2026-12-05 21:16 | 0.0040 (0.0020) | 0.0090 (0.0045) | 0.0054 (0.0020) |
| `money0/mold-s2/run/14057347.net`, the best before that | 2026-12-03 01:07 | 0.0073 (0.0040) | 0.0110 (0.0042) | 0.0081 (0.0071) |
| `money256/c2/money/5500000.net`, its start | 2026-11-17 13:02 | 0.0100 (0.0289) | 0.0142 (0.0306) | 0.0116 (0.0382) |

| cubeless | written (UTC) | bench-cl512 | bench-cl256 |
| -------- | ------------- | ----------- | ----------- |
| `deep4/cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net`, the best, 512,512,256 | 2026-12-14 05:13 | 0.0019 | 0.0028 |
| `deep4/cbl-ofnpoe-rqqydws1-c998-x-s2/run/96090937.net`, its twin of another seed | 2026-12-13 21:49 | 0.0020 | 0.0028 |
| `deep4/cbl-whmppi-rqqydws1-d9988-x-s1/run/92490937.net`, 512,512,256,256 | 2026-12-13 22:26 | 0.0019 | 0.0029 |
| `deep4/cbl-whmppi-rqqydws1-d9988-x-s2/run/92490937.net`, its twin of another seed | 2026-12-14 05:38 | 0.0019 | 0.0029 |
| `deep4/cbl-ivckup-whmppis1-c9988-b-s1/run/96790937.net`, 512,512,256,256 trained 4 h more by Bellman | 2026-12-17 02:10 | 0.0019 | 0.0028 |
| `deep4/cbl-ivckup-whmppis1-c9988-b-s2/run/96790937.net`, its twin of another seed | 2026-12-17 19:52 | 0.0019 | 0.0029 |
| `deep4/cbl-mlfoun-whmppis1-c9988-x-s1/run/107190937.net`, trained 4 h more by sextet | 2026-12-17 01:52 | 0.0019 | 0.0028 |
| `deep4/cbl-mlfoun-whmppis1-c9988-x-s2/run/107190937.net`, its twin of another seed | 2026-12-17 08:48 | 0.0019 | 0.0029 |
| `deep256/cbl-rqqydw-afulmis1-d998-x-s1/run/63190937.net`, the best before and their start | 2026-12-09 20:01 | 0.0021 | 0.0029 |
| `deep256/cbl-rqqydw-afulmis1-d998-x-s2/run/63190937.net`, its twin of another seed | 2026-12-09 20:03 | 0.0022 | 0.0030 |
| `deep3r/cbl-ivcsvj-afulmis1-d999-x-s2/run/55990937.net`, 512,512,512 | 2026-12-09 22:46 | 0.0021 | 0.0030 |
| `deep3r/cbl-ivcsvj-afulmis1-d999-x-s1/run/55990937.net`, its twin of another seed | 2026-12-09 22:30 | 0.0023 | 0.0028 |
| `gpurules/cl-s1/run/29350937.net`, the best before that and its start | 2026-12-05 21:53 | 0.0030 | 0.0032 |
| `gpurules/cl-s2/run/29089217.net`, its twin of another seed | 2026-12-05 21:57 | 0.0032 | 0.0035 |
| `reference/cubeless256-5600000.net`, the best before `gpurules` and its start | 2026-11-16 18:00 | 0.0061 | 0.0063 |

| dmp | written (UTC) | bench-dmp512 | bench-dmp256 |
| --- | ------------- | ------------ | ------------ |
| `deep4/dmp-pzppko-wgrofls2-d9988-x-s1/run/84310609.net`, the best, 512,512,256,256 | 2026-12-13 21:54 | 0.0015 | 0.0025 |
| `deep4/dmp-pzppko-wgrofls2-d9988-x-s2/run/84310609.net`, its twin of another seed | 2026-12-13 22:40 | 0.0015 | 0.0025 |
| `deep4/dmp-uisqis-pzppkos1-c9988-b-s1/run/88210609.net`, the best above trained 4 h more by Bellman | 2026-12-17 10:58 | 0.0015 | 0.0025 |
| `deep4/dmp-uisqis-pzppkos1-c9988-b-s2/run/88210609.net`, its twin of another seed | 2026-12-17 03:09 | 0.0015 | 0.0025 |
| `deep4/dmp-yhteqz-pzppkos1-c9988-x-s1/run/97410609.net`, the best above trained 4 h more by sextet | 2026-12-17 05:50 | 0.0015 | 0.0025 |
| `deep4/dmp-yhteqz-pzppkos1-c9988-x-s2/run/97410609.net`, its twin of another seed | 2026-12-17 10:29 | 0.0015 | 0.0025 |
| `deep256/dmp-wgrofl-velcfxs1-d998-x-s2/run/58030609.net`, the best before and their start | 2026-12-09 20:07 | 0.0016 | 0.0029 |
| `deep256/dmp-wgrofl-velcfxs1-d998-x-s1/run/58030609.net`, its twin of another seed | 2026-12-09 20:06 | 0.0017 | 0.0029 |
| `deep3r/dmp-zowvcw-velcfxs1-d999-x-s1/run/51550609.net`, 512,512,512 | 2026-12-09 22:44 | 0.0016 | 0.0028 |
| `deep3r/dmp-zowvcw-velcfxs1-d999-x-s2/run/51550609.net`, its twin of another seed | 2026-12-09 22:58 | 0.0016 | 0.0028 |
| `gpurules/dmp-s1/run/27070609.net`, the best before that and its start | 2026-12-05 21:54 | 0.0021 | 0.0030 |
| `gpurules/dmp-s2/run/27257794.net`, its twin of another seed | 2026-12-05 21:57 | 0.0021 | 0.0031 |
| `reference/dmp256-5600000.net`, the best before `gpurules` and its start | 2026-11-15 16:44 | 0.0048 | 0.0055 |

- **cubeful: `deep4/cbf-wceuoo-lzxbaus1-c9988-x-s2/run/130839906.net`.**
  `deep256/cbf-oscnlr-qocrihs1-d998-x-s1/run/77639906.net` (512,512,256)
  deepened to 512,512,256,256 by `deepen 3 256` and trained on for 7.2
  hours (`jobs/sky/deep4.sh`, arm `cbf`), then finished by sextet for
  3.6 hours more, 17.7M games, from alpha 1e-5 with a warmup over the first tenth and a
  cosine to 1e-6 (`jobs/sky/deep4f.sh`, arm `cbfx`, seed 1902). Paired
  with the net it replaces, it is level on `bench-gadam` (-0.0001 +/-
  0.0002) and `bench-c3m` (+0.0000 +/- 0.0003), and ahead on `bench-ref`
  (-0.0004 +/- 0.0002), `bench-cube0` (-0.0002 +/- 0.0003) and
  `puretd-cubeful` (-0.0004 +/- 0.0001). Its doubles lose 0.0008 +/-
  0.0005 more on `bench-gadam` and 0.0007 +/- 0.0005 less on
  `bench-cube0`. The other seed and the two Bellman finishes of the same
  hours are within 0.0002 of it on every benchmark, and it is listed for
  its 0.0029 on `bench-gadam`, the only one of the four below 0.0030.
  Head to head over 4,000 games it beats the net it replaces by +0.0084 +/- 0.0030 a game, luck-adjusted
  ("In play").
- **cubeful before it: `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net`.**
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
  difference at the end; `dlo-s1` is listed for the lowest loss on
  `bench-gadam`. In the first hour, `5e-5` instead of `1e-4` saved
  0.00052 ± 0.00012 on `puretd-cubeful`; a 2M-game warmup at `1e-4`
  saved only 0.00004 ± 0.00008. The [restart comparison](experiments/deep3-restart.md)
  gives all five benchmarks and the recipe for a new schedule.
  The same parent deepened instead to 512,512,256, PureTD's 3-layer
  shape, by `deepen 2 256`, and trained by the same recipe over 41.8M
  games in 7.1 and 7.3 hours (`jobs/sky/deep256.sh`, arm `cbf`), ends
  level with it: `dlo-s1` less `cbf-oscnlr-...-s1` is -0.0001, -0.0001,
  -0.0001 and +0.0001 (+/- 0.0002) on the four, and the `s2` seed trails
  `s1` by 0.0002 to 0.0004 on three of them. It is ahead of the parent
  by 0.0003 to 0.0015 on every benchmark, both seeds, but for `s2` on
  `bench-cube0`, level (0.0001 +/- 0.0003). The narrower third
  layer is as good as the wider one for cubeful, and 512,512,512 stays
  listed, the older.
- **cubeful before that: `optsplit2/gadam-s1/run/35879906.net`, or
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
- **money: `deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net`, or its
  `s2` twin's, alike.** The net below deepened to 512,512,256,256 by
  `deepen 3 256` and trained on by the recipe above from alpha 5e-5, 36.9M
  games in 7.2 and 7.3 training hours (`jobs/sky/deep4.sh`, arm `jac`).
  Paired with its parent, `s1` / `s2` are ahead by 0.0001 / 0.0002 (+/-
  0.0002) on `bench-mgadam`, 0.0007 / 0.0007 (+/- 0.0003) on `bench-money`
  and 0.0004 / 0.0003 (+/- 0.0002) on `puretd-jacoby`, and level on
  `bench-mc0`. The parent trained as long at 512,512,256 (arm `jac3`) ends
  level with them but for `bench-money`, where they lead by 0.0005 and
  0.0003 (+/- 0.0003).
- **money before it: `deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/68400000.net`, or
  its `s1` twin's, alike.** `gpurules/mgadam-s2/run/26640000.net` below
  deepened to 512,512,256 by `deepen 2 256` and trained on by the
  recipe above from alpha 5e-5, 41.8M games in 6.8 and 6.9 training hours
  (`jobs/sky/deep256.sh`, arm `jac`). Paired with its parent, `s2` is
  ahead by 0.0009 +/- 0.0002 on `bench-mgadam`, 0.0004 +/- 0.0004 on
  `bench-money` and 0.0007 +/- 0.0003 on `bench-mc0`, and `s1` by
  0.0007, 0.0006 and 0.0010; the doubles lose less on all three. `s2` is
  listed for its lead on `bench-mgadam`, 0.0002 +/- 0.0001; `s1` leads
  on the other two by 0.0002 and 0.0003 (+/- 0.0002 to 0.0003).
  The same parent deepened instead to 512,512,512 by `deepen 2`, as
  cubeful's best, and trained by the same recipe over 33.1M games in
  6.6 and 6.8 hours (`jobs/sky/deep3r.sh`, arm `jac`), ends level with
  it: 512,512,512 less 512,512,256 of the same seed is -0.0002 / -0.0001
  on `bench-mgadam`, +0.0002 / -0.0003 on `bench-money`, +0.0003 /
  +0.0001 on `bench-mc0` and -0.0001 / -0.0003 on `puretd-jacoby` (s1 /
  s2, +/- 0.0001 to 0.0003), and head to head in play +0.0003 and
  +0.0006 a game adjusted (+/- 0.0018 and 0.0017). The narrower layer is as good
  and costs less a ply, so 512,512,256 stays listed.
- **money before it: `gpurules/mgadam-s2/run/26640000.net`, or
  `gpurules/mgadam-s1`'s, alike.** jacoby: the best cubeful net,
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
- **cubeless: `deep4/cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net`, or its
  `s2` twin's, alike.** The net below trained on as it was, at 512,512,256,
  by the recipe above from alpha 5e-5, 32.9M games in 7.2 training hours
  (`jobs/sky/deep4.sh`, arm `cbl3`). Paired with its parent, `s1` / `s2`
  are ahead by 0.0002 / 0.0001 (+/- 0.0001) on `bench-cl512`, 0.0001 /
  0.0001 (+/- 0.0002) on `bench-cl256` and 0.0002 / 0.0000 (+/- 0.0001) on
  `puretd-cubeless`. The parent deepened to 512,512,256,256 and trained as
  long (arm `cbl`) ends level with them, so the smaller net is listed.
- **cubeless before it: `deep256/cbl-rqqydw-afulmis1-d998-x-s1/run/63190937.net`,
  or its `s2` twin's, alike.** `gpurules/cl-s1/run/29350937.net` below
  deepened to 512,512,256 and trained on by the recipe above from alpha
  5e-5, 33.8M games in 7.5 training hours (`jobs/sky/deep256.sh`,
  arm `cbl`). Paired with its parent, each seed is ahead by 0.0008 +/-
  0.0002 on `bench-cl512`, a quarter, and 0.0002 +/- 0.0002 on
  `bench-cl256`. The seeds are level on both, 0.0000 +/- 0.0001.
  Deepened to 512,512,512 instead and trained as long
  (`jobs/sky/deep3r.sh`, arm `cbl`, 26.6M games in 7.3 hours), it ends
  level with 512,512,256: +0.0002 / -0.0000 on `bench-cl512`, -0.0001 /
  -0.0000 on `bench-cl256` and +0.0002 / +0.0000 on `puretd-cubeless`
  (+/- 0.0001 to 0.0002), and +0.0005 and +0.0004 a game adjusted head to
  head (+/- 0.0008).
- **cubeless before that: `gpurules/cl-s1/run/29350937.net`, or
  `gpurules/cl-s2`'s, alike.** `reference/cubeless256-5600000.net`
  widened to 512,512 and
  trained cubeless by the recipe above, 23.8M games in 4 training hours
  (`jobs/sky/gpurules.sh`, arm `cl`). Paired with its start it is ahead
  by 0.0031 +/- 0.0004 on `bench-cl512` and 0.0032 +/- 0.0004 on
  `bench-cl256`, about half. `cl-s1` is ahead of `cl-s2` by 0.0003 +/-
  0.0002 on `bench-cl256`.
- **dmp: `deep4/dmp-pzppko-wgrofls2-d9988-x-s1/run/84310609.net`, or its
  `s2` twin's, alike.** The net below deepened to 512,512,256,256 by
  `deepen 3 256` and trained on by the recipe above from alpha 5e-5, 26.3M
  games in 7.5 and 7.9 training hours (`jobs/sky/deep4.sh`, arm `dmp`).
  Paired with its parent, `s1` / `s2` are ahead by 0.0001 / 0.0001 (+/-
  0.0001) on `bench-dmp512`, 0.0004 / 0.0004 (+/- 0.0002) on
  `bench-dmp256` and 0.0003 / 0.0002 (+/- 0.0001) on `puretd-dmp`. dmp had
  no 512,512,256 control, so the layer's part in it is not known.
- **dmp before it: `deep256/dmp-wgrofl-velcfxs1-d998-x-s2/run/58030609.net`, or
  its `s1` twin's, alike.** `gpurules/dmp-s1/run/27070609.net` below
  deepened to 512,512,256 and trained on by the recipe above from alpha
  5e-5, 31.0M games in 7.5 training hours (`jobs/sky/deep256.sh`, arm
  `dmp`), its schedule finished this time. Paired with its parent, `s2`
  is ahead by 0.0005 +/- 0.0001 on `bench-dmp512`, a quarter, and 0.0001
  +/- 0.0002 on `bench-dmp256`, and `s1` by 0.0004 and 0.0001. The seeds
  differ by 0.0001 +/- 0.0001.
  Deepened to 512,512,512 instead and trained as long
  (`jobs/sky/deep3r.sh`, arm `dmp`, 24.5M games in 7.4 and 7.6 hours),
  it ends level with 512,512,256: -0.0002 / -0.0000 on `bench-dmp512`,
  -0.0001 / -0.0001 on `bench-dmp256` and on `puretd-dmp` (+/- 0.0001),
  and +0.0008 and +0.0003 a game adjusted head to head (+/- 0.0008).
- **dmp before that: `gpurules/dmp-s1/run/27070609.net`, or
  `gpurules/dmp-s2`'s, alike.** `reference/dmp256-5600000.net`
  widened to 512,512 and trained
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

### Trained on at 1-ply and 2-ply

Each rules' best 512,512,256 net trained on 4 more hours from its own
final rate, 5e-6, on an L4 (`jobs/sky/ply256.sh`,
`docs/experiments/ply256.md`): at `train ply 0` (sextet, the
control, `x`), `train ply 1` (`b1`) and `train ply 2` (`b2`), two seeds
each. None is a new best. The 0-ply control ends level with the parent
(within 0.0003 on every benchmark); both deeper arms end level with it
or behind on every benchmark, losing most in the doubles; the one
seed ahead, 1-ply `s2` on `puretd-cubeful` by 0.0003 +/- 0.0001, has a
twin level. Four of the eight 2-ply runs diverge after 2 hours. Loss
at 0-ply, all decisions; the games of the 2-hour checkpoint in brackets:

| cubeful | bench-gadam at 2 h | bench-gadam at 4 h | puretd-cubeful at 4 h |
| --- | --- | --- | --- |
| `deep256/cbf-oscnlr-qocrihs1-d998-x-s1/run/77639906.net`, the parent | 0.0031 | 0.0031 | 0.0031 |
| `ply256/cbf-ylhsmy-oscnlrs1-c998-b1-s1/run/78749677.net` | 0.0035 (78129906) | 0.0035 | 0.0032 |
| `ply256/cbf-ylhsmy-oscnlrs1-c998-b1-s2/run/78733656.net` | 0.0035 (78129906) | 0.0035 | 0.0030 |
| `ply256/cbf-andpgb-oscnlrs1-c998-b2-s1/run/77669906.net` | 0.0037 (77653906) | 0.0042 | 0.0035 |
| `ply256/cbf-andpgb-oscnlrs1-c998-b2-s2/run/77666305.net` | 0.0040 (77653906) | 0.0251 | 0.0249 |
| `ply256/cbf-lyzolb-oscnlrs1-c998-x-s1/run/100946250.net` | 0.0029 (88139906) | 0.0030 | 0.0032 |
| `ply256/cbf-lyzolb-oscnlrs1-c998-x-s2/run/100771857.net` | 0.0030 (88139906) | 0.0032 | 0.0033 |

| money | bench-mgadam at 2 h | bench-mgadam at 4 h | puretd-jacoby at 4 h |
| --- | --- | --- | --- |
| `deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/68400000.net`, the parent | 0.0032 | 0.0032 | 0.0029 |
| `ply256/jac-smnkzy-zijkois2-c998-b1-s1/run/69514971.net` | 0.0035 (68890000) | 0.0036 | 0.0034 |
| `ply256/jac-smnkzy-zijkois2-c998-b1-s2/run/69541136.net` | 0.0036 (68960000) | 0.0036 | 0.0034 |
| `ply256/jac-mxvjuo-zijkois2-c998-b2-s1/run/68429743.net` | 0.0039 (68414000) | 0.0112 | 0.0105 |
| `ply256/jac-mxvjuo-zijkois2-c998-b2-s2/run/68431277.net` | 0.0038 (68414000) | 0.0040 | 0.0033 |
| `ply256/jac-pkkebg-zijkois2-c998-x-s1/run/92662596.net` | 0.0032 (80400000) | 0.0034 | 0.0030 |
| `ply256/jac-pkkebg-zijkois2-c998-x-s2/run/92400419.net` | 0.0033 (80400000) | 0.0033 | 0.0028 |

| cubeless | bench-cl512 at 2 h | bench-cl512 at 4 h | puretd-cubeless at 4 h |
| --- | --- | --- | --- |
| `deep256/cbl-rqqydw-afulmis1-d998-x-s1/run/63190937.net`, the parent | 0.0021 | 0.0021 | 0.0022 |
| `ply256/cbl-vtllmb-rqqydws1-c998-b1-s1/run/64623774.net` | 0.0023 (63820937) | 0.0023 | 0.0023 |
| `ply256/cbl-vtllmb-rqqydws1-c998-b1-s2/run/64597966.net` | 0.0023 (63820937) | 0.0023 | 0.0023 |
| `ply256/cbl-aitsxf-rqqydws1-c998-b2-s1/run/63262136.net` | 0.0024 (63222437) | 0.0025 | 0.0023 |
| `ply256/cbl-aitsxf-rqqydws1-c998-b2-s2/run/63260568.net` | 0.0024 (63222437) | 0.0024 | 0.0023 |
| `ply256/cbl-djxgfi-rqqydws1-c998-x-s1/run/81077257.net` | 0.0023 (71990937) | 0.0022 | 0.0022 |
| `ply256/cbl-djxgfi-rqqydws1-c998-x-s2/run/81163470.net` | 0.0022 (71990937) | 0.0021 | 0.0021 |

| dmp | bench-dmp512 at 2 h | bench-dmp512 at 4 h | puretd-dmp at 4 h |
| --- | --- | --- | --- |
| `deep256/dmp-wgrofl-velcfxs1-d998-x-s2/run/58030609.net`, the parent | 0.0016 | 0.0016 | 0.0022 |
| `ply256/dmp-pyamid-wgrofls2-c998-b1-s1/run/59126963.net` | 0.0019 (58520609) | 0.0018 | 0.0021 |
| `ply256/dmp-pyamid-wgrofls2-c998-b1-s2/run/59127602.net` | 0.0018 (58520609) | 0.0018 | 0.0021 |
| `ply256/dmp-mkmvjs-wgrofls2-c998-b2-s1/run/58062893.net` | 0.0019 (58055109) | 0.0318 | 0.0313 |
| `ply256/dmp-mkmvjs-wgrofls2-c998-b2-s2/run/58062552.net` | 0.0018 (58055109) | 0.0353 | 0.0341 |
| `ply256-mean/dmp-vhzqkl-wgrofls2-c998-b2-s1/run/58086777.net`, damped | 0.0016 (58058609) | 0.0017 | 0.0021 |
| `ply256-mean/dmp-vhzqkl-wgrofls2-c998-b2-s2/run/58089498.net`, damped | 0.0017 (58058609) | 0.0017 | 0.0022 |
| `ply256/dmp-oythwr-wgrofls2-c998-x-s1/run/74494943.net` | 0.0016 (66030609) | 0.0016 | 0.0021 |
| `ply256/dmp-oythwr-wgrofls2-c998-x-s2/run/74181847.net` | 0.0016 (66030609) | 0.0016 | 0.0021 |

Paired by seed against the control at 2 h, before any run diverged,
1-ply is behind by 0.0000 to 0.0004 and 2-ply by 0.0000 to 0.0009 (the
mean of two seeds, +/- 0.0001 to 0.0002); their takes are within noise
of the control's on all four cube benchmarks. The tables by decision
kind are in the experiment doc. Neither deeper target pays per hour or
per dollar: each arm had one L4 for 4 hours, and 0-ply played 12 to 22
times the games of 1-ply and 250 to 800 times those of 2-ply. Every
2-ply run drifts, because its target, `H2`, leaves a uniform offset on
the net's values undamped (the experiment doc, "Why 2-ply training
diverges"): its numbers measure that fault, not what a corrected 2-ply
target is worth.

The two rows marked damped repeat the dmp `b2` pair with the mean of
`H1` and `H2` as the target (`jobs/sky/ply256-mean.sh`). Both seeds
stay stable for the 4 hours and end 0.0000 to 0.0001 (+/- 0.0001)
behind the control on both benchmarks (the experiment doc,
"Damped-target stability check: DMP"). Neither is a new best.

### The backup at batch 1024

The money 512,512,256 net trained on 3 more hours on an L4 at a constant
5e-6 (`jobs/sky/backup1024.sh`, `docs/experiments/backup1024.md`): by
sampled (`s`), sextet (`x`, the control), Bellman (`b`), and sextet for 2 h
then Bellman (`xb`), three seeds each. Loss at 0-ply, all decisions:

| money, the last net | bench-mgadam | bench-money | bench-mc0 | puretd-jacoby |
| --- | --- | --- | --- | --- |
| `deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/68400000.net`, the parent | 0.0032 | 0.0084 | 0.0048 | 0.0029 |
| `backup1024/jac-fmcyro-zijkois2-c998-s-s1/run/145756086.net` | 0.0033 | 0.0086 | 0.0050 | 0.0029 |
| `backup1024/jac-hntpka-zijkois2-c998-x-s1/run/86353930.net` | 0.0034 | 0.0083 | 0.0051 | 0.0028 |
| `backup1024/jac-rvqueb-zijkois2-c998-b-s1/run/74038911.net` | 0.0032 | 0.0080 | 0.0049 | 0.0029 |
| `backup1024/jac-klvmsg-zijkois2-c998-xb-s1/run/82330918.net` | 0.0032 | 0.0080 | 0.0047 | 0.0028 |
| `backup1024/jac-fmcyro-zijkois2-c998-s-s2/run/145711029.net` | 0.0035 | 0.0082 | 0.0049 | 0.0031 |
| `backup1024/jac-hntpka-zijkois2-c998-x-s2/run/86362478.net` | 0.0032 | 0.0080 | 0.0046 | 0.0028 |
| `backup1024/jac-rvqueb-zijkois2-c998-b-s2/run/74062390.net` | 0.0032 | 0.0078 | 0.0047 | 0.0029 |
| `backup1024/jac-klvmsg-zijkois2-c998-xb-s2/run/82275814.net` | 0.0033 | 0.0080 | 0.0046 | 0.0029 |
| `backup1024/jac-fmcyro-zijkois2-c998-s-s3/run/147088392.net` | 0.0033 | 0.0079 | 0.0049 | 0.0028 |
| `backup1024/jac-hntpka-zijkois2-c998-x-s3/run/86471592.net` | 0.0032 | 0.0080 | 0.0048 | 0.0029 |
| `backup1024/jac-rvqueb-zijkois2-c998-b-s3/run/74071704.net` | 0.0032 | 0.0082 | 0.0047 | 0.0028 |
| `backup1024/jac-klvmsg-zijkois2-c998-xb-s3/run/82204489.net` | 0.0034 | 0.0079 | 0.0045 | 0.0028 |

Paired by seed over the last hour's checkpoints, sampled is 0.0002 +/-
0.0001 behind sextet on `bench-mgadam` (95% over seeds) and 0.0001 to 0.0002
behind on the others; Bellman and the Bellman finish are within 0.0001 of
sextet on all four. None is a new best.

## Against gnubg and PureTD

Every benchmark has gnubg 1.08.003 at 0, 1
and 2-ply scored on it by `tools/gnubg/`, and PureTD's published nets
(`best_models/`) by `score <bench> puretd:<export> <net>`, each as it
plays, the same way and on the same decisions as fern's nets. PureTD
decides at 0-ply. All decisions, the doubles alone in brackets; gnubg's
choices are kept beside each benchmark as `gnubg-<ply>.txt`. Until
2026-12-17 they were gnubg 1.07.001's, kept now as `gnubg-1.07-<ply>.txt`:
its moves score the same within 0.0004, but it doubled worse at 0 and
1-ply, by up to 0.0121 a double (`bench-mc0`, 1-ply):

| cubeful | bench-gadam | bench-ref | bench-cube0 | bench-c3m |
| ------- | ----------- | --------- | ----------- | --------- |
| `deep4/cbf-wceuoo-lzxbaus1-c9988-x-s2/run/130839906.net`, fern's best | 0.0029 (0.0023) | 0.0060 (0.0030) | 0.0052 (0.0029) | 0.0051 (0.0033) |
| `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net`, fern's best before | 0.0030 (0.0015) | 0.0064 (0.0028) | 0.0054 (0.0037) | 0.0051 (0.0036) |
| `deep4/cbf-lzxbau-oscnlrs1-d9988-x-s1/run/113139906.net`, 512,512,256,256 | 0.0032 (0.0027) | 0.0060 (0.0032) | 0.0052 (0.0028) | 0.0052 (0.0033) |
| `deep256/cbf-oscnlr-qocrihs1-d998-x-s1/run/77639906.net`, 512,512,256 | 0.0031 (0.0017) | 0.0065 (0.0028) | 0.0055 (0.0034) | 0.0050 (0.0031) |
| `optsplit2/gadam-s1/run/35879906.net`, fern's best before | 0.0041 (0.0028) | 0.0069 (0.0037) | 0.0059 (0.0044) | 0.0062 (0.0042) |
| PureTD `experimental/cubeful_money_768_768_256_256_256`, its strongest money net, played cubeful | 0.0041 (0.0095) | 0.0075 (0.0096) | 0.0056 (0.0077) | 0.0049 (0.0049) |
| PureTD `cubeful_money_512_512_256_256` | 0.0043 (0.0073) | 0.0062 (0.0034) | 0.0056 (0.0047) | 0.0052 (0.0047) |
| PureTD `small_models/cubeful_money_512_512_256` | 0.0046 (0.0074) | 0.0064 (0.0039) | 0.0060 (0.0049) | 0.0052 (0.0044) |
| PureTD `cubeful_money_512_512_256` | 0.0049 (0.0083) | 0.0079 (0.0037) | 0.0070 (0.0099) | 0.0058 (0.0072) |
| gnubg 0-ply | 0.0065 (0.0052) | 0.0089 (0.0049) | 0.0085 (0.0066) | 0.0076 (0.0077) |
| gnubg 1-ply | 0.0040 (0.0047) | 0.0062 (0.0028) | 0.0053 (0.0033) | 0.0056 (0.0050) |
| gnubg 2-ply | 0.0023 (0.0030) | 0.0049 (0.0022) | 0.0038 (0.0026) | 0.0036 (0.0022) |

| money | bench-mgadam | bench-money | bench-mc0 | puretd-5lw-jacoby |
| ----- | ------------ | ----------- | --------- | ----------------- |
| `deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net`, fern's best | 0.0030 (0.0014) | 0.0077 (0.0037) | 0.0048 (0.0014) | 0.0031 (0.0020) |
| `deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/68400000.net`, fern's best before | 0.0032 (0.0009) | 0.0084 (0.0032) | 0.0048 (0.0013) | 0.0034 (0.0026) |
| `gpurules/mgadam-s2/run/26640000.net`, fern's best before that | 0.0040 (0.0017) | 0.0088 (0.0045) | 0.0056 (0.0025) | 0.0042 (0.0037) |
| PureTD `experimental/cubeful_money_768_768_256_256_256`, its strongest | 0.0022 (0.0011) | 0.0064 (0.0045) | 0.0035 (0.0011) | 0.0017 (0.0005) |
| PureTD `cubeful_money_512_512_256_256` | 0.0022 (0.0010) | 0.0076 (0.0037) | 0.0038 (0.0010) | 0.0025 (0.0008) |
| PureTD `small_models/cubeful_money_512_512_256` | 0.0029 (0.0010) | 0.0074 (0.0044) | 0.0046 (0.0010) | 0.0032 (0.0019) |
| PureTD `cubeful_money_512_512_256` | 0.0037 (0.0015) | 0.0081 (0.0040) | 0.0057 (0.0015) | 0.0040 (0.0020) |
| gnubg 0-ply | 0.0065 (0.0078) | 0.0111 (0.0034) | 0.0075 (0.0041) | 0.0059 (0.0049) |
| gnubg 1-ply | 0.0042 (0.0051) | 0.0084 (0.0032) | 0.0057 (0.0041) | 0.0038 (0.0035) |
| gnubg 2-ply | 0.0023 (0.0017) | 0.0067 (0.0033) | 0.0032 (0.0013) | 0.0021 (0.0021) |
| fern's best at 2-ply | 0.0012 (0.0003) | | | |

| cubeless | bench-cl512 | bench-cl256 |
| -------- | ----------- | ----------- |
| `deep4/cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net`, fern's best | 0.0019 | 0.0028 |
| `deep256/cbl-rqqydw-afulmis1-d998-x-s1/run/63190937.net`, fern's best before | 0.0021 | 0.0029 |
| `gpurules/cl-s1/run/29350937.net`, fern's best before that | 0.0030 | 0.0032 |
| PureTD `experimental/cubeless_prob5_768_768_256_256_256`, its strongest | 0.0012 | 0.0023 |
| PureTD `cubeless_prob5_512_512_256_256` | 0.0015 | 0.0025 |
| PureTD `cubeless_money_512_512_256_256` | 0.0019 | 0.0029 |
| PureTD `small_models/cubeless_prob5_512_512_256` | 0.0021 | 0.0029 |
| PureTD `cubeless_money_512_512_256` | 0.0025 | 0.0033 |
| gnubg 0-ply | 0.0040 | 0.0050 |
| gnubg 1-ply | 0.0026 | 0.0031 |
| gnubg 2-ply | 0.0011 | 0.0019 |
| fern's best at 2-ply | 0.0007 | |

| dmp | bench-dmp512 | bench-dmp256 |
| --- | ------------ | ------------ |
| `deep4/dmp-pzppko-wgrofls2-d9988-x-s1/run/84310609.net`, fern's best | 0.0015 | 0.0025 |
| `deep256/dmp-wgrofl-velcfxs1-d998-x-s2/run/58030609.net`, fern's best before | 0.0016 | 0.0029 |
| `gpurules/dmp-s1/run/27070609.net`, fern's best before that | 0.0021 | 0.0030 |
| PureTD `dmp_512_512_256_256` | 0.0019 | 0.0031 |
| PureTD `dmp_512_512_256` | 0.0028 | 0.0035 |
| gnubg 0-ply | 0.0038 | 0.0042 |
| gnubg 1-ply | 0.0021 | 0.0031 |
| gnubg 2-ply | 0.0012 | 0.0020 |

fern's best nets at 2-ply (`set score ply 2`, the play filter's
defaults, 2026-12-19, [ply2play](experiments/ply2play.md)) beat gnubg
2-ply on all four benchmarks they were scored on: 2-ply takes 58-80% off
their move loss at 0-ply. Those are the money and cubeless bests only;
the cubeful and dmp bests and the other benchmarks have not been scored
at 2-ply. As everywhere here, 0-ply is the key metric, and these rows
stand beside it, not in its place.

`small_models/` is PureTD's `best_models/experimental/small_models/`,
the stronger of its 512,512,256 nets for cubeful and cubeless; its
exports are `cubeful-3l-27a728cf.bin` and `prob5-3l.bin` in
`../runs/puretd/`.

PureTD's nets are named by their file in its repo (commit 8761df7) and
exported to `../runs/puretd/` by `tools/puretd-export.py`. The
checkpoints' md5s, as PureTD's README names them, and the exports':

| export | PureTD checkpoint | its md5 | the export's md5 |
| ------ | ----------------- | ------- | ---------------- |
| `cubeful-5lw.bin` | `experimental/cubeful_money_768_768_256_256_256.pt` | `16039ea7` | `611e59a9` |
| `prob5-5lw.bin` | `experimental/cubeless_prob5_768_768_256_256_256.pt` | `b8d4306c` | `c36554ad` |
| `cubeful-4l.bin` | `cubeful_money_512_512_256_256.pt` | `3aad8855` | `5acc11a0` |
| `prob5-4l.bin` | `cubeless_prob5_512_512_256_256.pt` | `1cbd8a17` | `bf013cd0` |
| `cubeless-4l.bin` | `cubeless_money_512_512_256_256.pt` | `db0cb827` | `d739fa1e` |
| `dmp-4l.bin` | `dmp_512_512_256_256.pt` | `efa3fc96` | `cfeec967` |
| `cubeful-3l.bin` | `cubeful_money_512_512_256.pt` | `799f8c75` | `73fe9b78` |
| `cubeful-3l-27a728cf.bin` | `experimental/small_models/cubeful_money_512_512_256.pt` | `27a728cf` | `f9dcb39a` |
| `prob5-3l.bin` | `experimental/small_models/cubeless_prob5_512_512_256.pt` | `3da8e498` | `ce99a9f8` |
| `dmp-3l.bin` | `dmp_512_512_256.pt` | `ead71c11` | `9fdab329` |
| `cubeless-3l.bin` | `cubeless_money_512_512_256.pt` | `b65642b4` | `ad71b2c8` |
| `cubeful-4l-6afda0f8.bin` | `history/cubeful_money_512_512_256_256_6afda0f8.pt` | `6afda0f8` | `c387be65` |
| `cubeful-4l-run1-e9f7ddc8.bin` | `experimental/recipe_runs/cubeful_money_512_512_256_256_run1.pt` | `e9f7ddc8` | `4e0f70f8` |
| `cubeful-4l-run2-60bd300a.bin` | `experimental/recipe_runs/cubeful_money_512_512_256_256_run2.pt` | `60bd300a` | `b35b8b4d` |
| `prob5-4l-ac95a983.bin` | `history/cubeless_prob5_512_512_256_256_ac95a983.pt` | `ac95a983` | `dfdffffc` |
| `prob5-4l-run1-64860333.bin` | `experimental/recipe_runs/cubeless_prob5_512_512_256_256_run1.pt` | `64860333` | `c9c45e7d` |
| `prob5-4l-run2-5d130631.bin` | `experimental/recipe_runs/cubeless_prob5_512_512_256_256_run2.pt` | `5d130631` | `882208e1` |

**PureTD's strongest nets, the wide 5-layer 768,768,256,256,256**
(2026-12-12, fern fff4f10, `../runs/puretd-5lw/score.sh`), at 0-ply,
paired, the 5L less the other, all decisions:

| rules | benchmark | 5L | 5L less fern's best | 5L less PureTD 4L |
| ----- | --------- | -- | ------------------- | ----------------- |
| money | `bench-mgadam` | 0.0022 | -0.0010 +/- 0.0003 | -0.0001 +/- 0.0002 |
| money | `bench-money` | 0.0064 | -0.0020 +/- 0.0006 | -0.0011 +/- 0.0004 |
| money | `bench-mc0` | 0.0035 | -0.0013 +/- 0.0003 | -0.0003 +/- 0.0003 |
| money | `puretd-jacoby` | 0.0013 | -0.0016 +/- 0.0002 | -0.0003 +/- 0.0002 |
| cubeful | `bench-gadam` | 0.0041 | +0.0011 +/- 0.0011 | -0.0002 +/- 0.0003 |
| cubeful | `bench-ref` | 0.0075 | +0.0011 +/- 0.0012 | +0.0014 +/- 0.0009 |
| cubeful | `bench-cube0` | 0.0056 | +0.0002 +/- 0.0004 | -0.0000 +/- 0.0003 |
| cubeful | `bench-c3m` | 0.0049 | -0.0002 +/- 0.0004 | -0.0003 +/- 0.0003 |
| cubeful | `puretd-cubeful` | 0.0016 | -0.0016 +/- 0.0003 | -0.0003 +/- 0.0002 |
| cubeless | `bench-cl512` | 0.0012 | -0.0009 +/- 0.0001 | -0.0003 +/- 0.0001 |
| cubeless | `bench-cl256` | 0.0023 | -0.0006 +/- 0.0002 | -0.0002 +/- 0.0001 |
| cubeless | `puretd-cubeless` | 0.0010 | -0.0012 +/- 0.0002 | -0.0003 +/- 0.0001 |

fern's best was then `deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/68400000.net`
for money, `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net` for
cubeful and `deep256/cbl-rqqydw-afulmis1-d998-x-s1/run/63190937.net`
for cubeless. The money and prob5 5L are PureTD's strongest nets and
the strongest either engine has at 0-ply: ahead of fern's best on every
money and cubeless benchmark, fern's own included, by 0.0006 to 0.0020,
and of PureTD's 4L by 0.0001 to 0.0011. The lead is checker play: on
the moves where neither missed, the 5L less fern's best is -0.0013,
-0.0026, -0.0017 and -0.0018 on the four money benchmarks and -0.0010,
-0.0007 and -0.0012 on the three cubeless (+/- 0.0001 to 0.0006).

Cubeful, played without the jacoby it was trained under, the 5L is
level with fern's best and with PureTD's 4L on fern's four benchmarks,
but for its doubles, worse than gnubg 0-ply's on all but `bench-c3m`:
0.0049 to 0.0096 a double against fern's 0.0015 to 0.0037 and the 4L's
0.0034 to 0.0073 (5L less 4L +0.0023 +/- 0.0014 `bench-gadam`, +0.0062
+/- 0.0032 `bench-ref`, +0.0030 +/- 0.0016 `bench-cube0`). Its moves are ahead of
fern's by 0.0002 to 0.0008 where neither missed. On `puretd-cubeful`,
where the 4L sampled and rolled out, it is ahead of both, its doubles
included.

**fern at PureTD's 4-layer shape (`jobs/sky/deep4.sh`, 2026-12-16,
fern e2543e8, `../runs/deep4-stage1/score.py`).** Each rules'
512,512,256 net of deep256 deepened to 512,512,256,256 and trained on for
about 7 hours. PureTD's 4-layer net less fern's, at 0-ply, paired, both
seeds, all decisions and the moves where neither missed:

| rules | benchmark | PureTD 4L less fern 4L `s1` / `s2` | moves, neither missed |
| ----- | --------- | ---------------------------------- | --------------------- |
| cubeful | `bench-gadam` | +0.0011 / +0.0012 (+/- 0.0010) | +0.0001 / +0.0000 (+/- 0.0005) |
| cubeful | `bench-ref` | +0.0002 / +0.0001 (+/- 0.0005) | -0.0003 / -0.0003 (+/- 0.0005) |
| cubeful | `bench-cube0` | +0.0004 / +0.0002 (+/- 0.0005) | -0.0001 / -0.0003 (+/- 0.0004) |
| cubeful | `bench-c3m` | -0.0000 / +0.0002 (+/- 0.0005) | -0.0002 / -0.0003 (+/- 0.0003) |
| cubeful | `puretd-cubeful` | -0.0009 / -0.0010 (+/- 0.0003) | -0.0006 / -0.0007 (+/- 0.0003) |
| money | `bench-mgadam` | -0.0008 / -0.0007 (+/- 0.0002) | -0.0009 / -0.0008 (+/- 0.0002) |
| money | `bench-money` | -0.0001 / -0.0002 (+/- 0.0006) | -0.0008 / -0.0009 (+/- 0.0005) |
| money | `bench-mc0` | -0.0010 / -0.0011 (+/- 0.0004) | -0.0008 / -0.0009 (+/- 0.0004) |
| money | `puretd-jacoby` | -0.0009 / -0.0010 (+/- 0.0002) | -0.0009 / -0.0011 (+/- 0.0002) |
| cubeless | `bench-cl512` | -0.0004 / -0.0004 (+/- 0.0001) | -0.0005 / -0.0005 (+/- 0.0001) |
| cubeless | `bench-cl256` | -0.0004 / -0.0004 (+/- 0.0002) | -0.0003 / -0.0003 (+/- 0.0002) |
| cubeless | `puretd-cubeless` | -0.0010 / -0.0008 (+/- 0.0002) | -0.0009 / -0.0008 (+/- 0.0002) |
| dmp | `bench-dmp512` | +0.0003 / +0.0003 (+/- 0.0001) | +0.0003 / +0.0003 (+/- 0.0001) |
| dmp | `bench-dmp256` | +0.0005 / +0.0006 (+/- 0.0002) | +0.0005 / +0.0005 (+/- 0.0001) |
| dmp | `puretd-dmp` | +0.0002 / +0.0001 (+/- 0.0002) | +0.0003 / +0.0002 (+/- 0.0002) |

At the same shape fern is ahead at dmp, and level cubeful on its own
benchmarks but behind on PureTD's. Under money and cubeless PureTD leads by
0.0003 to 0.0011 in checker play. fern's cubeless best, 512,512,256, trails
by 0.0004, 0.0003 and 0.0007 (+/- 0.0002) on the three.

**What PureTD's 4-layer lead is made of (2026-12-18, fern 43927b9,
`../runs/gap4l/`).** PureTD's paper (Strehl, arXiv 2608.15146,
Appendices F and G) and its repo give the recipe behind its 4-layer
nets. Its original money net, `history/cubeful_money_512_512_256_256`
(6afda0f8), took about 250M self-play episodes: a 49M-episode base
(a DMP ladder grown to 512,512,256,256, then cubeless equity), then the
cubeful fork, 27M sampled and 171M exact-Bellman. A recipe that trains
nets within 1 mEq a game of it is committed, with its finals. The
current `cubeful_money_512_512_256_256` (3aad8855, `cubeful-4l.bin`)
is 6afda0f8 trained on by five more cycles of 100M exact-Bellman
episodes, each a fresh Adam and a linear anneal from 1.62e-5 to 2.7e-7,
gaining +2.6, +1.6, +1.2, +0.6 and +0.5 mEq a game. The prob5 net
(1cbd8a17) is likewise the ~120M-episode recipe net, ac95a983, and
five cycles. So the money net fern is measured against had about 750M
episodes, 690M of them exact, against about 141M games behind fern's
best (36M cubeful, then 105M jacoby, nearly all sextet). PureTD's
`dmp-4l` is the base's DMP net, about 18M episodes in the recipe, its
least trained 4-layer net and the one fern beats. The rest of the recipe is
much as fern's: one linear equity output trained to the squared error
(five sigmoids, each by cross-entropy, for prob5), Adam with its usual
betas, 0-ply greedy play in training, no exploration, clipping or decay.
It differs in taking an Adam step for every 256 positions, not 1024,
with targets computed on weights frozen for each round of 1,000 games.

The older nets, exported from the same commit
(`cubeful-4l-6afda0f8.bin`, `cubeful-4l-run1-e9f7ddc8.bin`,
`prob5-4l-ac95a983.bin`, `prob5-4l-run1-64860333.bin`), place fern on
PureTD's curve. At 0-ply, paired, all decisions, the first named less
the second; `jac` is fern's money best,
`deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net`, and `cbl` its
cubeless best, `deep4/cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net`:

| rules | benchmark | 6afda0f8 less `jac` | recipe rerun 1 less `jac` | 3aad8855 less 6afda0f8 | the same, behind with 2+ back |
| ----- | --------- | ------------------- | ------------------------- | ---------------------- | ----------------------------- |
| money | `puretd-jacoby` | -0.0004 +/- 0.0002 | -0.0001 +/- 0.0002 | -0.0005 +/- 0.0002 | -0.0006 +/- 0.0003 |
| money | `bench-mgadam` | -0.0004 +/- 0.0002 | -0.0002 +/- 0.0002 | -0.0004 +/- 0.0002 | -0.0008 +/- 0.0003 |
| money | `bench-money` | -0.0000 +/- 0.0005 | +0.0000 +/- 0.0006 | -0.0001 +/- 0.0004 | -0.0016 +/- 0.0007 |
| money | `bench-mc0` | -0.0006 +/- 0.0004 | -0.0011 +/- 0.0003 | -0.0004 +/- 0.0002 | -0.0005 +/- 0.0006 |

| rules | benchmark | ac95a983 less `cbl` | recipe rerun 1 less `cbl` | 1cbd8a17 less ac95a983 | `cubeless-4l` less `cbl` |
| ----- | --------- | ------------------- | ------------------------- | ---------------------- | ------------------------ |
| cubeless | `puretd-cubeless` | -0.0006 +/- 0.0002 | -0.0005 +/- 0.0002 | -0.0001 +/- 0.0001 | -0.0003 +/- 0.0002 |
| cubeless | `bench-cl512` | -0.0002 +/- 0.0001 | -0.0002 +/- 0.0002 | -0.0003 +/- 0.0001 | -0.0000 +/- 0.0001 |
| cubeless | `bench-cl256` | -0.0000 +/- 0.0002 | -0.0000 +/- 0.0002 | -0.0003 +/- 0.0002 | +0.0001 +/- 0.0002 |

In play (`match`, seed 21, 10,000 games, 0-ply, luck by PureTD's
current 4-layer net of the rules), the first named's points a game,
adjusted:

| rules | match | adjusted | raw |
| ----- | ----- | -------- | --- |
| money | `jac` vs 6afda0f8 | -0.0099 +/- 0.0018 | +0.035 +/- 0.025 |
| money | `jac` vs 3aad8855 (above) | -0.0205 +/- 0.0018 | -0.024 +/- 0.025 |
| money | 3aad8855 vs 6afda0f8 | +0.0097 +/- 0.0017 | -0.004 +/- 0.024 |
| cubeless | `cbl` vs ac95a983 | -0.0076 +/- 0.0009 | +0.005 +/- 0.011 |
| cubeless | `cbl` vs 1cbd8a17 (above) | -0.0106 +/- 0.0009 | -0.001 +/- 0.011 |
| cubeless | 1cbd8a17 vs ac95a983 | +0.0040 +/- 0.0008 | +0.001 +/- 0.011 |
| cubeless | `cbl` vs `cubeless-4l` | -0.0065 +/- 0.0009 | -0.019 +/- 0.011 |

fern's estimator gives PureTD's continued training what PureTD measured
(+10.3 and +3.3 mEq over 200,000 games). Under money, half of fern's
gap, in play and on the benchmarks, is that continued training, and it
is largest where the gap lives, the mover behind with two or more
checkers back. The other half is fern still behind the 250M-episode
net. PureTD's own retraining curve (the paper's Figure 5b, the cubeful
fork against 6afda0f8, with the base's 49M episodes added; read from its
plotted points, +/- 3 to 6) was at -46 at 75M episodes, the end of its
sampled legs, -19 at 90M, -9 at 114M, -3 at 154M and level from about
190M. fern's money best, at -10, stands where PureTD's recipe stood at
110M to 130M episodes, at about as many games. Neither recipe, then, is
much ahead for its games: the money gap is mostly the games PureTD
trained and fern has not. It is so at dmp too, the other way round.

Cubeless is different. fern trails PureTD's one-output equity net,
`cubeless-4l`, the cubeless base from which PureTD's prob5 and cubeful
forks start, nearly as much as the prob5 recipe net, and its continued
training explains only 3 to 4 of the 10.6 mEq. So the prob5 head is not
most of it, nor, as far as the recipe tells, more games: in the recipe
that base has about 49M episodes to fern's 96M, though the released
net's own history is not published. The likeliest difference there is
where its trunk came
from: PureTD's is its DMP net, a start its README says speeds cubeless
training and keeps it off plateaus, while fern's cubeless best descends
from its 256,256 cubeless reference net (5.6M games), not from its dmp
nets, which lead PureTD's.

fern's own curve still rises where its benchmarks call it flat. deep4's
4-hour finishing legs (stage 2), level with their parent on every money
benchmark, beat it in play by +0.0021 +/- 0.0013 (sextet,
`jac-gkebuk-wgntlxs1-c9988-x-s1/run/123840000.net`) and +0.0023 +/-
0.0013 (Bellman, `jac-tayczg-wgntlxs1-c9988-b-s1/run/111140000.net`),
the same seed and luck reference as above; cubeless, +0.0006 +/- 0.0005
(`cbl-mlfoun-whmppis1-c9988-x-s1/run/107190937.net` against its parent).
A gain of 0.0001 a decision, the benchmarks' resolution, is about 2 to
2.5 mEq a game, one of PureTD's late cycles, so a leg's gain wants a
luck-adjusted match of 10,000 games or more beside its benchmark loss.
And a longer schedule pays: deep256's cubeful and cubeless arms run
once for 16 hours rather than 8 (`jobs/sky/long256.sh`, trained
2026-12-10, first scored here), paired with deep256's finals of the
same seeds, `s1` / `s2`:

| rules | benchmark | 16 h less 8 h |
| ----- | --------- | ------------- |
| cubeful | `puretd-cubeful` | -0.0002 / -0.0001 (+/- 0.0002) |
| cubeful | `bench-gadam` | -0.0002 / -0.0004 (+/- 0.0002) |
| cubeful | `bench-ref` | -0.0003 / -0.0005 (+/- 0.0002) |
| cubeless | `puretd-cubeless` | -0.0002 / -0.0004 (+/- 0.0002) |
| cubeless | `bench-cl512` | -0.0003 / -0.0003 (+/- 0.0001) |
| cubeless | `bench-cl256` | -0.0001 / -0.0002 (+/- 0.0001) |

In play, cubeless `s1` against deep256's `s1` (the settings above,
luck by `prob5-4l`), the 16-hour net
(`long256/cbl-zobrca-afulmis1-d998-x-s1/run/97030937.net`) is +0.0037
+/- 0.0008 a game. deep256's final continued 8 hours at a peak of 2e-5
(`jobs/sky/cont256.sh`, `cont256/cbl-bjezmm-rqqydws1-c998-x-s1/run/95662937.net`)
is +0.0022 +/- 0.0007, and -0.0000 to -0.0002 on the benchmarks:
restarting an annealed net gains less than one schedule of the same
hours. The 16-hour 512,512,256 is level on the benchmarks with deep4's
cubeless best, which had as many games in two schedules (-0.0001,
-0.0001 and +0.0000), and both are about +0.0035 a game on deep256's in
play, so at these hours a cubeless net gains about 0.004 a game in 8
more hours, a third of its gap to `prob5-4l`.

**fern at PureTD's 3-layer shape (`jobs/sky/deep256.sh`).** Each rules'
512,512 best deepened to 512,512,256 and trained on for about 7 hours
("Every net on every benchmark"), paired with PureTD's stronger
512,512,256 net of its rules, PureTD's less fern's, both seeds:

| rules | benchmark | PureTD 3L less fern `s1` / `s2` | PureTD 4L less fern `s1` / `s2` |
| ----- | --------- | ------------------------------- | ------------------------------- |
| cubeful | `bench-gadam` | +0.0015 / +0.0012 (+/- 0.0008) | +0.0012 / +0.0010 (+/- 0.0010) |
| cubeful | `bench-ref` | -0.0001 / -0.0002 (+/- 0.0006) | -0.0003 / -0.0005 (+/- 0.0005) |
| cubeful | `bench-cube0` | +0.0006 / +0.0002 (+/- 0.0004) | +0.0002 / -0.0002 (+/- 0.0005) |
| cubeful | `bench-c3m` | +0.0002 / +0.0005 (+/- 0.0004) | +0.0002 / +0.0005 (+/- 0.0005) |
| money | `bench-mgadam` | -0.0005 / -0.0003 (+/- 0.0002) | -0.0011 / -0.0009 (+/- 0.0003) |
| money | `bench-money` | -0.0008 / -0.0010 (+/- 0.0005) | -0.0006 / -0.0008 (+/- 0.0005) |
| money | `bench-mc0` | +0.0001 / -0.0002 (+/- 0.0003) | -0.0008 / -0.0011 (+/- 0.0004) |
| cubeless | `bench-cl512` | -0.0000 / -0.0001 (+/- 0.0002) | -0.0006 / -0.0007 (+/- 0.0002) |
| cubeless | `bench-cl256` | -0.0000 / -0.0001 (+/- 0.0002) | -0.0004 / -0.0005 (+/- 0.0002) |
| dmp | `bench-dmp512` | +0.0011 / +0.0012 (+/- 0.0002) | +0.0002 / +0.0003 (+/- 0.0001) |
| dmp | `bench-dmp256` | +0.0007 / +0.0007 (+/- 0.0002) | +0.0002 / +0.0002 (+/- 0.0002) |

At PureTD's 3-layer size, fern is level with PureTD's 3-layer net for
cubeless; level or a little ahead for cubeful, by 0.0012 to 0.0015 on
`bench-gadam`, its own line's; ahead for dmp by 0.0007 to 0.0012; and
behind for money on `bench-mgadam` and `bench-money`, level on
`bench-mc0`. For cubeful it is level with PureTD's 4-layer net as well,
within two errors on all four. The parents had trailed PureTD's 3-layer
nets by 0.0012, 0.0014 and 0.0009 on the three money benchmarks and by
0.0009 on `bench-cl512`. For dmp fern's 512,512,256 is now ahead of
PureTD's 4-layer net too, by 0.0002 to 0.0003 a decision on both
benchmarks, and by 0.0001 to 0.0002 in checker play where neither
missed. For money and cubeless PureTD's 4-layer nets stay ahead of it,
by 0.0004 to 0.0011.

The money gap is checker play. On the move decisions where neither
side missed, PureTD's 3-layer net less fern's is -0.0004 to -0.0007 on
`bench-mgadam` and -0.0009 to -0.0011 on `bench-money` (+/- 0.0002 to
0.0006), and +0.0001 to +0.0002 on `bench-mc0`. The doubles are level
or fern's (+/- 0.0004 to 0.0008), and the takes are fern's worst decisions on
`bench-money` and `bench-mc0`: 0.0146 and 0.0052 a take against
PureTD's 0.0039 and 0.0008, on 66 and 87 takes (`s2`), -0.0108 +/- 0.0064 and
-0.0043 +/- 0.0023. Whether fern can beat PureTD's 3-layer net at money
is still open.

PureTD's stronger 3-layer money net was not made by TD alone, and fern
already beats the one that was. `small_models/cubeful_money_512_512_256`
(27a728cf) started from `cubeful_money_512_512_256` (799f8c75, export
`cubeful-3l.bin`), PureTD's TD-only net of that shape: sampled TD, then
exact-Bellman (`--oneply`) legs. It was distilled for 150 minutes from an
unpublished 6-layer money net, then trained on by two Bellman TD legs of
12M and 30M episodes at low rates. PureTD published no checkpoint between
the distillation and the TD legs, so the two cannot be told apart; for
its 512,512 money net, the TD legs after distillation gained +1.0
[-1.7, +3.7] mEq a game. Paired at 0-ply, 799f8c75 less 27a728cf, all
decisions (moves where neither missed):

| benchmark | 799f8c75 less 27a728cf | 799f8c75 less fern `s1` / `s2` |
| --------- | ---------------------- | ------------------------------ |
| `puretd-jacoby` | +0.0004 +/- 0.0002 (+0.0004) | +0.0002 / +0.0001 (+/- 0.0003) |
| `bench-mgadam` | +0.0009 +/- 0.0003 (+0.0009) | +0.0003 / +0.0005 (+/- 0.0003) |
| `bench-money` | +0.0007 +/- 0.0004 (+0.0008) | -0.0001 / -0.0003 (+/- 0.0005) |
| `bench-mc0` | +0.0010 +/- 0.0004 (+0.0008) | +0.0011 / +0.0008 (+/- 0.0004) |

In play (`match`, jacoby, seed 21, 10,000 games, luck by PureTD's
4-layer net, `../runs/distil-fg-1p1.13/`), 27a728cf beats 799f8c75 by
+0.0212 +/- 0.0019 a game adjusted (raw +0.057 +/- 0.023), and fern's
`deep256/jac-zijkoi-tgxspds2-d998-x-s2` beats 799f8c75 by +0.0093 +/-
0.0019 (raw +0.008 +/- 0.025). With fern's -0.0106 against 27a728cf
above, the three agree: fern stands a little under halfway from
PureTD's TD-only net to its distilled one. fern's TD-only 512,512,256
is level with or ahead of PureTD's TD-only one on every money benchmark
and ahead of it in play. All of 27a728cf's lead over fern, 0.0003 to
0.0010 a decision and 0.011 a game, is no more than what distillation
and its TD legs bought, 0.0004 to 0.0010 and 0.021. 799f8c75 is the
fair target for 0-ply TD without distillation, and fern has passed it;
27a728cf is the target only if TD alone at this shape can match a
distilled net, which nothing here shows.

**Where the money gap lives.** The move decisions where neither missed,
PureTD's 3-layer net (`27a728cf`) less fern's `s2`, pooled over
`bench-money`, `bench-mgadam`, `bench-mc0` and `puretd-jacoby` (7,138
decisions as met, errors over whole games), split by the position before
the play. The second figure caps each decision's loss at 0.05, so that a
few large misplays do not decide it:

| position | share | PureTD 3L less fern | capped at 0.05 |
| -------- | ----- | ------------------- | -------------- |
| all | 100% | -0.0004 +/- 0.0002 | -0.0002 +/- 0.0001 |
| contact, mover 11+ pips behind, 2+ checkers back | 24% | -0.0009 +/- 0.0004 | -0.0005 +/- 0.0002 |
| other contact | 61% | -0.0003 +/- 0.0003 | -0.0002 +/- 0.0001 |
| no contact | 15% | -0.0000 +/- 0.0001 | -0.0001 +/- 0.0001 |

- The gap is in contact, and most of all where the mover is behind with
  checkers back: holding and back games, where gammons decide. `s1` and
  `s2` at 63.6M games split the same way. At dmp fern's 512,512,256 is
  ahead of PureTD's 3-layer net by the most in just these positions
  (+0.0018 +/- 0.0003 on `bench-dmp512` and `puretd-dmp`), and cubeful and
  cubeless are level there, so it is the gammons, not the positions.
- It is not the cube. Owned less centred is -0.0003 +/- 0.0004 for `s2`
  and +0.0002 +/- 0.0004 for `s1`. The one cell both seeds share is the
  holding position with the opponent owning the cube, where gammons count
  in full against the mover: -0.0049 and -0.0044 +/- 0.0031, on 1.5% of
  the decisions.
- It is not coverage. In 4,000 0-ply self-play games each, fern and
  PureTD reach these positions as often as each other and as the
  benchmarks do (behind with checkers back: 10.7, 11.9 and 1.9% of
  rolls with the cube centred, the mover's and the opponent's, against
  PureTD's 10.7, 12.3 and 2.1%). Both train under Jacoby, with no
  beavers and no cap on the cube.
- It is a few large misplays. On `bench-money` the ten decisions worst
  for fern sum to all of the gap, and one (`4r4DwQDWzJghIA` 31, charged
  0.70 by the rollout, 0.62 when rolled out again with another seed,
  0.044 by gnubg 1.07 2-ply) to a third of it. gnubg 2-ply sides with PureTD
  on 16 to 19 of the 20 worst for fern on every benchmark: they are real
  misplays, though the size of some is that benchmark's rollout net's.
- It is in the values, evenly. Each candidate's 0-ply value against the
  rollout, less the record's mean offset, has an rms error about 0.008
  higher for fern than for PureTD in every class, contact or not.
- It is the distillation. PureTD's TD-only 3-layer net of the same shape
  (`799f8c75`) less fern's `s2` is +0.0003 +/- 0.0002 overall and
  +0.0002 +/- 0.0004 behind with checkers back: fern is level or ahead
  in every class. The distilled `27a728cf` less `799f8c75` is -0.0007
  +/- 0.0002 overall and -0.0011 +/- 0.0004 behind with checkers back.
  What fern lacks is what the 6-layer teacher gave PureTD's net, most of
  it in those positions.
- Training closes it slowly. Over `s2`'s run, from the deepened start
  at 28.2M games to 68.4M, the capped gap went from -0.0010 to -0.0002
  overall and from -0.0015 to -0.0005 behind with checkers back, which
  stood at -0.0006 from 51M games on, through the annealed tail.
- Its targets are no noisier, but its gradient is. In `s2`'s own 0-ply
  self-play (3 seeds of 500,000 trained positions, as `noise` measures),
  behind with checkers back is 15% of them. Its TD error (rms 0.021),
  dice spread of the target (sextet 0.051, sampled 0.240) and the ratio
  of sextet's gradient noise to Bellman's (5.7) match other contact's
  (0.021; 0.053, 0.225; 6.2). Its mean gradient is the largest of any
  class, |G|^2 2.8 times other contact's, and other contact pushes
  slightly against it. Along it, on seeds held out, the critical batch is
  9,500 by Bellman, 68,600 by sextet and 1.2M sampled. At batch 1024,
  sextet needs 6.6 times Bellman's plies along it, against 3.0 along the
  mean gradient of all positions. At the GPU's 3.2 to 3.7 times
  sextet's plies a second, Bellman should move this class 1.8 to 2.1
  times as fast at equal hours while level overall. This is the
  critical-batch model's answer for sgd, not an experiment's.

The per-decision details, the class split and the self-play counts are
in `../runs/money-gap/` (its `README`), and the noise by class in
`../runs/money-noise/`.

At 0-ply, PureTD's 4-layer nets are fern's 512,512 best's equal or
better on every benchmark, though every one was made by a fern net.
Paired decision by decision with fern's best 512,512 net,
`optsplit2/gadam-s1` and `gpurules/`'s, its 4-layer net less fern's is:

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

PureTD's `best_models/` 3-layer nets are behind its 4-layer ones
everywhere. Against fern's best 512,512 nets they are behind on cubeful
but for `bench-c3m`, and on dmp; level on money; and on cubeless ahead
on `bench-cl512` (-0.0005 +/- 0.0002) and level on `bench-cl256`.
gnubg at 0-ply is behind fern's best 512,512 nets on every benchmark,
by 0.0010 to 0.0026 by the losses alone, and its doubles are worse on
every benchmark with a cube but `bench-money`. gnubg at 1-ply is level
with them at 0-ply within two errors (paired, -0.0007 to +0.0002); at
2-ply it is ahead on every benchmark. The benchmarks are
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
footing is +0.0007 to +0.0022, behind on every benchmark; gnubg 1-ply
-0.0013 to -0.0000, a little ahead on most; and gnubg 2-ply -0.0033 to
-0.0011, ahead on all. The other lean, that the candidates and the
rollout are a fern net's, is not measured: that needs benchmarks of
each engine's own.

### In play

The same nets as sides in a game (`match`), each under its own
rules, paired dice, seed 21, every side at 0-ply, fern's points a game
+/- its standard error. These are game results, beside the losses above
and not in place of them. deep256's money, cubeless and dmp nets (fern
910327f, `../runs/deep256/match-fg-06u.sh`): raw over 40,000 games, and
luck-adjusted over 10,000 with PureTD's 4-layer net of the rules as the
reference (`set match reference`; `prob5` for cubeless), the scale of
PureTD's published figures. The 512,512 bests before them are
adjusted so too, for the contrast. gnubg is 1.08.003 in every match
of this section, so its rows compare with one another. The logs before
deep4's do not name it, but every raw 40,000-game row against gnubg
0-ply, here and below, replayed at 1.08.003 on 2026-12-17, gave the
same points and error to the last digit, as did deep256's adjusted
money row (`../runs/gnubg-108-matches/`, fern 1bb9764). 1.07.001, which
chooses otherwise on 94 of `bench-mgadam`'s 2,010 records at 0-ply,
would not have:

| rules | fern's net | opponent | raw | adjusted |
| ----- | ---------- | -------- | --- | -------- |
| money | `deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/68400000.net` | gnubg 0-ply | +0.076 +/- 0.014 | +0.0679 +/- 0.0025 |
| | | PureTD 5-layer `cubeful_money_768_768_256_256_256` | -0.030 +/- 0.013 | -0.0347 +/- 0.0020 |
| | | PureTD 4-layer `cubeful_money` | -0.040 +/- 0.013 | -0.0261 +/- 0.0018 |
| | | PureTD 3-layer `small_models` | -0.004 +/- 0.012 | -0.0106 +/- 0.0018 |
| | `gpurules/mgadam-s2/run/26640000.net`, before | gnubg 0-ply | +0.058 +/- 0.013 | +0.0435 +/- 0.0024 |
| | | PureTD 4-layer `cubeful_money` | -0.060 +/- 0.013 | -0.0433 +/- 0.0021 |
| cubeless | `deep256/cbl-rqqydw-afulmis1-d998-x-s1/run/63190937.net` | gnubg 0-ply | +0.040 +/- 0.006 | +0.0334 +/- 0.0011 |
| | | PureTD 5-layer `cubeless_prob5_768_768_256_256_256` | -0.024 +/- 0.006 | -0.0214 +/- 0.0009 |
| | | PureTD 4-layer `prob5` | -0.007 +/- 0.006 | -0.0141 +/- 0.0009 |
| | | PureTD 4-layer `cubeless_money` | -0.011 +/- 0.006 | -0.0078 +/- 0.0009 |
| | | PureTD 3-layer `small_models` `prob5` | -0.006 +/- 0.006 | -0.0062 +/- 0.0009 |
| | `gpurules/cl-s1/run/29350937.net`, before | gnubg 0-ply | +0.024 +/- 0.006 | +0.0220 +/- 0.0011 |
| | | PureTD 4-layer `prob5` | -0.025 +/- 0.006 | -0.0278 +/- 0.0010 |
| dmp | `deep256/dmp-wgrofl-velcfxs1-d998-x-s2/run/58030609.net` | gnubg 0-ply | +0.041 +/- 0.005 | +0.0369 +/- 0.0010 |
| | | PureTD 4-layer `dmp` | +0.006 +/- 0.004 | +0.0038 +/- 0.0009 |
| | | PureTD 3-layer `dmp` | +0.017 +/- 0.004 | +0.0221 +/- 0.0009 |
| | `gpurules/dmp-s1/run/27070609.net`, before | gnubg 0-ply | +0.026 +/- 0.005 | +0.0279 +/- 0.0011 |
| | | PureTD 4-layer `dmp` | -0.003 +/- 0.004 | -0.0066 +/- 0.0009 |

The third layer gains 0.011 to 0.025 a game against gnubg and 0.010 to
0.017 against PureTD's 4-layer nets, adjusted, under every rules, as
the benchmarks have it. At dmp fern now beats PureTD's 4-layer net,
+0.0038 +/- 0.0009 adjusted, as `bench-dmp512` and `bench-dmp256`
said; cubeless it trails it by 0.008 to 0.014 and PureTD's 3-layer by
0.006; under money it trails the 4-layer by 0.026 and the 3-layer by
0.011, raw level with the 3-layer but adjusted 6 errors behind it, the
checker-play gap the benchmarks show. The same parents deepened to
512,512,512 instead (`jobs/sky/deep3r.sh`) play level with these nets
head to head (+0.0003 to +0.0008 a game adjusted, +/- 0.0008 to 0.0018)
and differ from every row above against gnubg and PureTD's 3 and
4-layer nets by less than
two errors of the difference: 0.5 or less against PureTD, 1.3 for dmp
and 1.7 for cubeless against gnubg (+0.0388 against +0.0369, and
+0.0361 against +0.0334). The raw figures of the 512,512
bests are from fern 8344ac9's matches; the adjusted ones were played with
the deep256 nets'.

PureTD's wide 5-layer nets, its strongest (fern fff4f10,
`../runs/puretd-5lw/match.sh`, the same settings and reference), beat
fern's best by more than its 4-layer nets do: by 0.035 a game adjusted
under money and by 0.021 cubeless, where the 4-layer nets lead by
0.026 and 0.014. Cubeful, without the jacoby it was trained under, the
money 5L is level with fern's best,
`deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net`:
-0.009 +/- 0.013 raw, -0.0041 +/- 0.0027 adjusted (fern's points). As
a check against PureTD's own figures, the 5L against gnubg 0-ply:

| rules | PureTD's net | vs gnubg 0-ply, raw | adjusted | PureTD's own figure |
| ----- | ------------ | ------------------- | -------- | ------------------- |
| money | `cubeful_money_768_768_256_256_256` | +0.106 +/- 0.014 | +0.1062 +/- 0.0026 | +0.1068 [+0.1055, +0.1080] |
| cubeless | `cubeless_prob5_768_768_256_256_256` | +0.063 +/- 0.006 | +0.0566 +/- 0.0011 | +0.0556 [+0.0551, +0.0561] |

Both agree with PureTD's within one error, though PureTD's were played
against gnubg 1.08 over its socket with the former 4-layer net as the
reference, over 200,000 games. Here the 5-layer nets beat gnubg by
0.007 and 0.006 a game more than the 4-layer nets did (+0.0996 and
+0.0510 adjusted, README.md); PureTD reports 0.010 and 0.007.

The bests since, deep4's (2026-12-16, fern e2543e8,
`../runs/deep4-stage1/match.sh`), under the same settings and reference;
raw and adjusted are of the same games:

| rules | fern's net | opponent | games | raw | adjusted |
| ----- | ---------- | -------- | ----- | --- | -------- |
| money | `deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net` | PureTD 4-layer `cubeful_money` | 10,000 | -0.024 +/- 0.025 | -0.0205 +/- 0.0018 |
| | | gnubg 0-ply | 4,000 | +0.141 +/- 0.043 | +0.0795 +/- 0.0038 |
| | | pubeval | 2,000 | +1.392 +/- 0.050 | +1.3863 +/- 0.0235 |
| cubeless | `deep4/cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net` | PureTD 4-layer `prob5` | 10,000 | -0.001 +/- 0.011 | -0.0106 +/- 0.0009 |
| | | gnubg 0-ply | 4,000 | +0.056 +/- 0.020 | +0.0367 +/- 0.0017 |
| | | pubeval | 2,000 | +0.655 +/- 0.028 | +0.6717 +/- 0.0112 |
| dmp | `deep4/dmp-pzppko-wgrofls2-d9988-x-s1/run/84310609.net` | PureTD 4-layer `dmp` | 10,000 | +0.014 +/- 0.009 | +0.0060 +/- 0.0009 |
| | | gnubg 0-ply | 4,000 | +0.058 +/- 0.015 | +0.0412 +/- 0.0017 |
| | | pubeval | 2,000 | +0.455 +/- 0.020 | +0.4759 +/- 0.0076 |

Against PureTD's 4-layer nets each is ahead of where deep256's net stood,
by 0.0056 a game under money, 0.0035 cubeless and 0.0022 at dmp, adjusted,
1.7 to 2.7 errors of the difference: a fifth to a quarter of the gap closed
under money and cubeless. Head to head over 4,000 games, deep4's
512,512,256,256 net less the 512,512,256 one trained as long from the same
parent and seed (`s1`) is +0.0009 +/- 0.0023 adjusted under money, level,
and +0.0025 +/- 0.0011 cubeless, a little over two errors ahead, though on
the cubeless benchmarks it is level or behind.

The cubeful best since, deep4's finished net (2026-12-18, fern 8d4c98a,
`../runs/deep4-stage2/match.sh`), cubeful rules, the same settings, luck
by PureTD's 4-layer `cubeful_money`, played without the jacoby it was
trained under:

| fern's net | opponent | games | raw | adjusted |
| ---------- | -------- | ----- | --- | -------- |
| `deep4/cbf-wceuoo-lzxbaus1-c9988-x-s2/run/130839906.net` | PureTD 4-layer `cubeful_money` | 10,000 | -0.023 +/- 0.026 | +0.0051 +/- 0.0025 |
| | `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net`, the best before | 4,000 | +0.114 +/- 0.037 | +0.0084 +/- 0.0030 |
| | gnubg 0-ply | 4,000 | +0.124 +/- 0.041 | +0.0840 +/- 0.0042 |
| | pubeval | 2,000 | +1.362 +/- 0.052 | +1.3588 +/- 0.0226 |
| `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net` | PureTD 4-layer `cubeful_money` | 10,000 | -0.070 +/- 0.025 | -0.0071 +/- 0.0025 |

Adjusted, the finished net is ahead of PureTD's 4-layer net by 0.0051 a
game, two errors, where deep3's 512,512,512 trails it by 0.0071: 0.0122
better against the same opponent, as the head-to-head 0.0084 +/- 0.0030
says. The raw figures, with errors ten times larger, cannot tell them
apart. The last three matches were played by
`../runs/deep4-stage2/match2.sh`, the rest of `match.sh` after a restart
of the machine stopped it.

All earlier matches, at 40,000 games raw:

| rules | fern's net | vs gnubg 0-ply | vs PureTD 4-layer |
| ----- | ---------- | -------------- | ----------------- |
| money | `gpurules/mgadam-s2/run/26640000.net` | +0.058 +/- 0.013 | -0.060 +/- 0.013 (`cubeful_money`) |
| cubeless | `gpurules/cl-s1/run/29350937.net` | +0.024 +/- 0.006 | -0.025 +/- 0.006 (`prob5`), -0.028 +/- 0.006 (`cubeless_money`) |
| dmp | `gpurules/dmp-s1/run/27070609.net` | +0.026 +/- 0.005 | -0.003 +/- 0.004 (`dmp`) |
| cubeful | `deep3/cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net` | +0.079 +/- 0.013 | -0.024 +/- 0.013 (`cubeful_money`), +0.032 +/- 0.013 (3-layer) |
| cubeful | `optsplit2/gadam-s1/run/35879906.net`, its start | +0.053 +/- 0.013 | -0.041 +/- 0.013 (`cubeful_money`), -0.003 +/- 0.013 (3-layer) |

The 512,512 nets beat gnubg 0-ply under every rules, trailed PureTD's
4-layer nets under money and cubeless, and were level with it at dmp,
as the losses above had it. Cubeful (fern 2c8a693; PureTD's cubeful net is jacoby-
trained, played here without jacoby), the third layer of `deep3` closes
about half the gap to PureTD's 4-layer net and puts fern ahead of its
3-layer one; at 1-ply gnubg is level with it, -0.038 +/- 0.026 over
10,000 games. Every `deep3` arm's nets beat their 512,512 control and
their start in play, as on the benchmarks (`jobs/sky/deep3.sh`).

Where PureTD's lead over the 512,512 nets came from shows in how the
games ended (`match`'s breakdown, the 8344ac9 matches). Cubeless, it is gammons: each side wins about
14,400 single games, but PureTD wins 5,500 gammons to fern's 5,105,
-0.020 of the -0.025. Under money, gammons (-0.029) and singles (-0.025)
both trail, -0.048 of it from games where the cube was turned and only
-0.005 from drops, so it is the play in gammonish, cubed games rather
than the cube calls. At dmp, where a gammon counts as one game, PureTD
wins 2,988 backgammons to fern's 1,178 for nothing. On the cubeful
benchmarks deep3's third hidden layer (`deep3/...dlo-s1`) closes most
of PureTD's lead in checker play where neither missed: -0.0009 to
+0.0001 a move, where its parent `optsplit2/gadam-s1` trailed by 0.0010
to 0.0014.
For money and cubeless depth closes about half of it: PureTD's 4-layer
net less `deep3r`'s 512,512,512 there is -0.0010 on `bench-mgadam`,
-0.0011 to -0.0013 `bench-money`, -0.0012 `bench-mc0`, -0.0007 to
-0.0009 `bench-cl512` and -0.0004 to -0.0006 `bench-cl256` (+/- 0.0002
to 0.0006, both seeds, moves where neither missed), where the 512,512
parents trailed by 0.0017 to 0.0022 (0.0009 on `bench-cl256`).
deep256's 512,512,256 nets close about as much: -0.0011 to -0.0013,
-0.0012 to -0.0014, -0.0008 to -0.0009, -0.0007 to -0.0008 and -0.0005
to -0.0006 on the same five.
It is not that fern's values are off in gammonish positions: on
`bench-cl512`'s 2,024 positions after each move record's best play,
`cl-s1`'s 0-ply equity is as close to the benchmark's rollout as
PureTD `prob5-4l`'s (rms 0.027 to 0.031, mean +0.005 to +0.004), and
against 200 games played out from each it is as close at every share of
gammons; PureTD's five probabilities are also on the mark, within 0.001
of the frequencies played out. So the cubeless gap is in which plays the
values pick, not in their level.

At 0-ply, paired decision by decision on `bench-cube0`, gnubg less
`cube0c/cube0-s1/run/9279906.net` (the benchmark's own) is -0.0009 +/-
0.0007 over all decisions: level on moves (-0.0001 +/- 0.0007), and
ahead on doubles (-0.0040 +/- 0.0022) and takes (-0.0078 +/- 0.0045). On
`bench-ref` gnubg is ahead of `reference/cubeful256-5500000.net`, the
benchmark's own, by -0.0030 +/- 0.0008, nearly all of it doubles. On
the fernbm 1 `bench256` files, which `score` refuses but whose moves
still stand, gnubg at 2-ply loses 0.0015 on cubeless and 0.0022 on dmp.

## Other nets

The other `reference/` nets in the bucket are copies of money256's
first two stages: `dmp256-5600000.net` of `money256/c2/dmp/5600000.net`
and `cubeless256-5600000.net` of `money256/c2/cubeless/5600000.net`.
`cube0c/cube0-s1` and money256's cubeful stage both started from the
cubeless one. The 128-wide
ones, `dmp128`, `cubeless128` and `tpd128`, and money128's nets, are of a
retired encoding and do not load.
