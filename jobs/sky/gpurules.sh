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
