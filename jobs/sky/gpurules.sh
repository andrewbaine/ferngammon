# The GPU recipe of jobs/sky/optsplit2.sh, which made the best cubeful net
# (optsplit2/gadam-s1/run/35879906.net), for the other rules: money (the
# jacoby rules), cubeless and dmp. Every arm trains 512,512 relu tesauro
# with adam, batch 1024, 4096 slots, set gpu learn, sextet, and a cosine
# schedule from alpha 1e-4 to 0.1 of it, on its own on-demand g6.4xlarge
# for 4 training hours, its episodes set to end the schedule at 90% of
# them (7.40M games an hour, as optsplit2's GPU arms made at 512,512):
#
#   arm      rules     from
#   mgadam   jacoby    optsplit2/gadam-s1/run/35879906.net, the best
#                      cubeful net, on to money: a new head on the cube
#   mold     jacoby    money0/mold-s2/run/14057347.net, the best money
#                      net, widened to 512,512
#   cl       cubeless  reference/cubeless256-5600000.net, widened
#   dmp      dmp       reference/dmp256-5600000.net, widened
#
# money0 found money256's money net a better start than cube0's cubeful
# one, by 0.0003 to 0.0004; but gadam-s1 is far ahead of either, so the two
# money starts are compared again here. Two seeds each.
#
# The rate is optsplit's for cubeful. dmp's values lie in [-1, 1], a third
# of the others' range, so its gradients are smaller and its best rate may
# be higher: dmp is the arm to retune if it lags.
#
# Judge money on bench-money and bench-mc0, from other lines than either
# arm, by tools/sky/score-hours.sh -s 0.5 gpurules <bench> mgadam mold and
# tools/sky/contrast.sh gpurules <bench> mgadam mold. cubeless and dmp are
# judged on the benchmarks rolled out from their starting nets
# (rollouts/cubeless256-cubeless, rollouts/dmp256-dmp): the only lines of
# training of those rules, so their own judges.
#
#   tools/sky/launch.sh jobs/sky/gpurules.sh
EXP=gpurules
HIDDEN=512,512
ALPHA=1e-4
THREADS=16
SPOT=no
EVERY=500000
G=tools/sky/arm-gpu.yaml
T=set=schedule=cosine+set=schedule=end=0.1+set=slots=4096+set=batch=1024+set=optimizer=adam+set=gpu=learn

ARM_RULES="mgadam:jacoby mold:jacoby cl:cubeless dmp:dmp"
ARM_FROM_NET="mgadam:optsplit2/gadam-s1/run/35879906.net
mold:money0/mold-s2/run/14057347.net
cl:reference/cubeless256-5600000.net dmp:reference/dmp256-5600000.net"
ARM_GROW="mold:widen=512,512 cl:widen=512,512 dmp:widen=512,512"
ARM_TRAINING="mgadam:$T mold:$T cl:$T dmp:$T"
ARM_YAML="mgadam:$G mold:$G cl:$G dmp:$G"
# Episodes are the start's games plus 26.6M: 7.40M an hour for 3.6 hours.
ARM_EPISODES="mgadam:26640000 mold:40697347 cl:32240000 dmp:32240000"
RUNS="
mgadam-s1 1201 sextet:14400
mold-s1 1201 sextet:14400
cl-s1 1201 sextet:14400
dmp-s1 1201 sextet:14400
mgadam-s2 1202 sextet:14400
mold-s2 1202 sextet:14400
cl-s2 1202 sextet:14400
dmp-s2 1202 sextet:14400
"

# Results, 2026-12-06. Every run trained its 4 hours on demand and none
# diverged. The money arms ended their schedules at 3.4 h; cubeless and
# dmp ran out of time first, at 0.13 and 0.18 of the peak rate, since
# their games without a cube are longer than cubeful's (5.9M and 5.4M
# games an hour against the 7.4M the episodes assumed).
#
# Money, by tools/sky/contrast.sh with SEEDS="1 2", mgadam less mold (the
# 3 newest checkpoints a seed, paired):
#
#   bench-money  seeds -0.0003 -0.0004  mean -0.0003  95% [-0.0006, -0.0001]
#   bench-mc0    seeds -0.0003 -0.0002  mean -0.0003  95% [-0.0007, +0.0002]
#
# Last checkpoints at score ply 0, all decisions (doubles):
#
#                bench-money      bench-mc0
#   mgadam-s2    0.0088 (0.0045)  0.0056 (0.0025)
#   mgadam-s1    0.0090 (0.0045)  0.0054 (0.0020)
#   mold-s1      0.0093 (0.0045)  0.0056 (0.0018)
#   money0/mold-s2/run/14057347.net, the best money net before:
#                0.0110 (0.0042)  0.0081 (0.0071)
#
# cubeless and dmp, last checkpoints paired with their starts on the
# benchmarks their starts rolled out (bench-cl256, bench-dmp256):
#
#   cl-s1   0.0032 against 0.0063, -0.0032 +/- 0.0004
#   cl-s2   0.0035,                -0.0029 +/- 0.0004
#   dmp-s1  0.0030 against 0.0055, -0.0025 +/- 0.0004
#   dmp-s2  0.0031,                -0.0025 +/- 0.0004
#
# - Money: mgadam is ahead of the best money net before by 0.0022 +/-
#   0.0005 on bench-money and 0.0025 +/- 0.0005 on bench-mc0, 20 and 31%,
#   and its doubles on bench-mc0 lose a third as much. It leads mold by
#   0.0003 on both, the interval excluding 0 on bench-money only: the
#   best cubeful net is as good a money start as the money line, or
#   better, reversing money0's finding with weaker starts.
# - cubeless and dmp: each halves its start's loss, both seeds alike.
#   dmp stopped short of its schedule's end and may gain more.
# - Each rules' best net then rolled out its best benchmark
#   (rollouts/mgadam-money, cl-cubeless, dmp512-dmp; docs/results.md,
#   "Benchmarks"), on which the start of each scores twice its loss.
