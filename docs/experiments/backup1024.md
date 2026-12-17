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
| sampled-s1 | `jac-fmcyro-zijkois2-c998-s-s1` | 1944 | `s3://fern-runs/backup1024/jac-fmcyro-zijkois2-c998-s-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:12 | ~$3 | 2026-12-16 21:16 | SUCCEEDED | 77,356,086 | 3.00 | ~$2.8 |  |
| sextet-s1 | `jac-hntpka-zijkois2-c998-x-s1` | 1945 | `s3://fern-runs/backup1024/jac-hntpka-zijkois2-c998-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:13 | ~$3 | 2026-12-16 23:11 | SUCCEEDED | 17,953,930 | 3.00 | ~$3.0 |  |
| bellman-s1 | `jac-rvqueb-zijkois2-c998-b-s1` | 1946 | `s3://fern-runs/backup1024/jac-rvqueb-zijkois2-c998-b-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:14 | ~$3 | 2026-12-17 06:33 | SUCCEEDED | 5,638,911 | 3.00 | ~$2.9 |  |
| finish-s1 | `jac-klvmsg-zijkois2-c998-xb-s1` | 1947 | `s3://fern-runs/backup1024/jac-klvmsg-zijkois2-c998-xb-s1/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:15 | ~$3 | 2026-12-17 15:57 | SUCCEEDED | 13,930,918 | 3.00 | ~$2.8 |  |
| sampled-s2 | `jac-fmcyro-zijkois2-c998-s-s2` | 1948 | `s3://fern-runs/backup1024/jac-fmcyro-zijkois2-c998-s-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:15 | ~$3 | 2026-12-17 15:58 | SUCCEEDED | 77,311,029 | 3.00 | ~$2.8 |  |
| sextet-s2 | `jac-hntpka-zijkois2-c998-x-s2` | 1949 | `s3://fern-runs/backup1024/jac-hntpka-zijkois2-c998-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:16 | ~$3 | 2026-12-16 21:19 | SUCCEEDED | 17,962,478 | 3.00 | ~$2.8 |  |
| bellman-s2 | `jac-rvqueb-zijkois2-c998-b-s2` | 1950 | `s3://fern-runs/backup1024/jac-rvqueb-zijkois2-c998-b-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:17 | ~$3 | 2026-12-16 22:05 | SUCCEEDED | 5,662,390 | 3.00 | ~$2.9 |  |
| finish-s2 | `jac-klvmsg-zijkois2-c998-xb-s2` | 1951 | `s3://fern-runs/backup1024/jac-klvmsg-zijkois2-c998-xb-s2/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:17 | ~$3 | 2026-12-17 15:42 | SUCCEEDED | 13,875,814 | 3.00 | ~$2.9 |  |
| sampled-s3 | `jac-fmcyro-zijkois2-c998-s-s3` | 1952 | `s3://fern-runs/backup1024/jac-fmcyro-zijkois2-c998-s-s3/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:18 | ~$3 | 2026-12-16 21:26 | SUCCEEDED | 78,688,392 | 3.00 | ~$2.8 |  |
| sextet-s3 | `jac-hntpka-zijkois2-c998-x-s3` | 1953 | `s3://fern-runs/backup1024/jac-hntpka-zijkois2-c998-x-s3/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:19 | ~$3 | 2026-12-16 21:23 | SUCCEEDED | 18,071,592 | 3.00 | ~$2.8 |  |
| bellman-s3 | `jac-rvqueb-zijkois2-c998-b-s3` | 1954 | `s3://fern-runs/backup1024/jac-rvqueb-zijkois2-c998-b-s3/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:19 | ~$3 | 2026-12-17 05:04 | SUCCEEDED | 5,671,704 | 3.00 | ~$2.8 |  |
| finish-s3 | `jac-klvmsg-zijkois2-c998-xb-s3` | 1955 | `s3://fern-runs/backup1024/jac-klvmsg-zijkois2-c998-xb-s3/` | L4 (g6.4xlarge, spot) | 2026-12-16 18:20 | ~$3 | 2026-12-17 04:41 | SUCCEEDED | 13,804,489 | 3.00 | ~$2.8 |  |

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
