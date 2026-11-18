# Pilot: does the cube at 0-ply (set cube ply 0) train?
#
# Both arms start from money256's jacoby net at 5.5M games (256,256 relu,
# tesauro), alpha 0.001 as its last stage had, sextet backup, the same
# seed, each on its own c7i.2xlarge with 8 threads for 3 training hours:
#
#   cube0   the cube decided by the net, trained toward ND, DT or 1
#   cube1   the cube decided by one-ply backups, as before: the control
#
# Judge them on speedy's money benchmark (bgsage's, converted to fernbm),
# checkpoint by checkpoint: cube0 at score cube-ply 0 and 1, cube1 at 1.
# Watch cube0's drops in train.log for the drop attractor.
#
#   tools/sky/launch.sh jobs/sky/cube0.sh
#
# On-demand: on 2026-11-18 spot c7i.2xlarge in us-east-2 was taken back
# 13 times in two hours, before cube0 had trained at all.
EXP=cube0
HIDDEN=256,256
ALPHA=0.001
THREADS=8
RULES=jacoby
FROM=money256/c2/money/5500000.net
CUBE_PLY="cube0:0 cube1:1"
SPOT=no
RUNS="
cube0-s1 401 sextet:10800
cube1-s1 401 sextet:10800
"
