# Restarting Adam from an annealed checkpoint

**Decision — 2026-12-12.** For a new cosine schedule from a trained net,
use the lower tested peak, `set alpha 5e-5`, `set schedule end 0.1`,
fresh Adam moments and no warmup. This is a choice to lose less strength
in the first hour, not a claim that it produces a stronger final net.
A warmup at `1e-4` helps while the rate is rising but does not substitute
for the lower peak over the first hour. There is no case here for changing
`load weights` to import moments. To continue an interrupted run, use
`resume`, which already restores both the moments and the schedule.

**Comparison.** [Deep3](../../jobs/sky/deep3.sh) started every arm from
`optsplit2/gadam-s1/run/35879906.net` (cubeful, hash `bd3ff6d8525e9fec`),
a 512,512 net whose cosine ended at `1e-5`. Four arms added an identity
layer of 512 and started a new schedule: `dkpbla` at `1e-4` (reference),
`gcfzth` at `5e-5`, `oynmfy` at `2e-4`, and `vaczhi` at `1e-4` with a
2M-game warmup. A fifth, `zfjgzs`, kept the parent's shape and used
`1e-4` without warmup. Same seeds (1301, 1302), sextet, Adam, batch
1024, 4096 slots, L4, cosine to 0.1 of each peak. The floors therefore
differ too. The ten runs had already finished; no new training was needed.

**0-ply loss.** On `puretd-cubeful` the parent loses 0.00376 ± 0.00034
per decision. Averaged over the four first-hour checkpoints and both
seeds, the reference loses 0.00432 ± 0.00028, the lower peak 0.00379 ±
0.00025. Below are *paired differences* from the reference, in units of
0.0001 loss per decision; negative favours the named recipe. Early is the
mean at 0.25, 0.50, 0.75 and 1 training hour; late at 6, 6.25, 6.5 and
7.25 hours. At each mark take the last checkpoint at or before that time
in `timeline.tsv`, holding the finished net for the last mark. Use every
scored decision, including the usual charge for missed moves.

| Benchmark | Early: `5e-5` | Early: warmup | Early: `2e-4` | Late: `5e-5` |
|---|---:|---:|---:|---:|
| `bench-gadam` | −2.2 ± 1.3 | 0.0 ± 1.1 | +9.5 ± 1.4 | +0.1 ± 1.4 |
| `bench-ref` | −3.0 ± 1.3 | −0.8 ± 1.1 | +3.8 ± 1.7 | −1.1 ± 1.3 |
| `bench-cube0` | −3.4 ± 1.3 | −1.4 ± 1.2 | +6.2 ± 1.9 | +0.9 ± 2.1 |
| `bench-c3m` | +1.3 ± 1.6 | +1.1 ± 1.5 | +8.0 ± 1.8 | +1.8 ± 1.6 |
| `puretd-cubeful` | −5.2 ± 1.2 | −0.4 ± 0.8 | +6.7 ± 1.4 | +1.6 ± 1.2 |

Errors are one SE over the benchmark's sampling games, not over eight
independent nets: average each decision's loss difference over the four
checkpoints and two matched seeds **before** computing the game-clustered
SE with `score`'s ratio estimator. This measures uncertainty over games
for these seeds. On PureTD the early low-minus-reference differences by
seed are −0.00047 and −0.00057; with only two seeds their 95% Student
interval for the mean is wide (−0.00116 to +0.00012).

The low peak reduces early loss on four of five benchmarks on both
seeds; `bench-c3m` goes the other way within one error. The high peak
costs at least two game errors on all five. Warmup initially helps: at
0.25 h it saves 0.00059 ± 0.00022 on PureTD. It reaches full rate at
about 0.43 h, and its first-hour mean differs from the reference by
less than two errors on every benchmark. By the late checkpoints the
low and reference rates too are within two errors on every benchmark.

**What transfers to a continuation?** Deep3 tested only one peak without
a new layer: late, `zfjgzs` minus its parent ranges from −0.00048 ±
0.00027 (`bench-cube0`) to +0.00025 ± 0.00030 (`bench-ref`). No benchmark
resolves a gain. For a short unchanged-shape leg that is meant to keep the
parent's strength, staying at its terminal rate is a tested alternative:
[ply256's 0-ply controls](ply256.md) did so for four hours without a
measurable gain or a restart penalty. If a *new schedule* is wanted,
`5e-5` without warmup is a working default extrapolated from the grown
arms; this is not a same-shape rate sweep. Neither `2e-5`, warmup at the
lower peak, nor importing moments was tested in deep3.

**Reproduce.** Training commit `a81b208`, scoring commit `c5d4b0b`.
Run names follow the [arm registry](../../jobs/runs.tsv) in
`s3://fern-runs/deep3/`; the [benchmark catalogue](../results.md) names
the five `.bm` files and their `.games` provenance. For example, the
first mark for seed 1301 compares the two 36,879,906-game nets:

```sh
d=../runs/deep3
build/fern --exec "score ../runs/puretd-bench/cubeful/cubeful.bm $d/cbf-gcfzth-qocrihs1-d999-x-s1/run/36879906.net $d/cbf-dkpbla-qocrihs1-d999-x-s1/run/36879906.net"
```

That pair gives −0.0010 ± 0.0003. The complete inputs and analysis live
in `../runs/restart-deep3/`: `checkpoints.tsv` and `benchmarks.tsv` name
and hash the files, `score.fern` writes all 405 per-record score files,
and `summary.tsv` gives absolute losses, differences and errors by window
and seed. From a worktree, `python3 ../runs/restart-deep3/measure.py` then
`python3 ../runs/restart-deep3/summary.py` reproduces the scores and table.
