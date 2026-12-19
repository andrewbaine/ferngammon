# dmp4cbl: a DMP trunk for cubeless 4L

## Design — 2026-12-19

Does starting cubeless training from fern's DMP 4-layer trunk improve its
cubeless line at equal training hours?  PureTD's cubeless trunk begins from
its DMP ladder; fern's cubeless line does not.  The remaining cubeless gap is
not explained by training volume, so this tests the curriculum difference.

The [recipe](../../jobs/sky/dmp4cbl.sh) compares two
512,512,256,256 tesauro/relu nets.  Both use sextet, Adam, batch 1024, 4096
slots, GPU learning, alpha 5e-5, a 4,395,600-game warmup, then cosine to 0.1
over twelve L4 training hours.  Their schedules end at 10.8 hours, using the
4.07M games/hour cubeless 4L rate.  A DMP net is allowed to start a cubeless
run; the fresh moments and warmup are specifically to adapt its win equity to
cubeless equity.

| Arm | Registry id | Parent | Starting checkpoint | Continuation rules | Episodes |
| --- | --- | --- | --- | --- | ---: |
| DMP trunk | `mewhup` | deep4 DMP s1 | 84,310,609 | cubeless | 128,266,609 |
| Cubeless 4L control | `taznob` | deep4 cubeless 4L s1 | 92,490,937 | cubeless | 136,446,937 |

Both arms are 4L.  Using fern's listed cubeless best as the only control would
compare a DMP 4L net with a cubeless 3L net, confounding the trunk with depth.
The 3L best (`deep4/cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net`) is
instead an external line that either final arm must pass.  Each arm runs twice,
with seeds 2401 and 2402 shared across the arms.  The source checkpoints are
both s1: they are the selected DMP and 4L cubeless parents, while the fresh
training seeds supply the paired replication.

**Cost.** Four twelve-hour spot g6.4xlarge runs are $27.36 at $0.57 per L4
hour, leaving $2.64 for setup or spot recovery under the $30 session budget.
The launch bead must re-estimate from the current rate and obtain approval if
the total would exceed that budget.

## Runs

| Arm | Run name | Managed job id | S3 prefix | Accelerator | Launched UTC | Est. cost | Ended UTC | Outcome | Games | Training h | Cost | 0-ply loss (benchmark, checkpoint) |
|---|---|---|---|---|---|---|---|---|---:|---:|---:|---:|
| DMP trunk s1 | `cbl-mewhup-pzppkos1-c9988-x-s1` | 2047 | `s3://fern-runs/dmp4cbl/cbl-mewhup-pzppkos1-c9988-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-19 00:36 | ~$6.84 |  |  |  |  |  |  |
| Cubeless control s1 | `cbl-taznob-whmppis1-c9988-x-s1` | 2048 | `s3://fern-runs/dmp4cbl/cbl-taznob-whmppis1-c9988-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-19 00:36 | ~$6.84 |  |  |  |  |  |  |
| DMP trunk s2 | `cbl-mewhup-pzppkos1-c9988-x-s2` | 2049 | `s3://fern-runs/dmp4cbl/cbl-mewhup-pzppkos1-c9988-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-19 00:37 | ~$6.84 |  |  |  |  |  |  |
| Cubeless control s2 | `cbl-taznob-whmppis1-c9988-x-s2` | 2050 | `s3://fern-runs/dmp4cbl/cbl-taznob-whmppis1-c9988-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-19 00:37 | ~$6.84 |  |  |  |  |  |  |

## Measurement and decision

At every two training hours, including the last hour common to all four runs,
score at ply 0 on `bench-cl512`, `bench-cl256`, and
`puretd-bench/cubeless/cubeless.bm`.  Compare each DMP checkpoint with the
same-seed control checkpoint at the same training time, average the three
newest checkpoint pairs, then report the mean and 95% Student's-t interval
over the two seeds.  `tools/sky/score-hours.sh -s 2 -k 3 -b taznob dmp4cbl
<benchmark> mewhup` supplies the equal-hour trajectories and final contrast.
Score the behind-with-two-or-more-back class too, using the same split as
`../runs/gap4l/go.sh score`.

At 8 and 12 hours, play each final arm against the cubeless 3L best,
PureTD's `cubeless-4l.bin`, and `prob5-4l.bin`: 10,000 games per match, seed
21, 0-ply, luck-adjusted by `prob5-4l.bin`, following
`../runs/gap4l/go.sh match`.  Report paired 0-ply loss first; matches are the
game-level check, not a replacement for it.

The DMP trunk is useful only if its final paired loss is at least two paired
errors better on `bench-cl512` and has the same sign on `bench-cl256` and
`puretd-cubeless`, persists across the final three checkpoints, and reaches or
passes the cubeless 3L external line.  Otherwise this test does not support
changing the cubeless curriculum.  A positive result still needs the stated
matches before it becomes a new best.

## Verdict

Pending runs and measurement.
