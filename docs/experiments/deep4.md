# deep4: fern at PureTD's 4-layer shape

**Question and design — 2026-12-13.** Does fern, grown to PureTD's
4-layer shape (512,512,256,256) and trained by TD alone, reach or pass
PureTD's 4-layer nets at 0-ply on every rules? And does an exact Bellman
finish, the way PureTD finished its nets, beat a sextet finish of the same
hours?

Before training, fern's best (deep256's 512,512,256) is already ahead
of PureTD 4L on cubeful (bench-gadam 0.0031 against 0.0043) and dmp
(bench-dmp512 0.0016 against 0.0019). It is behind on money (bench-mgadam
0.0032 against 0.0022; paired, PureTD less fern, -0.0009 to -0.0011) and
cubeless (bench-cl512 0.0021 against 0.0015; -0.0006 to -0.0007)
([results](../results.md)). On money the gap is concentrated in contact
positions where the mover is 11 or more pips behind with two or more
back checkers.

**Growing is exact.** `deepen 3 256` adds a relu layer of 256 with
identity weights and zero biases after the last hidden layer, which is
a relu, so the grown net starts with exactly its parent's values. This
was checked on all four parents before launch: `score <bench> <parent>
<grown>` at 0-ply has `differ 0` and `a-b +0.0000 +/- 0.0000` in every
decision class, on bench-gadam (0.0031 both), bench-mgadam (0.0032),
bench-cl512 (0.0021) and bench-dmp512 (0.0016).

**Stage 1, [recipe](../../jobs/sky/deep4.sh).** Each rules' deep256
best is deepened and trained by deep256's recipe unchanged: alpha 5e-5,
adam, batch 1024, 4096 slots, `set gpu learn`, sextet, a new cosine to
0.1 of alpha with fresh moments and no warmup (the
[restart decision](deep3-restart.md)), for 8 hours. One spot g6.4xlarge
(an L4) per run, seeds 1801 and 1802. Two 3L controls train the parent
on, not deepened, by the same recipe, on the two rules where PureTD
leads. They separate the layer's gain from the extra hours and the
restart, since parent and control both restart from a net annealed to
5e-6.

| arm | rules | parent | id |
|---|---|---|---|
| cbf | cubeful | deep256 cbf s1, 77639906 | `lzxbau` |
| jac | jacoby | deep256 jac s2, 68400000 | `wgntlx` |
| cbl | cubeless | deep256 cbl s1, 63190937 | `whmppi` |
| dmp | dmp | deep256 dmp s2, 58030609 | `pzppko` |
| jac3 (3L control) | jacoby | deep256 jac s2 | `yfumjc` |
| cbl3 (3L control) | cubeless | deep256 cbl s1 | `ofnpoe` |

The schedule ends at 90% of the hours (7.2 h). The rates are deep256's
measured 0-ply sextet rate for each rules (README, "Training at n-ply"),
scaled by 512,512,256,256's sextet rate over 512,512,256's from the
`gpu learn` by-shape table (0.84 with the cube, 0.89 without). That
gives 4.93M (cubeful), 5.13M (jacoby), 4.07M (cubeless) and 3.65M (dmp)
games an hour, and 6.11M and 4.57M for the 3L controls. Both estimates
are good to about 10%. The first hour's timeline will tell; if a
schedule ends well short of the hours or the hours end well short of
the schedule, the stage 2 episodes move with it.

**Stage 2, [recipe](../../jobs/sky/deep4f.sh).** It starts from each 4L
arm's s1 final and runs two legs of 4 hours, one Bellman and one
sextet, under the same schedule: alpha 1e-5 (twice the parent's final
rate), a warmup over the first 10% of the leg's games, then a cosine to
1e-6. Both legs use train ply 0 and seeds 1901 and 1902. PureTD's
finishing legs were Bellman at 0-ply with rates of 1.8e-5 to 3e-7 and
1.62e-5 to 2.7e-7. Its Adam steps average 256 positions to fern's 1024
plies, so its rates are not fern's. 1e-5 is low enough that a restart
from an annealed net should cost little (ply256's 4 h at a constant 5e-6
neither gained nor lost), while still decaying, as PureTD's legs did.
Measured on the money net, the behind-with-back-checkers class should
move about twice as fast in an hour under Bellman as under sextet, and
the whole about 0.8-0.9 as fast (../runs/money-noise). Stage 2 is
launched only after stage 1 has ended.

| rules | Bellman finish | sextet finish | parent |
|---|---|---|---|
| cubeful | `uocguf` | `wceuoo` | `lzxbau` s1 |
| jacoby | `tayczg` | `gkebuk` | `wgntlx` s1 |
| cubeless | `ivckup` | `mlfoun` | `whmppi` s1 |
| dmp | `uisqis` | `yhteqz` | `pzppko` s1 |

The Bellman legs end their schedule at 3.6 h of 1.52M (cubeful), 1.61M
(jacoby), 1.20M (cubeless) and 1.08M (dmp) games an hour. That is
deep256's 0-ply Bellman rate times the 4L/3L ratio, 0.85 with the cube
and 0.87 without.

**Judging.** Everything is scored at score ply 0, paired, on every
benchmark of the rules, PureTD's (`puretd-bench/<rules>`) included,
with the take/double split for cubeful and jacoby:

- Stage 1: each 4L arm against its parent and against PureTD 4L of its
  rules (`puretd:../runs/puretd/<rules>-4l.bin`, and `prob5-4l` for
  cubeless), and for jac and cbl against the 3L control at equal hours
  (`tools/sky/score-hours.sh`), by seed. The first 1-3 hours are the
  restart's cost, not the verdict.
- Stage 2: each Bellman leg less its sextet leg, paired by seed at equal
  hours, overall and on the behind-with-back-checkers class of the money
  benchmarks.
- A new best net of a rules gets its `match` against PureTD 4L, gnubg
  0-ply and pubeval, a few thousand games or more, luck-adjusted.

**Budget.** Spot L4 at about $0.57 an hour (ply256's fleet), 8 hours
of job time for each stage 1 run and 4 for each stage 2 run, plus
startup:

| part | runs | L4 hours | spot | on demand ($1.32/h) |
|---|---:|---:|---:|---:|
| stage 1, 4L | 8 | 64 | ~$37 | ~$85 |
| stage 1, 3L controls | 4 | 32 | ~$18 | ~$42 |
| stage 2 | 16 | 64 | ~$37 | ~$85 |
| all | 28 | 160 | ~$92 | ~$211 |

The spot quota runs 8 at once, so stage 1 takes two waves of 8 hours,
with the 4L runs first in RUNS so they lead, and stage 2 takes two waves
of 4. The controls can be launched alone, or left out by naming the 4L
runs on launch.sh's command line.

**Runs.**

| Arm | Run name | Managed job id | S3 prefix | Accelerator | Launched UTC | Est. cost | Ended UTC | Outcome | Games | Training h | Cost | 0-ply loss (benchmark, checkpoint) |
|---|---|---|---|---|---|---|---|---|---:|---:|---:|---:|
| cbf-s1 | `cbf-lzxbau-oscnlrs1-d9988-x-s1` | 1926 | `s3://fern-runs/deep4/cbf-lzxbau-oscnlrs1-d9988-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-13 14:19 | ~$4.6 | 2026-12-13 21:46 | SUCCEEDED | 35,500,000 | 7.22 | ~$4.1 | 0.0032 (bench-gadam, 113139906) |
| jac-s1 | `jac-wgntlx-zijkois2-d9988-x-s1` | 1927 | `s3://fern-runs/deep4/jac-wgntlx-zijkois2-d9988-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-13 14:19 | ~$4.6 | 2026-12-14 05:14 | SUCCEEDED | 36,940,000 | 7.26 | ~$4.2 | 0.0030 (bench-mgadam, 105340000) |
| cbl-s1 | `cbl-whmppi-rqqydws1-d9988-x-s1` | 1928 | `s3://fern-runs/deep4/cbl-whmppi-rqqydws1-d9988-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-13 14:19 | ~$4.6 | 2026-12-13 22:26 | SUCCEEDED | 29,300,000 | 7.60 | ~$4.3 | 0.0019 (bench-cl512, 92490937) |
| dmp-s1 | `dmp-pzppko-wgrofls2-d9988-x-s1` | 1929 | `s3://fern-runs/deep4/dmp-pzppko-wgrofls2-d9988-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-13 14:19 | ~$4.6 | 2026-12-13 21:54 | SUCCEEDED | 26,280,000 | 7.48 | ~$4.3 | 0.0015 (bench-dmp512, 84310609) |
| cbf-s2 | `cbf-lzxbau-oscnlrs1-d9988-x-s2` | 1930 | `s3://fern-runs/deep4/cbf-lzxbau-oscnlrs1-d9988-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-13 14:19 | ~$4.6 | 2026-12-13 21:49 | SUCCEEDED | 35,500,000 | 7.29 | ~$4.2 | 0.0032 (bench-gadam, 113139906) |
| jac-s2 | `jac-wgntlx-zijkois2-d9988-x-s2` | 1931 | `s3://fern-runs/deep4/jac-wgntlx-zijkois2-d9988-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-13 14:19 | ~$4.6 | 2026-12-13 22:05 | SUCCEEDED | 36,940,000 | 7.19 | ~$4.1 | 0.0030 (bench-mgadam, 105340000) |
| cbl-s2 | `cbl-whmppi-rqqydws1-d9988-x-s2` | 1932 | `s3://fern-runs/deep4/cbl-whmppi-rqqydws1-d9988-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-13 14:19 | ~$4.6 | 2026-12-14 05:38 | SUCCEEDED | 29,300,000 | 7.63 | ~$4.4 | 0.0019 (bench-cl512, 92490937) |
| dmp-s2 | `dmp-pzppko-wgrofls2-d9988-x-s2` | 1933 | `s3://fern-runs/deep4/dmp-pzppko-wgrofls2-d9988-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-13 14:19 | ~$4.6 | 2026-12-13 22:40 | SUCCEEDED | 26,280,000 | 7.85 | ~$4.5 | 0.0015 (bench-dmp512, 84310609) |
| jac3-s1 | `jac-yfumjc-zijkois2-c998-x-s1` | 1934 | `s3://fern-runs/deep4/jac-yfumjc-zijkois2-c998-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-13 14:19 | ~$4.6 | 2026-12-13 22:11 | SUCCEEDED | 43,990,000 | 7.34 | ~$4.2 | 0.0030 (bench-mgadam, 112390000) |
| cbl3-s1 | `cbl-ofnpoe-rqqydws1-c998-x-s1` | 1935 | `s3://fern-runs/deep4/cbl-ofnpoe-rqqydws1-c998-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-13 14:19 | ~$4.6 | 2026-12-14 05:13 | SUCCEEDED | 32,900,000 | 7.17 | ~$4.1 | 0.0019 (bench-cl512, 96090937) |
| jac3-s2 | `jac-yfumjc-zijkois2-c998-x-s2` | 1936 | `s3://fern-runs/deep4/jac-yfumjc-zijkois2-c998-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-13 14:19 | ~$4.6 | 2026-12-14 05:23 | SUCCEEDED | 43,990,000 | 7.29 | ~$4.2 | 0.0031 (bench-mgadam, 112390000) |
| cbl3-s2 | `cbl-ofnpoe-rqqydws1-c998-x-s2` | 1937 | `s3://fern-runs/deep4/cbl-ofnpoe-rqqydws1-c998-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-13 14:19 | ~$4.6 | 2026-12-13 21:49 | SUCCEEDED | 32,900,000 | 7.23 | ~$4.1 | 0.0020 (bench-cl512, 96090937) |
| cbfb-s1 | `cbf-uocguf-lzxbaus1-c9988-b-s1` | 1956 | `s3://fern-runs/deep4/cbf-uocguf-lzxbaus1-c9988-b-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 06:55 | SUCCEEDED | 5,500,000 | 3.57 | ~$2.0 | 0.0030 (bench-gadam, 118639906) |
| cbfx-s1 | `cbf-wceuoo-lzxbaus1-c9988-x-s1` | 1957 | `s3://fern-runs/deep4/cbf-wceuoo-lzxbaus1-c9988-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 01:28 | SUCCEEDED | 17,700,000 | 3.60 | ~$2.1 | 0.0030 (bench-gadam, 130839906) |
| jacb-s1 | `jac-tayczg-wgntlxs1-c9988-b-s1` | 1958 | `s3://fern-runs/deep4/jac-tayczg-wgntlxs1-c9988-b-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 14:50 | SUCCEEDED | 5,800,000 | 3.65 | ~$2.1 | 0.0029 (bench-mgadam, 111140000) |
| jacx-s1 | `jac-gkebuk-wgntlxs1-c9988-x-s1` | 1959 | `s3://fern-runs/deep4/jac-gkebuk-wgntlxs1-c9988-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 22:19 | SUCCEEDED | 18,500,000 | 3.61 | ~$2.1 | 0.0030 (bench-mgadam, 123840000) |
| cblb-s1 | `cbl-ivckup-whmppis1-c9988-b-s1` | 1960 | `s3://fern-runs/deep4/cbl-ivckup-whmppis1-c9988-b-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 02:10 | SUCCEEDED | 4,300,000 | 3.62 | ~$2.1 | 0.0019 (bench-cl512, 96790937) |
| cblx-s1 | `cbl-mlfoun-whmppis1-c9988-x-s1` | 1961 | `s3://fern-runs/deep4/cbl-mlfoun-whmppis1-c9988-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 01:52 | SUCCEEDED | 14,700,000 | 3.78 | ~$2.2 | 0.0019 (bench-cl512, 107190937) |
| dmpb-s1 | `dmp-uisqis-pzppkos1-c9988-b-s1` | 1962 | `s3://fern-runs/deep4/dmp-uisqis-pzppkos1-c9988-b-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 10:58 | SUCCEEDED | 3,900,000 | 3.85 | ~$2.2 | 0.0015 (bench-dmp512, 88210609) |
| dmpx-s1 | `dmp-yhteqz-pzppkos1-c9988-x-s1` | 1963 | `s3://fern-runs/deep4/dmp-yhteqz-pzppkos1-c9988-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 05:50 | SUCCEEDED | 13,100,000 | 3.77 | ~$2.2 | 0.0015 (bench-dmp512, 97410609) |
| cbfb-s2 | `cbf-uocguf-lzxbaus1-c9988-b-s2` | 1964 | `s3://fern-runs/deep4/cbf-uocguf-lzxbaus1-c9988-b-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 08:28 | SUCCEEDED | 5,500,000 | 3.58 | ~$2.0 | 0.0030 (bench-gadam, 118639906) |
| cbfx-s2 | `cbf-wceuoo-lzxbaus1-c9988-x-s2` | 1971 | `s3://fern-runs/deep4/cbf-wceuoo-lzxbaus1-c9988-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 22:07 | ~$2.4 | 2026-12-17 14:14 | SUCCEEDED | 17,700,000 | 3.58 | ~$2.0 | 0.0029 (bench-gadam, 130839906) |
| jacb-s2 | `jac-tayczg-wgntlxs1-c9988-b-s2` | 1965 | `s3://fern-runs/deep4/jac-tayczg-wgntlxs1-c9988-b-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 18:06 | SUCCEEDED | 5,800,000 | 3.64 | ~$2.1 | 0.0030 (bench-mgadam, 111140000) |
| jacx-s2 | `jac-gkebuk-wgntlxs1-c9988-x-s2` | 1966 | `s3://fern-runs/deep4/jac-gkebuk-wgntlxs1-c9988-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 12:42 | SUCCEEDED | 18,500,000 | 3.70 | ~$2.1 | 0.0029 (bench-mgadam, 123840000) |
| cblb-s2 | `cbl-ivckup-whmppis1-c9988-b-s2` | 1967 | `s3://fern-runs/deep4/cbl-ivckup-whmppis1-c9988-b-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 19:52 | SUCCEEDED | 4,300,000 | 3.65 | ~$2.1 | 0.0019 (bench-cl512, 96790937) |
| cblx-s2 | `cbl-mlfoun-whmppis1-c9988-x-s2` | 1968 | `s3://fern-runs/deep4/cbl-mlfoun-whmppis1-c9988-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 08:48 | SUCCEEDED | 14,700,000 | 3.92 | ~$2.2 | 0.0019 (bench-cl512, 107190937) |
| dmpb-s2 | `dmp-uisqis-pzppkos1-c9988-b-s2` | 1969 | `s3://fern-runs/deep4/dmp-uisqis-pzppkos1-c9988-b-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 03:09 | SUCCEEDED | 3,900,000 | 3.66 | ~$2.1 | 0.0015 (bench-dmp512, 88210609) |
| dmpx-s2 | `dmp-yhteqz-pzppkos1-c9988-x-s2` | 1970 | `s3://fern-runs/deep4/dmp-yhteqz-pzppkos1-c9988-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 21:48 | ~$2.4 | 2026-12-17 10:29 | SUCCEEDED | 13,100,000 | 3.73 | ~$2.1 | 0.0015 (bench-dmp512, 97410609) |

**Launch, stage 1: 2026-12-13.** Jobs 1926-1937 were submitted from
14:19 to 14:29 UTC from main a0ccf12, on spot g6.4xlarge in us-east-1
or us-east-2. The estimated cost is about $55 (96 L4 hours at about
$0.57). By 14:40 four were running (cbf-s1, dmp-s1, cbf-s2, cbl3-s2).
The rest waited as PENDING: SkyPilot reported no g6.4xlarge spot
capacity in any zone of either region, and they start as capacity
frees. dmp-s1 loaded its parent at 58,030,609 games, deepened it to
512,512,256,256 and trained on the L4 at about 60,000 plies/s.

By 15:27 UTC eight were running, filling the spot quota: all but jac-s1,
cbl-s2, cbl3-s1 and jac3-s2, which wait for the first wave to end, about
22:30 UTC. The first wave's rates, from `timeline.tsv` over 29 to 57
minutes of each run, are within 6% of the design's: cbf 4.91M and 4.89M
games an hour (4.93M), jac 5.24M (5.13M), cbl 3.91M (4.07M), dmp 3.56M and
3.43M (3.65M), jac3 5.97M (6.11M), cbl3 4.55M (4.57M). The schedules
stand.

The second wave started as the first ended. By their `train.log`s, jac-s1
began training at 21:58 UTC, cbl-s2 at 22:00, cbl3-s1 at 22:03 and
jac3-s2 at 22:05, each about seven and a half hours after it was
submitted. All twelve jobs ended SUCCEEDED with no spot recoveries, and
every run wrote its `done` marker. The last, cbl-s2, finished at 05:38 UTC on 2026-12-14.

**Collected, stage 1.** Every run played its whole schedule and stopped
at exactly its last game, after 7.17 to 7.85 training hours of the 8
allowed. Games in the table are those trained here, not counting the
parent's. The four 4L s1 finals are 113139906 (cbf), 105340000 (jac),
92490937 (cbl) and 84310609 (dmp), the nets stage 2 names as its
parents, so its recipe stands as written.
The runs were copied to `../runs/deep4/` on 2026-12-16: 4,232 files,
8.98 GB, the count and bytes S3 lists, and a second sync found nothing to
copy. Each run has its `done` marker and a `timeline.tsv` row for every
checkpoint, the last at its final net.
The cost is each job's duration at $0.57 an hour, the rate the budget
assumed, not a bill: 88.8 job hours in all, about $51 against the $55
planned.

**Launch, stage 2: 2026-12-16.** Jobs 1956-1971 were submitted from
21:48 to 22:07 UTC from main e2543e8, on spot g6.4xlarge, after a dry
run named all sixteen cleanly. The four parents are the stage 1 finals
above, at their episodes, so the recipe ran as written. The estimated
cost is about $37 (64 L4 hours at about $0.57). The SkyPilot API server
refused connections for a moment at about 21:57, and cbfx-s2 was not
submitted; it was launched alone at 22:07 as job 1971, which is why its
id is out of order. At 22:08 two were running, six starting and eight
pending, on a spot quota of 8 shared with another experiment's jobs, so
the legs run in two or three waves of 4 hours.

Spot capacity was short, and the legs started one by one over 21 hours
rather than in waves. Training began (the first line of each
`train.log`, UTC) on 12-16 at 21:52 cbfx-s1, 22:06 cblx-s1, 22:33
cblb-s1 and 23:29 dmpb-s2; on 12-17 at 02:04 dmpx-s1, 03:21 cbfb-s1,
04:53 cbfb-s2 and cblx-s2, 06:45 dmpx-s2, 07:07 dmpb-s1, 09:00 jacx-s2,
10:40 cbfx-s2, 11:11 jacb-s1, 14:28 jacb-s2, 16:13 cblb-s2 and 18:43
jacx-s1. The last `done` marker was written at 22:20 on 12-17. All
sixteen jobs ended `SUCCEEDED` with no spot recovery, each in 3 h 35 min
to 3 h 56 min of job time. Every leg's games an hour over its first
hour of training (`timeline.tsv`) were within 7% of the rates
`deep4f.sh` assumes, so the schedules stood as written.

**Collected, stage 2.** Every leg played its whole schedule and stopped
at exactly its last game, after 3.57 to 3.92 training hours of the 4
allowed: the Bellman legs 5.5M (cubeful), 5.8M (jacoby), 4.3M
(cubeless) and 3.9M (dmp) games past their parent, the sextet legs
17.7M, 18.5M, 14.7M and 13.1M. Both legs of a rules and seed are within
0.3 h of each other at their finals, so the finals are near equal hours.
The finals are 118639906 and 130839906 (cubeful, Bellman and sextet),
111140000 and 123840000 (jacoby), 96790937 and 107190937 (cubeless),
88210609 and 97410609 (dmp).
The runs were copied to `../runs/deep4/` on 2026-12-17: 2,760 files and
6.03 GB for stage 2, 6,992 files and 15.01 GB with stage 1's, the count
and bytes S3 lists, and a second sync found nothing to copy. Each leg
has its `done` marker and a `timeline.tsv` row for every checkpoint but
one: cbfb-s1's 118629906 was written 24 seconds before its final, and
the timeline, sampled every 30 seconds, records only the newer. The cost
is each job's duration at $0.57 an hour, not a bill: 59.2 job hours,
about $34 against the $37 planned.

**Results, stage 1 — 2026-12-16.** Every final at 0-ply, paired, by
`../runs/deep4-stage1/score.py` (fern e2543e8; 436 scores; its `finals.tsv`,
`hours.tsv` and `tables.txt` hold every split). Negative is better for the
first net named; figures are `s1` / `s2`, with the larger error. 4L
less control pairs the same seed. All runs had ended their schedules, at 7.2 to 7.9
training hours, so the finals are within half an hour of equal hours.

| rules | benchmark | 4L loss | 4L less parent | 4L less 3L control | 3L control less parent |
|---|---|---|---|---|---|
| cubeful | `bench-gadam` | 0.0032 / 0.0032 | +0.0001 / +0.0001 (0.0002) | | |
| cubeful | `bench-ref` | 0.0060 / 0.0060 | -0.0005 / -0.0005 (0.0002) | | |
| cubeful | `bench-cube0` | 0.0052 / 0.0054 | -0.0002 / -0.0000 (0.0002) | | |
| cubeful | `bench-c3m` | 0.0052 / 0.0050 | +0.0002 / -0.0000 (0.0003) | | |
| cubeful | `puretd-cubeful` | 0.0029 / 0.0030 | -0.0003 / -0.0002 (0.0002) | | |
| jacoby | `bench-mgadam` | 0.0030 / 0.0030 | -0.0001 / -0.0002 (0.0002) | -0.0000 / -0.0001 (0.0001) | -0.0001 / -0.0001 (0.0002) |
| jacoby | `bench-money` | 0.0077 / 0.0078 | -0.0007 / -0.0007 (0.0003) | -0.0005 / -0.0003 (0.0003) | -0.0003 / -0.0003 (0.0003) |
| jacoby | `bench-mc0` | 0.0048 / 0.0049 | -0.0000 / +0.0000 (0.0003) | +0.0003 / -0.0000 (0.0002) | -0.0004 / +0.0001 (0.0002) |
| jacoby | `puretd-jacoby` | 0.0025 / 0.0026 | -0.0004 / -0.0003 (0.0002) | -0.0004 / -0.0001 (0.0002) | -0.0000 / -0.0002 (0.0001) |
| cubeless | `bench-cl512` | 0.0019 / 0.0019 | -0.0002 / -0.0002 (0.0001) | +0.0000 / -0.0001 (0.0001) | -0.0002 / -0.0001 (0.0001) |
| cubeless | `bench-cl256` | 0.0029 / 0.0029 | -0.0000 / -0.0001 (0.0002) | +0.0001 / +0.0000 (0.0001) | -0.0001 / -0.0001 (0.0002) |
| cubeless | `puretd-cubeless` | 0.0023 / 0.0021 | +0.0001 / -0.0001 (0.0001) | +0.0002 / -0.0000 (0.0001) | -0.0002 / -0.0000 (0.0001) |
| dmp | `bench-dmp512` | 0.0015 / 0.0015 | -0.0001 / -0.0001 (0.0001) | | |
| dmp | `bench-dmp256` | 0.0025 / 0.0025 | -0.0004 / -0.0004 (0.0002) | | |
| dmp | `puretd-dmp` | 0.0019 / 0.0019 | -0.0003 / -0.0002 (0.0001) | | |

- **The fourth layer is not shown to gain anything.** Cubeless, the 4L nets
  are level with the 3L controls. Under jacoby they are level on
  `bench-mgadam` and lean ahead on `bench-money` and `puretd-jacoby`, by about
  two errors at most and less on `s2` than on `s1`; on `bench-mc0` `s1`
  leans the other way, by 0.0003.
- **The gain over the parents is small:** clear at dmp on two of three
  benchmarks, and on some of the other rules' too. Cubeful, the 4L nets are
  level on `bench-gadam` with the listed best, deep3's 512,512,512
  (+0.0002 / +0.0002 +/- 0.0002), so that one stays listed.
- **The cube split is mixed.** The doubles lose 0.0003 to 0.0010 more than
  the parent's on `bench-gadam`, `bench-mgadam` and `bench-money`, and no
  more on PureTD's. The takes are too few to tell: one or two decisions move
  them.
- **Behind with two or more checkers back,** the jacoby class with the
  largest gap, 4L less parent is -0.0001 to -0.0013 on the four benchmarks
  and 4L less control -0.0006 to +0.0004 (+/- 0.0003 to 0.0006): the hours
  moved it, not the layer. PureTD 4L less fern's 4L there is still -0.0011 to
  -0.0029 (+/- 0.0004 to 0.0013).
- **By the hour** (4L less parent, the mean over benchmarks), the restart
  costs 0.0001 to 0.0004 in the first hour. The nets pass their parent
  for good between hours 2 and 7, most of them as the rate falls. 4L less
  control shows no trend in the hours on either rules.

In play (`../runs/deep4-stage1/match.sh`, 0-ply, seed 21, luck-adjusted by
PureTD 4L), the 4L net less its 3L control, both `s1`, is +0.0009 +/- 0.0023
a game under jacoby and +0.0025 +/- 0.0011 cubeless, over 4,000 games each:
at most a small gain from the layer, on one seed. Against PureTD 4L over
10,000 games, `dmp-s1` is +0.0060 +/- 0.0009, `jac-s1` -0.0205 +/- 0.0018
and `cbl3-s1`, the cubeless net listed as best, -0.0106 +/- 0.0009; their
parents had +0.0038, -0.0261 and -0.0141.

On the benchmarks, against PureTD 4L, fern's 4L is ahead at dmp on every benchmark, level
cubeful on fern's four and behind on `puretd-cubeful`, and behind under
jacoby and cubeless by up to 0.0011. The table and the matches are in the
[catalogue](../results.md) ("Against gnubg and PureTD").

**Results, stage 2 — 2026-12-17.** Every leg's final at 0-ply, paired, by
`../runs/deep4-stage2/score.py` (fern 8d4c98a; 498 scores; its `finals.tsv`,
`hours.tsv` and `tables.txt` hold every split). Negative is better for the
first net named; figures are `s1` / `s2`, the stage 2 seeds, with the
larger error. Both legs of a rules start from the same stage 1 `s1` final,
the parent here, and end within 0.3 training hours of each other, so their
finals are at equal hours. Bellman less sextet pairs the same seed;
"behind" is the moves, where neither missed, of the mover 11 or more pips
behind with two or more checkers back.

| rules | benchmark | Bellman less sextet | behind, 2+ back | Bellman less parent | sextet less parent |
|---|---|---|---|---|---|
| cubeful | `bench-gadam` | -0.0001 / +0.0001 (0.0001) | -0.0000 / +0.0000 (0.0002) | -0.0002 / -0.0002 (0.0001) | -0.0001 / -0.0003 (0.0001) |
| cubeful | `bench-ref` | -0.0000 / -0.0001 (0.0001) | +0.0001 / -0.0003 (0.0004) | -0.0000 / -0.0001 (0.0001) | -0.0000 / +0.0000 (0.0001) |
| cubeful | `bench-cube0` | +0.0000 / -0.0001 (0.0001) | +0.0001 / -0.0001 (0.0002) | -0.0002 / -0.0001 (0.0001) | -0.0002 / -0.0000 (0.0002) |
| cubeful | `bench-c3m` | -0.0000 / -0.0001 (0.0001) | -0.0001 / -0.0002 (0.0002) | -0.0001 / -0.0002 (0.0002) | -0.0001 / -0.0001 (0.0002) |
| cubeful | `puretd-cubeful` | +0.0000 / +0.0001 (0.0001) | -0.0000 / -0.0000 (0.0002) | +0.0000 / +0.0001 (0.0001) | +0.0000 / -0.0000 (0.0001) |
| jacoby | `bench-mgadam` | -0.0001 / +0.0001 (0.0001) | -0.0001 / +0.0002 (0.0002) | -0.0001 / -0.0000 (0.0001) | -0.0000 / -0.0001 (0.0001) |
| jacoby | `bench-money` | -0.0001 / +0.0000 (0.0002) | -0.0002 / +0.0000 (0.0002) | +0.0001 / +0.0002 (0.0002) | +0.0002 / +0.0002 (0.0002) |
| jacoby | `bench-mc0` | +0.0001 / +0.0001 (0.0001) | -0.0000 / -0.0001 (0.0002) | -0.0001 / -0.0001 (0.0001) | -0.0001 / -0.0002 (0.0002) |
| jacoby | `puretd-jacoby` | +0.0000 / -0.0002 (0.0001) | -0.0000 / -0.0004 (0.0002) | +0.0001 / +0.0000 (0.0001) | +0.0000 / +0.0002 (0.0001) |
| cubeless | `bench-cl512` | +0.0000 / -0.0000 (0.0000) | +0.0001 / -0.0000 (0.0000) | -0.0000 / -0.0000 (0.0000) | -0.0000 / +0.0000 (0.0000) |
| cubeless | `bench-cl256` | +0.0000 / -0.0000 (0.0000) | -0.0000 / -0.0000 (0.0001) | -0.0001 / -0.0000 (0.0001) | -0.0001 / -0.0000 (0.0001) |
| cubeless | `puretd-cubeless` | +0.0000 / +0.0000 (0.0000) | +0.0000 / +0.0000 (0.0001) | -0.0001 / -0.0001 (0.0001) | -0.0001 / -0.0001 (0.0001) |
| dmp | `bench-dmp512` | +0.0000 / +0.0000 (0.0001) | -0.0001 / -0.0001 (0.0001) | -0.0000 / -0.0000 (0.0001) | -0.0000 / -0.0000 (0.0001) |
| dmp | `bench-dmp256` | +0.0001 / -0.0000 (0.0000) | +0.0000 / +0.0000 (0.0001) | +0.0000 / -0.0000 (0.0001) | -0.0000 / -0.0000 (0.0001) |
| dmp | `puretd-dmp` | +0.0001 / +0.0000 (0.0001) | +0.0000 / +0.0000 (0.0002) | +0.0000 / -0.0000 (0.0001) | -0.0001 / -0.0001 (0.0001) |

- **The Bellman finish is level with the sextet finish of the same
  hours,** on every benchmark of every rules: -0.0002 to +0.0001 over all
  decisions, each within two errors and most within one, with no sign
  that holds across both seeds. It played 3.9M to 5.8M games to the
  sextet's 13.1M to 18.5M. On the behind-with-back-checkers moves, where
  the money-noise measurement had it learning about twice as fast an
  hour, it is -0.0004 to +0.0002 (+/- 0.0002), the -0.0004 on one seed of
  `puretd-jacoby` alone, and level on the three money benchmarks of fern's.
  By the hour (`hours.tsv`, the mean over benchmarks and both seeds at
  training hours 1, 2 and 3), Bellman less sextet is -0.00015 to +0.00007,
  with no trend.
- **Neither leg gains much on its parent.** Cubeful, both are ahead by
  0.0000 to 0.0003 on `bench-gadam`, `bench-cube0` and `bench-c3m`, and
  level on `bench-ref` and `puretd-cubeful`. Cubeless and dmp they are
  level, -0.0001 to +0.0000. Under jacoby they are level on `bench-mgadam` and
  `bench-mc0`, and lose 0.0001 to 0.0002 on `bench-money`, the benchmark
  where stage 1 had gained most, and up to 0.0002 on `puretd-jacoby`.
- **Against the bests listed before stage 2,** the jacoby legs do not pass
  their parent, and the cubeless legs with the 3L control
  (`deep4/cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net`) on fern's two
  benchmarks and 0.0002 behind it on `puretd-cubeless` (+/- 0.0001); dmp's
  are level. Cubeful, every leg is level with deep3's 512,512,512 on
  `bench-gadam` (-0.0001 to +0.0000, +/- 0.0002), the benchmark that
  judges the rules, and ahead of it on `bench-ref` (-0.0004 / -0.0005, +/-
  0.0002), `puretd-cubeful` (-0.0003 / -0.0004, +/- 0.0001) and
  `bench-cube0` (-0.0002 to -0.0004, +/- 0.0003), level on `bench-c3m`.
  Its doubles lose 0.0008 to 0.0010 more a double on `bench-gadam` (+/-
  0.0005),
  where deep3's are its strength, and 0.0007 to 0.0012 less on
  `bench-cube0`.
- **PureTD 4L less the legs** is as it was for stage 1: cubeful level on
  fern's four benchmarks and -0.0009 / -0.0010 on `puretd-cubeful`; jacoby
  -0.0002 to -0.0011; cubeless -0.0003 to -0.0009; dmp +0.0002 to +0.0006,
  fern ahead.

In play (`../runs/deep4-stage2/match.sh` and `match2.sh`, 0-ply, cubeful
rules, seed 21, luck-adjusted by PureTD 4L `cubeful_money`), the cubeful
sextet leg `s2`, `cbf-wceuoo-lzxbaus1-c9988-x-s2/run/130839906.net`, beats
deep3's 512,512,512 head to head by +0.0084 +/- 0.0030 a game over 4,000
games, and PureTD 4L by +0.0051 +/- 0.0025 over 10,000, where deep3 trails
PureTD 4L by -0.0071 +/- 0.0025. Against gnubg 0-ply it is +0.0840 +/-
0.0042 (4,000 games) and against pubeval +1.3588 +/- 0.0226 (2,000). It is
listed as cubeful's best, the only leg below 0.0030 on `bench-gadam`; the
other three are within 0.0002 of it on every benchmark. No other rules has
a new best: the jacoby, cubeless and dmp legs are level with or behind the
nets listed before.

**Verdict — 2026-12-18.** A fourth layer does not put fern level with
PureTD's 4L on every rules, and neither does a Bellman finish. PureTD 4L
less fern's best of each rules after deep4, at 0-ply, all decisions (fern
ahead where positive), and in play, fern's side, luck-adjusted:

| rules | fern's best | fern's benchmarks | PureTD's benchmark | in play |
|---|---|---|---|---|
| dmp | 4L `s1` | +0.0003, +0.0005 (0.0001) | +0.0002 (0.0002) | +0.0060 +/- 0.0009 |
| cubeful | 4L, sextet finish `s2` | +0.0014 (0.0010), +0.0001 to +0.0004 (0.0005) | -0.0009 (0.0003) | +0.0051 +/- 0.0025 |
| jacoby | 4L `s1` | -0.0008, -0.0001, -0.0010 (0.0002 to 0.0006) | -0.0009 (0.0002) | -0.0205 +/- 0.0018 |
| cubeless | 3L control `s1` | -0.0004, -0.0003 (0.0002) | -0.0007 (0.0002) | -0.0106 +/- 0.0009 |

- **Dmp: yes, but it was already.** fern was ahead of PureTD 4L at dmp
  before deep4 (+0.0038 a game in play) and stays ahead, by a little more.
- **Cubeful: half.** The sextet-finished 4L net is ahead of PureTD 4L in
  play and level with it or ahead on fern's four benchmarks, but still
  0.0009 behind on PureTD's own. It is fern's best cubeful net, ahead of deep3's
  512,512,512 head to head (+0.0084 +/- 0.0030) and on three benchmarks
  of five, level on the other two.
- **Money and cubeless: no.** fern is behind on every benchmark but
  `bench-money`, where it is level, and in play, by a fifth to a quarter
  less than its parents were (-0.0261 and -0.0141 before).
- **The layer bought little or nothing over the hours.** Paired with 3L controls
  trained the same 7 hours by the same recipe and seed, the 4L nets are
  level on every benchmark (jacoby -0.0005 to +0.0003, cubeless -0.0001
  to +0.0002, +/- 0.0001 to 0.0003), with no trend over the hours, and
  in play +0.0009 +/- 0.0023 (jacoby) and +0.0025 +/- 0.0011 (cubeless),
  one seed, the one hint of a gain. What deep4 gained on its parents came from the restart and the
  hours, which the controls got too: cubeless's best is the 3L control.
  Cubeful and dmp had no control, so their gain is not shown to be the
  layer's either.
- **The Bellman finish is level with the sextet finish** at equal hours on
  every benchmark of every rules (-0.0002 to +0.0001), on the
  behind-with-back-checkers moves (-0.0004 to +0.0002, +/- 0.0002) and at
  every hour, while playing about a third of the games. The predicted
  gain there, about twice the progress an hour on that class, is not
  seen under adam at batch 1024 with a decaying rate, as it was not at a
  constant one ([backup1024](backup1024.md)). PureTD's Bellman finishing
  legs do not explain its lead. Neither finish gained more than 0.0003
  on its parent on any benchmark: at these rates the 4L nets are near
  their limit after 7 hours.
- **Cost:** about $85 of spot L4 time, 148 job hours, against $92
  planned: $51 for stage 1 and $34 for stage 2.

Acted on: the bests in the [catalogue](../results.md) are deep4's (money
`jac-wgntlx` `s1`, cubeless the 3L control `cbl-ofnpoe` `s1`, dmp
`dmp-pzppko` `s1`, cubeful the sextet leg `cbf-wceuoo` `s2`), with their
gnubg, PureTD and pubeval rows. Left open: what part of PureTD's recipe,
if not depth or its Bellman finish, makes its money and cubeless lead,
which is largest where the mover is behind with checkers back; and new
benchmarks rolled out by these bests, since the best of each rules is
still one rolled out by a 512,512 net.
