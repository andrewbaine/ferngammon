# Backup choice at batch 1024

## Design, 2026-12-16

At equal L4 training hours, does sampled, sextet or exact Bellman
produce lower 0-ply loss in money play? Does spending the last hour on
Bellman improve on continuing sextet? The
[noise and throughput measurements](../batching-plan.md) predict that
sextet and Bellman cost about the same per unit of progress late in a
run, with sampled behind. This experiment measures benchmark loss
directly.

Each arm starts from the same 512,512,256 Jacoby checkpoint,
`deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/68400000.net` in
`s3://fern-runs/`. Every arm uses 4096 slots, batch 1024, Adam, GPU
learning, 0-ply training, 16 threads and a constant alpha of 5e-6, the
parent's terminal rate. Each seed starts with fresh optimizer moments
and is shared by all four arms. The constant rate lets the finish arm
change the backup while keeping the rest of the recipe the same. A
diverged run is recorded as such without a lower-rate retry.

| Arm | Registry id | First 2 h | Last 1 h |
| --- | --- | --- | --- |
| Sampled | fmcyro | Sampled | Sampled |
| Sextet (control) | hntpka | Sextet | Sextet |
| Bellman | rvqueb | Bellman | Bellman |
| Finish | klvmsg | Sextet | Bellman |

The [launch file](../../jobs/sky/backup1024.sh) and
[registry](../../jobs/runs.tsv) specify 12 jobs, three paired seeds
(2001 through 2003) for each arm. The finish arm resumes from its own
checkpoint and retains its optimizer state when the phase switches.
The fleet targets 36 L4 training hours on Spot g6.4xlarge VMs. At the
[$1.3232/h US East on-demand rate](https://aws-pricing.com/g6.4xlarge.html),
that is $47.64 of compute before setup, recovery, storage and transfers.
Record actual cost and elapsed training time with each job.

## Measurement

Score the starting weights and each arm at 0-ply on `bench-mgadam`
(primary), `bench-money`, `bench-mc0` and `puretd-jacoby`. Keep each
benchmark's `.games` file for the paired errors over games. Use
[`score-hours.sh`](../../tools/sky/score-hours.sh) for the equal-hour
trajectory and its `-k 3` paired checkpoint comparisons. Compare all
four arms at the last training time common to all completed seeds, as
recorded in `timeline.tsv`. Check that all three finish checkpoints are
from the Bellman phase. For the two sextet starts, also inspect the last
checkpoints before the switch to see how much their losses differ at
that point.

Report absolute 0-ply loss first, then the paired differences for
sampled, Bellman and finish against sextet. For each seed, average the
three paired differences and report the paired benchmark error at the
latest comparison. Compute the 95% Student's t interval across the
three seed means (two degrees of freedom). Report actual checkpoint
times and game counts, and treat a wide interval as inconclusive. The
result addresses late Jacoby training from this parent at this rate.

### Starting checkpoint, 2026-12-16

With `set score ply 0` and `score <bench>`, the common parent has these
losses over all decisions. The errors are standard errors over games.

| Benchmark | 0-ply loss | Standard error |
| --- | ---: | ---: |
| `bench-mgadam` | 0.0032 | 0.0003 |
| `bench-money` | 0.0084 | 0.0008 |
| `bench-mc0` | 0.0048 | 0.0004 |
| `puretd-jacoby` | 0.0029 | 0.0003 |

## Runs

| Arm | Run name | Managed job id | S3 prefix | Accelerator | Launched UTC | Est. cost | Ended UTC | Outcome | Games | Training h | Cost | 0-ply loss (benchmark, checkpoint) |
|---|---|---|---|---|---|---|---|---|---:|---:|---:|---:|
| sampled-s1 | `jac-fmcyro-zijkois2-c998-s-s1` | 1944 | `s3://fern-runs/backup1024/jac-fmcyro-zijkois2-c998-s-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:12 | ~$3 | 2026-12-16 21:16 | SUCCEEDED | 77,356,086 | 3.00 | ~$2.8 | 0.0033 (bench-mgadam, 145756086) |
| sextet-s1 | `jac-hntpka-zijkois2-c998-x-s1` | 1945 | `s3://fern-runs/backup1024/jac-hntpka-zijkois2-c998-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:13 | ~$3 | 2026-12-16 23:11 | SUCCEEDED | 17,953,930 | 3.00 | ~$3.0 | 0.0034 (bench-mgadam, 86353930) |
| bellman-s1 | `jac-rvqueb-zijkois2-c998-b-s1` | 1946 | `s3://fern-runs/backup1024/jac-rvqueb-zijkois2-c998-b-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:14 | ~$3 | 2026-12-17 06:33 | SUCCEEDED | 5,638,911 | 3.00 | ~$2.9 | 0.0032 (bench-mgadam, 74038911) |
| finish-s1 | `jac-klvmsg-zijkois2-c998-xb-s1` | 1947 | `s3://fern-runs/backup1024/jac-klvmsg-zijkois2-c998-xb-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:15 | ~$3 | 2026-12-17 15:57 | SUCCEEDED | 13,930,918 | 3.00 | ~$2.8 | 0.0032 (bench-mgadam, 82330918) |
| sampled-s2 | `jac-fmcyro-zijkois2-c998-s-s2` | 1948 | `s3://fern-runs/backup1024/jac-fmcyro-zijkois2-c998-s-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:15 | ~$3 | 2026-12-17 15:58 | SUCCEEDED | 77,311,029 | 3.00 | ~$2.8 | 0.0035 (bench-mgadam, 145711029) |
| sextet-s2 | `jac-hntpka-zijkois2-c998-x-s2` | 1949 | `s3://fern-runs/backup1024/jac-hntpka-zijkois2-c998-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:16 | ~$3 | 2026-12-16 21:19 | SUCCEEDED | 17,962,478 | 3.00 | ~$2.8 | 0.0032 (bench-mgadam, 86362478) |
| bellman-s2 | `jac-rvqueb-zijkois2-c998-b-s2` | 1950 | `s3://fern-runs/backup1024/jac-rvqueb-zijkois2-c998-b-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:17 | ~$3 | 2026-12-16 22:05 | SUCCEEDED | 5,662,390 | 3.00 | ~$2.9 | 0.0032 (bench-mgadam, 74062390) |
| finish-s2 | `jac-klvmsg-zijkois2-c998-xb-s2` | 1951 | `s3://fern-runs/backup1024/jac-klvmsg-zijkois2-c998-xb-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:17 | ~$3 | 2026-12-17 15:42 | SUCCEEDED | 13,875,814 | 3.00 | ~$2.9 | 0.0033 (bench-mgadam, 82275814) |
| sampled-s3 | `jac-fmcyro-zijkois2-c998-s-s3` | 1952 | `s3://fern-runs/backup1024/jac-fmcyro-zijkois2-c998-s-s3/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:18 | ~$3 | 2026-12-16 21:26 | SUCCEEDED | 78,688,392 | 3.00 | ~$2.8 | 0.0033 (bench-mgadam, 147088392) |
| sextet-s3 | `jac-hntpka-zijkois2-c998-x-s3` | 1953 | `s3://fern-runs/backup1024/jac-hntpka-zijkois2-c998-x-s3/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:19 | ~$3 | 2026-12-16 21:23 | SUCCEEDED | 18,071,592 | 3.00 | ~$2.8 | 0.0032 (bench-mgadam, 86471592) |
| bellman-s3 | `jac-rvqueb-zijkois2-c998-b-s3` | 1954 | `s3://fern-runs/backup1024/jac-rvqueb-zijkois2-c998-b-s3/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:19 | ~$3 | 2026-12-17 05:04 | SUCCEEDED | 5,671,704 | 3.00 | ~$2.8 | 0.0032 (bench-mgadam, 74071704) |
| finish-s3 | `jac-klvmsg-zijkois2-c998-xb-s3` | 1955 | `s3://fern-runs/backup1024/jac-klvmsg-zijkois2-c998-xb-s3/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:20 | ~$3 | 2026-12-17 04:41 | SUCCEEDED | 13,804,489 | 3.00 | ~$2.8 | 0.0034 (bench-mgadam, 82204489) |

**Launch, 2026-12-16.** Jobs 1944-1955 were submitted from 18:12 to
18:20 UTC from main d66b459, on spot g6.4xlarge in us-east-1 or
us-east-2. The estimated cost is about $32 to $36 (36 L4 hours at the $0.89
to $0.99 an hour SkyPilot's catalogue gave for spot g6.4xlarge in the two
regions that evening), before setup and recoveries. The $21 first written
here took the $0.57 an hour of deep4's budget, which was too low. By 18:21
three were running: sampled-s1, sextet-s2 and bellman-s2.

By their `train.log`s, eight began training on 2026-12-16 between 18:16
and 18:49 UTC: sampled-s1, sextet-s2, bellman-s2, sextet-s3, sampled-s3,
finish-s2, bellman-s1 and sextet-s1, in that order. Spot capacity held
back the other four until 2026-12-17: finish-s3 at 01:41, bellman-s3 at
02:04, finish-s1 at 12:57 and sampled-s2 at 12:58.

**Collected, 2026-12-17.** All twelve jobs ended SUCCEEDED, each with its
`done` marker and the full three training hours, and none diverged. Spot
took the machine from four (sextet-s1, bellman-s1, bellman-s2 and
finish-s2), and each went on from its last `.state`; their hours count
training only. All three finish arms switched from sextet to Bellman at
2 h, so every checkpoint they saved after it is from the Bellman phase.
Games in the table are those trained here, not counting the parent's
68,400,000. The runs are in `../runs/backup1024/`, 2,000 files and 3.85 GB,
as the bucket has them. The cost is each job's duration at $0.94 an hour,
the middle of the catalogue's range, not a bill: 36.6 job hours, about
$34.

The rates were steady. Over three hours sampled played 77.3 to 78.7
million games, sextet 18.0 to 18.1 and Bellman 5.6 to 5.7, at a median of
270,000 to 275,000, 63,000 and 20,000 plies a second.

## Results, 2026-12-17

Everything is at `set score ply 0`, all decisions. Loss, the mean over
three seeds of each run's three newest checkpoints at 3.00 training hours:

| benchmark | parent | sampled | sextet | Bellman | finish |
|---|---:|---:|---:|---:|---:|
| `bench-mgadam` | 0.0032 | 0.0035 | 0.0032 | 0.0032 | 0.0033 |
| `bench-money` | 0.0084 | 0.0082 | 0.0080 | 0.0079 | 0.0079 |
| `bench-mc0` | 0.0048 | 0.0049 | 0.0047 | 0.0048 | 0.0047 |
| `puretd-jacoby` | 0.0029 | 0.0030 | 0.0028 | 0.0029 | 0.0029 |

**Paired against sextet, as designed:** each seed's difference is the
mean over the three newest checkpoints, newest with newest. Units are
0.0001 of equity a decision; negative is better than sextet. The interval
is Student's t over the three seeds (2 degrees of freedom). The benchmark
error is that of the same mean over the benchmark's games, which the
interval does not include, since the seeds share the benchmark.

| benchmark | contrast | s1 / s2 / s3 | mean | 95% t | benchmark error |
|---|---|---|---:|---:|---:|
| `bench-mgadam` | sampled less sextet | +3.0 / +2.1 / +2.4 | +2.5 | ±1.2 | 1.3 |
| `bench-money` | sampled less sextet | +4.2 / +1.0 / -0.6 | +1.5 | ±6.1 | 1.2 |
| `bench-mc0` | sampled less sextet | +2.3 / +1.8 / -0.0 | +1.4 | ±3.1 | 1.8 |
| `puretd-jacoby` | sampled less sextet | +1.2 / +2.0 / +0.8 | +1.3 | ±1.5 | 0.8 |
| `bench-mgadam` | bellman less sextet | -0.1 / -1.2 / +0.3 | -0.3 | ±1.9 | 0.4 |
| `bench-money` | bellman less sextet | -0.7 / -2.5 / +0.5 | -0.9 | ±3.7 | 0.8 |
| `bench-mc0` | bellman less sextet | +2.1 / -0.1 / -1.2 | +0.3 | ±4.2 | 0.6 |
| `puretd-jacoby` | bellman less sextet | +0.5 / +0.6 / -0.3 | +0.3 | ±1.2 | 0.4 |
| `bench-mgadam` | finish less sextet | -0.5 / -0.7 / +2.1 | +0.3 | ±3.9 | 0.4 |
| `bench-money` | finish less sextet | -1.5 / +0.7 / -1.4 | -0.7 | ±3.1 | 1.0 |
| `bench-mc0` | finish less sextet | +0.5 / -0.3 / -0.8 | -0.2 | ±1.7 | 0.5 |
| `puretd-jacoby` | finish less sextet | +0.2 / +0.6 / -0.1 | +0.2 | ±0.9 | 0.3 |

**Paired over the last hour:** the same with every checkpoint after 2 h
averaged, 47 to 54 a run and 24 for finish. A single checkpoint moves by
0.5 to 2.2 units within that hour, so this is the steadier figure. It was
planned before the contrasts were seen, as a second look.

| benchmark | contrast | s1 / s2 / s3 | mean | 95% t | benchmark error |
|---|---|---|---:|---:|---:|
| `bench-mgadam` | sampled less sextet | +2.0 / +2.6 / +1.7 | +2.1 | ±1.1 | 0.9 |
| `bench-money` | sampled less sextet | +0.8 / +0.9 / +1.1 | +0.9 | ±0.4 | 1.1 |
| `bench-mc0` | sampled less sextet | +2.1 / +2.5 / +0.2 | +1.6 | ±3.1 | 1.2 |
| `puretd-jacoby` | sampled less sextet | +0.8 / +1.8 / +1.0 | +1.2 | ±1.3 | 0.6 |
| `bench-mgadam` | bellman less sextet | -0.2 / -0.6 / -0.3 | -0.4 | ±0.4 | 0.3 |
| `bench-money` | bellman less sextet | -0.5 / -0.3 / -0.2 | -0.3 | ±0.5 | 0.4 |
| `bench-mc0` | bellman less sextet | +1.2 / -0.9 / -0.5 | -0.0 | ±2.8 | 0.4 |
| `puretd-jacoby` | bellman less sextet | -0.2 / +0.2 / -0.3 | -0.1 | ±0.6 | 0.2 |
| `bench-mgadam` | finish less sextet | +0.2 / -0.3 / +0.7 | +0.2 | ±1.3 | 0.3 |
| `bench-money` | finish less sextet | -1.5 / +0.2 / -1.3 | -0.9 | ±2.4 | 0.5 |
| `bench-mc0` | finish less sextet | +0.3 / -0.6 / -1.0 | -0.4 | ±1.7 | 0.3 |
| `puretd-jacoby` | finish less sextet | -0.7 / +0.0 / -0.5 | -0.4 | ±0.9 | 0.2 |

- **Sampled is behind sextet.** On the primary benchmark it loses 0.0002
  more, and the interval excludes 0 by either measure. The sign is the same
  on all four benchmarks, but the others' gaps are smaller, 0.0001 to 0.0002,
  and only `bench-money`'s last-hour interval excludes 0, at a gap inside
  its benchmark error. On `bench-mgadam` the gap is about two benchmark
  errors. Sampled ends level with the parent or behind it but for
  `bench-money`, after 77 to 79 million games.
- **Bellman and sextet are level.** The mean differences are all within
  0.0001, of either sign, with a third of the games. The last-hour
  intervals allow at most 0.0001 either way on three benchmarks and 0.0003
  on `bench-mc0`.
- **The Bellman finish is level with sextet** after its hour, and with the
  Bellman arm: no difference of means exceeds 0.0001 and no interval over
  the last hour excludes 0. A gain below 0.0001 to 0.0003 would not show here.
- **Three hours at this rate gain little on the parent.** Over the last hour sextet, Bellman
  and finish are 0.0004 to 0.0005 ahead of it on `bench-money` (benchmark
  error 0.0002), within 0.0001 on the other three. None is a new best.

**The seeds pair less than the design supposed.** A checkpoint steps the
optimizer's partial batch early, and the arms save at different intervals,
so from the first checkpoint on even finish and sextet, the same recipe
until 2 h, are different nets. Their difference before the switch is
therefore a null contrast that sizes the noise: from 1.5 to 2 h its means
are -0.6 to +0.6 units, where those of Bellman and finish over the last
hour are -0.9 to +0.2.

Made by fern eaeec82 with `tools/sky/score-hours.sh -k 3 -b hntpka
backup1024 <bench>` (`verdict-k3.txt`), and at full precision by `score.py`
(673 nets on four benchmarks, its sums checked against `score`'s own) and
`analyse.py` (`tables.txt`, with the contrasts against the parent, by kind
of decision and over time), all in `../runs/backup1024-measure/`.

## Verdict, 2026-12-17

**On the GPU at batch 1024, default to sextet.** It is the recipe's
backup already, and at equal L4 hours neither alternative beats it.
Bellman ties it, sampled falls behind, and a Bellman finish adds
nothing. The figures below are the last-hour contrasts above, in units of
0.0001, with 95% Student's t intervals over three seeds. They are all at
0-ply.

- **Sampled is not worth its speed late in a run.** It played 4.3 times
  sextet's games in the same three hours. Even so, it ends behind on all
  four benchmarks, by 2.1 ± 1.1 on `bench-mgadam`, the primary benchmark,
  and by 0.9 to 1.6 on the others. Its losses are level with the parent's
  or behind them, except on `bench-money`. The batch does not average away
  its dice noise, as the [noise model](../batching-plan.md) predicted. At
  this stage of training, sampled needs a batch of 4,500 to 20,000 to
  break even.
- **Bellman is not needed.** It is level with sextet on all four
  benchmarks: -0.4 ± 0.4, -0.3 ± 0.5, -0.0 ± 2.8 and -0.1 ± 0.6. The
  largest of these leads is smaller than the spread between two runs of
  the same recipe (-0.6 to +0.6, under "The seeds pair less" above), so
  it is not a gain. This matches the model's prediction that sextet's
  3.2 to 3.7 times the plies a second make up for its noisier target.
  Bellman is an equal choice, not a better one, and it plays a third of
  the games.
- **A Bellman finish does not pay at this batch.** After its Bellman
  hour, the finish arm is level with sextet: +0.2 ± 1.3, -0.9 ± 2.4,
  -0.4 ± 1.7 and -0.4 ± 0.9. It is also level with the Bellman arm, and
  no interval excludes 0. The README's "Bellman to finish" comes from
  speedy, one game at a time on the CPU. That advice does not carry over
  to 4096 slots and batch 1024 on the GPU.

**What this does not settle.** All arms continued from one mature Jacoby
512,512,256 net, for three hours at a constant 5e-6. They moved it
little: at most 0.0005, on `bench-money`, and within 0.0001 on the other
three benchmarks. Differences below about 0.0001, or 0.0003 on
`bench-mc0`, would not show. Two questions remain open. The first is
early training, where the noise scale is small and the model says
sampled at 1024 is the cheapest backup. The second is a Bellman finish
at the end of a decaying schedule rather than a constant one. The
deep4 experiment's Bellman finishing arm tests that case. Separately,
fern's weights depend on how often a run saves a checkpoint, since each
checkpoint steps the optimizer's partial batch. Because of this, arms
that save at different intervals do not share a seed's path.

Scores of every final net are in the [score catalogue](../results.md),
"The backup at batch 1024". None is a new best.
