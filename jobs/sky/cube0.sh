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
