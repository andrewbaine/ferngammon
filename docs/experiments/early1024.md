# Sampled early in a run, at batch 1024

## Design, 2026-12-18

Early in a run, at equal L4 training hours, does training by sampled
for the first hours and then by sextet beat sextet throughout, at 0-ply,
by the GPU recipe at batch 1024?

[backup1024](backup1024.md) answered this late in a run: from a mature
money net, sampled fell behind sextet. The [noise
model](../batching-plan.md) says early training is different. While a
net is learning fast its gradient's noise scale is small, 16 to 500 on
the 256,256 lines. Batch 1024 is then past every backup's critical
batch, and the cheapest backup per ply wins. That is sampled, which
makes 5.5 times sextet's plies a second at 512,512 without the cube
(README, "The GPU"). The model's crossover comes where

    1024 + B_sampled  =  r (1024 + B_sextet)

with B the noise scale `tr Σ / |G|²` under each backup and r the ratio
of plies a second. With the 256,256 dmp and cubeless lines' noise scales
(batching-plan, Phase 0) and r of 5.5, it falls between their
checkpoints at 1M and 5.5M games. On the GPU that is minutes, not
hours. This experiment measures where the crossover falls, and whether
a lead won before it lasts to the end of the recipe.

**Why cubeless, from random weights.** Under the cube, a net from random
weights falls into the drop attractor at once. A local run at 512,512
(adam 1e-4, batch 1024, 256 slots, sampled, seed 2101, main 67a04f2)
dropped 95% of doubles at 1,000 games, 99% at 20,000 and 100% from
40,000 on. Its td fell from 0.29 to 0.0010 at 80,000 games and to 0
from 160,000. Its play against random stopped at 72.5% from 100,000.
Every game ended at the first double, so it learned nothing but the
opening's cube. Cubeful, run to 100,000 games, gave the same figures:
with every double dropped, the Jacoby rule never acts. Every line here
began without the cube, and a fresh line would have to as well. Under
cubeless the same settings train soundly: at 20,000 games the net beat
random in every game, with td at 0.196.
`noise 20000` (seed 11) on that net gives a noise scale of 707 under
Bellman, 763 under sextet and 1,914 under sampled. In the model, that
puts sampled at the same loss in 0.30 of sextet's time.

**Why two stages.** The recipe's cosine runs over a run's games, not
its hours. An arm that plays sampled, at five times the games an hour,
and then sextet would get through its schedule faster in time than the
sextet control. It would then train most of its hours at a lower rate,
and backup and rate would be confounded. So stage 1 holds the rate
constant and finds the crossover. Stage 2 continues both arms by sextet
under one cosine, so that only the backup of the first hours differs.

### Stage 1: the early trajectories

[Launch file](../../jobs/sky/early1024.sh). Each seed trains a 512,512
relu tesauro net from random weights (`set init` 0.1), cubeless, by the
recipe: adam, batch 1024, 4096 slots, `set gpu learn`, train ply 0, 16
threads. The rate is the recipe's peak, a constant alpha of 1e-4, for
2 L4 hours on spot g6.4xlarge. HALVINGS is 0: a run that diverges is
recorded as such, which would itself answer for that backup at that rate.

| Arm | Registry id | Backup | Checkpoint every |
| --- | --- | --- | ---: |
| Sampled | `obtlhw` | sampled | 200,000 games |
| Sextet (control) | `efqbtf` | sextet | 40,000 games |

Seeds 2101 to 2103 give both arms of a seed the same starting weights
and the same first dice. The checkpoints come about every 30 seconds in
either arm, so the first minutes can be seen. Where a checkpoint falls
does not change how a run trains (README, "Optimizers and the rest").
That is about 240 checkpoints a run, 1.47 MB each, about 2.1 GB in all.

**Cost.** 6 runs of 2 training hours is 12 L4 hours, about 12.4 job
hours with setup. At $0.89 to $0.99 an hour for a spot g6.4xlarge in
us-east-1 and us-east-2 (backup1024's launch), that is $11 to $12,
before recoveries.

**Measure.** Everything is at `set score ply 0`, all decisions. The
benchmarks are `bench-cl512` (primary), `bench-cl256` and
`puretd-cubeless`. None is of this line, so none favours either arm.

- Score each run at grid times: every minute to 15 minutes, then every
  5 minutes to 2 hours. At each grid time take the three newest
  checkpoints at or below it, by `timeline.tsv`'s training seconds.
- At each grid time and on each benchmark, take each seed's paired
  difference, sampled less sextet, averaged over the three checkpoints,
  newest with newest. Report the mean over seeds, its 95% Student's t
  interval (2 degrees of freedom) and the benchmark's paired error.
- Report each arm's games and plies a second over the run, and r, the
  ratio of the two.
- Run `noise 50000` (seed 11) on sampled-s1's and sextet-s1's
  checkpoints at about 1, 2, 5, 10, 20, 40, 80 and 120 minutes. That
  takes under a minute or two each on 8 threads. Put the crossover the
  model predicts, from these noise scales and the measured r, beside the
  crossover the scores show.

`tools/sky/score-hours.sh -s <step> -k 3 -b efqbtf early1024 <bench>`
gives the trajectory. The contrast at each grid time needs per-seed
pairing at that time, as backup1024's `score.py` and `analyse.py` did
(`../runs/backup1024-measure/`).

**t\* and the gate for stage 2.** t\* is the grid time at which
sampled's mean lead over sextet on `bench-cl512` is largest. There the
two trajectories run parallel, which is where the model says to switch.
If sampled still leads more at 2 hours than at any earlier time, t\* is
2 hours. Stage 2 is launched only if, at t\*, sampled's lead on
`bench-cl512` has a 95% interval that excludes 0, and the lead has the
same sign on `bench-cl256` and `puretd-cubeless`. Otherwise the answer
is no: sampled does not lead even early, and the verdict is written from
stage 1 alone.

### Stage 2: does the lead last?

Designed in full, with its registry rows and launch file, once t\* is
known. The pieces fixed now:

- For each seed k, two runs go on from stage 1: one from sampled-sk's
  newest checkpoint at or below t\*, the switch arm, and one from
  sextet-sk's, the control. Both train by sextet under the recipe: the
  same settings, and a cosine from alpha 1e-4 to a tenth of it. Their
  rate profiles in time are then the same.
- The budget is 4 L4 hours in all, the recipe's, so each continuation
  trains for 4 − t\* hours. Each ends its schedule at 90% of those hours,
  at the sextet rate stage 1 measured near t\*. A loaded net keeps its
  games, and `set episodes` is the games a run trains to. So each run's
  episodes are its parent's games plus the same continuation games, and
  they differ by arm (ARM_EPISODES).
- Both runs of a seed share the seed 2200 + k, so they throw the same
  first dice. Both start fresh: new optimizer moments and new games in
  every slot. That is a restart the recipe does not have, but it is the
  same in both arms.
- `launch.sh` takes one parent, an id and seed, for each arm. So each
  arm and seed gets its own id, six in all, in this experiment. A dry
  run of such a file with made-up ids passed `launch.sh`'s registry
  checks on 2026-12-18. `contrast.sh` cannot pair arms named so, so the
  measure pairs them itself.
- Hours are t\* plus the continuation's own `timeline.tsv` hours. The two
  parents' checkpoints are at most one interval, about 30 seconds,
  apart; their exact training seconds are added to each run's hours.

**Cost.** Six runs of 4 − t\* hours. At t\* of half an hour that is 21
L4 hours, about $20; the most it can be is 24 hours, about $23. Both
stages together come to about $26 to $35.

**Measure.** The same benchmarks, at 0-ply. At the last training time
common to all six runs, take each seed's paired difference, switch less
control, over the three newest checkpoints, and over the last hour's
checkpoints as the steadier figure. Report the mean over seeds with its
95% t interval (2 degrees of freedom) and the benchmark error.

**What a verdict covers.** The verdict covers a fresh cubeless line at
512,512 under the recipe. Every net of note here is grown from an older
one or carried over to new rules, so it is never early in this sense.
A yes would bear on any line trained from scratch, such as a new shape
that is not grown, and would also confirm the noise model at its early
end. A no would close the model's last open prediction on the backup.

## Runs

| Arm | Run name | Managed job id | S3 prefix | Accelerator | Launched UTC | Est. cost | Ended UTC | Outcome | Games | Training h | Cost | 0-ply loss (benchmark, checkpoint) |
|---|---|---|---|---|---|---|---|---|---:|---:|---:|---:|
| sampled-s1 | `cbl-obtlhw-root-n99-s-s1` | 2039 | `s3://fern-runs/early1024/cbl-obtlhw-root-n99-s-s1/` | L4 (g6.4xlarge, spot) | 2026-12-18 21:36 | ~$2 |  | running |  |  |  |  |
| sextet-s1 | `cbl-efqbtf-root-n99-x-s1` | 2040 | `s3://fern-runs/early1024/cbl-efqbtf-root-n99-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-18 21:37 | ~$2 |  | running |  |  |  |  |
| sampled-s2 | `cbl-obtlhw-root-n99-s-s2` | 2041 | `s3://fern-runs/early1024/cbl-obtlhw-root-n99-s-s2/` | L4 (g6.4xlarge, spot) | 2026-12-18 21:38 | ~$2 |  | running |  |  |  |  |
| sextet-s2 | `cbl-efqbtf-root-n99-x-s2` | 2042 | `s3://fern-runs/early1024/cbl-efqbtf-root-n99-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-18 21:39 | ~$2 |  | running |  |  |  |  |
| sampled-s3 | `cbl-obtlhw-root-n99-s-s3` | 2043 | `s3://fern-runs/early1024/cbl-obtlhw-root-n99-s-s3/` | L4 (g6.4xlarge, spot) | 2026-12-18 21:39 | ~$2 |  | running |  |  |  |  |
| sextet-s3 | `cbl-efqbtf-root-n99-x-s3` | 2044 | `s3://fern-runs/early1024/cbl-efqbtf-root-n99-x-s3/` | L4 (g6.4xlarge, spot) | 2026-12-18 21:40 | ~$2 |  | running |  |  |  |  |
