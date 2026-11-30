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
# s3://fern-runs/cube0c/ and ../runs/cube0c/. The bench256 benchmarks
# are fernbm 1 and refused, so they were scored on ../runs/bench-cube0/
# cubeful.bm instead: 2196 decisions from 73 games, sampled at 2-ply by
# cube0's last net and rolled out with G = 1296, untruncated. Loss at
# score ply 0, a less b, negative for a:
#
#   a                    b                 double             all
#   cube0, 8 h, 9.28M    cube1, 8 h, 2.53M -0.0207 +/- 0.0039 -0.0036 +/- 0.0007
#   cube0 at 2.52M games cube1, 2.53M      -0.0207 +/- 0.0042 -0.0025 +/- 0.0006
#   cube1, 2.53M         cubeful256-5.5M   -0.0029 +/- 0.0013 +0.0000 +/- 0.0004
#
# cube0 at 0.0094 in all against cube1's 0.0130, and 0.0106 against
# 0.0313 in doubles. At score ply 1 the arms are close: -0.0005 +/-
# 0.0003 in all, and doubles alike.
#
# - cube0 ran 3.7 times as many games in the same hours, having no 1-ply
#   backups at the cube, and at equal games still doubles far better at
#   0-ply: it learns the cube's inputs, which 1-ply backups never trained.
# - cube1 is no better at 0-ply than the cubeful256 net: a net trained at
#   1-ply needs search to double well.
# - cube0's loss is 0.0108 at 1M games, about 0.0100 from 3M to 8M, and
#   0.0094 at the end; doubles are already 0.0105 at 2.5M. Most of the 8
#   hours were not needed.
# - Drops held near 51% to the end: no drop attractor.
#
# The benchmark favours cube0, whose last net sampled it: that net misses
# no candidate, cube1 misses 19. That bears on moves more than on the
# cube, where every action is rolled out. A benchmark sampled by another
# net would settle it.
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
