# A money net with the cube at 0-ply: one of two starts, money0-old.sh the
# other. On 2026-12-02 the one money net was s3://fern-runs/money256/c2/
# money/5500000.net, which learned the cube at 1-ply, and nets trained so
# double badly at 0-ply.
#
#   mc0   cube0c/cube0-s1/run/9279906.net (cubeful, cube at 0-ply), trained
#         on under the jacoby rules: it knows the cube; only a gammon with
#         the cube centred changes worth
#   mold  money256/c2/money/5500000.net, trained on at 0-ply: it knows
#         the rules;
#         its cube must be learned again (money0-old.sh)
#
# Both 256,256, sextet at alpha 0.001, 8 threads on their own on-demand
# c7i.2xlarge, 8 training hours, two seeds. Judged at score ply 0 on the
# money benchmark sampled and rolled out by money256/c2/money/5500000.net,
# s3://fern-runs/rollouts/money256-money/bench.bm. That benchmark is of
# mold's own line, so it favours mold; a second money benchmark from the
# better of the two is to follow.
#
#   tools/sky/launch.sh jobs/sky/money0-cube0.sh
#   tools/sky/launch.sh jobs/sky/money0-old.sh
EXP=money0
HIDDEN=256,256
ALPHA=0.001
THREADS=8
RULES=jacoby
FROM=cube0c/cube0-s1/run/9279906.net
EVERY=10000
SPOT=no
RUNS="
mc0-s1 801 sextet:28800
mc0-s2 802 sextet:28800
"
#
# Results, 2026-12-03 (score-hours.sh -k 5 -b mold money0
# ../runs/bench-money/money.bm; s3://fern-runs/money0/result-bench-
# money.txt). Every run took 8.00 training hours on one VM. Loss at score
# ply 0 on bench-money, by kind, each run's checkpoint at 8 hours (mc0-s1
# 10279262, mc0-s2 8310217, mold-s1 14098947, mold-s2 14057347):
#
#   net               move    double  take    all
#   money256/c2/money/5500000.net
#                     0.0125  0.0306  0.0085  0.0142
#   mc0-s1            0.0120  0.0059  0.0110  0.0114
#   mc0-s2            0.0126  0.0057  0.0068  0.0117
#   mold-s1           0.0122  0.0056  0.0077  0.0114
#   mold-s2           0.0121  0.0042  0.0026  0.0110
#
# mc0 less mold, mean of 5 checkpoints: +0.0002 and +0.0004, mean +0.0003.
#
# - Training at 0-ply fixed the cube from either start: doubles lose about
#   0.005 against money256/c2/money/5500000.net's 0.031, and the whole
#   loss falls from
#   0.0142 to 0.0110 to 0.0117.
# - The two starts end even. mold is a little ahead, but the benchmark is
#   of its own line, which favours it, and the gap is about one se. mold
#   was ahead from the first hour and mc0 closed most of the gap by 8 h.
# - On 2026-12-03, mold-s2 (money0/mold-s2/run/14057347.net) is the best
#   money net. A second money benchmark from a net of
#   another line (mc0) would settle which start is better.
# - Takes are 66 decisions, too few to read: they swing from 0.0026 to
#   0.0110 between seeds.
#
# A second money benchmark, bench-mc0, sampled and rolled out by
# money0/mc0-s2/run/8310217.net (s3://fern-runs/rollouts/mc0-money/), as
# docs/results.md's "Benchmarks" says, settles the start. It favours mc0's line, and mc0 is
# still behind on it: mc0 less mold, mean of 5 checkpoints, +0.0004 and
# +0.0004, mean +0.0004 (s3://fern-runs/money0/result-bench-mc0.txt).
#
#   net               move    double  take    all
#   money256/c2/money/5500000.net
#                     0.0086  0.0382  0.0058  0.0116
#   mc0-s1            0.0088  0.0051  0.0080  0.0083
#   mc0-s2            0.0088  0.0054  0.0059  0.0083
#   mold-s1           0.0082  0.0040  0.0069  0.0077
#   mold-s2           0.0083  0.0071  0.0058  0.0081
#
# - mold is the better start, on both benchmarks, each judging by the
#   other line's play as well as its own. What money256/c2/money/
#   5500000.net knew of the jacoby rules was worth more than what
#   cube0c/cube0-s1/run/9279906.net knew of the 0-ply cube, which mold
#   relearned in 8 hours.
# - mold-s1 and mold-s2 are alike: s1 less s2, paired, +0.0004 +/- 0.0004
#   on bench-money and -0.0004 +/- 0.0003 on bench-mc0.
