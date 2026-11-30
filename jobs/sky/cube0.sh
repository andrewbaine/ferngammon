# Pilot: does the cube at 0-ply (set cube ply 0) learn the cube?
#
# Both arms start from money256's cubeless net at 5.6M games (256,256 relu,
# tesauro, gammons but never the cube) and train cubeful, as money256's
# cubeful stage did from the same net and at its alpha, 0.001. Sextet
# backup, the same seed, each on its own c7i.2xlarge with 8 threads for 8
# training hours: longer than a net that already knows the cube would
# need, since this one starts without it.
#
#   cube0   the cube decided by the net, trained toward ND, DT or 1
#   cube1   the cube decided by one-ply backups, as before: the control
#
# Judge them on the cubeful benchmark, ../runs/bench256/cubeful.bm,
# checkpoint by checkpoint: cube0 at score cube-ply 0 and 1, cube1 at 1;
# reference/cubeful256-5500000.net, money256's cubeful stage, is the bar.
# Watch cube0's drops in train.log for the drop attractor.
#
#   tools/sky/launch.sh jobs/sky/cube0.sh
#
# Launched from 4ed007f, when the cube could still be decided at 1-ply.
# Since then 0-ply is the only cube and CUBE_PLY is not read: launched
# again, cube1 would train at 0-ply too.
#
# EXP is cube0c: cube0 was a first try from money256's jacoby net,
# cancelled after an hour, and a new name keeps arm.sh from resuming it.
#
# On-demand: on 2026-11-18 spot c7i.2xlarge in us-east-2 was taken back
# 13 times in two hours, before cube0 had trained at all.
#
# Results, 2026-11-29. The cube at 0-ply wins. Both arms are in
# s3://fern-runs/cube0c/. The bench256 benchmarks are fernbm 1 and
# refused, so three new cubeful ones were made, each sampled at 2-ply by
# one net and rolled out by it with G = 1296, untruncated:
#
#   bench-cube0  cube0's last net, 9.28M games   2196 decisions, 73 games
#   bench-c3m    cube0 at 3M games               2148 decisions, 67 games
#   bench-ref    reference/cubeful256-5500000    2114 decisions, 65 games
#
# in ../runs/bench-*/cubeful.bm and s3://fern-runs/rollouts/. Loss at
# score ply 0, cube0 less cube1 after 8 h each, negative for cube0:
#
#   bench   cube0  cube1  double             all
#   cube0   0.0094 0.0130 -0.0207 +/- 0.0039 -0.0036 +/- 0.0007
#   c3m     0.0094 0.0124 -0.0246 +/- 0.0038 -0.0030 +/- 0.0005
#   ref     0.0096 0.0130 -0.0224 +/- 0.0040 -0.0034 +/- 0.0007
#
# At equal games, cube0 at 2.52M against cube1's 2.53M, it is -0.0025,
# -0.0020 and -0.0029 in all, and -0.021 to -0.023 in doubles. At score
# ply 1 the arms are alike: -0.0005, -0.0001 and -0.0001 in all.
#
# - The result holds on every benchmark, the reference's included, so it
#   is not cube0 grading its own play. Checker play is about even; the
#   difference is the doubles, where cube0 loses a third or less.
# - cube0 ran 3.7 times as many games in the same hours, having no 1-ply
#   backups at the cube, and at equal games still doubles far better at
#   0-ply: it learns the cube's inputs, which 1-ply backups never trained.
# - cube1 is no better at 0-ply than the cubeful256 net, and slightly
#   worse on bench-ref: a net trained at 1-ply needs search to double well.
# - On bench-cube0, cube0's loss is 0.0108 at 1M games, about 0.0100 from
#   3M to 8M, and 0.0094 at the end; its doubles are already 0.0105 at
#   2.5M. Most of the 8 hours were not needed.
# - Drops held near 51% to the end: no drop attractor.
# - Takes are too few to judge: 62 to 95 a benchmark, a handful differing.
EXP=cube0c
HIDDEN=256,256
ALPHA=0.001
THREADS=8
RULES=cubeful
FROM=reference/cubeless256-5600000.net
CUBE_PLY="cube0:0 cube1:1"
SPOT=no
RUNS="
cube0-s1 401 sextet:28800
cube1-s1 401 sextet:28800
"
