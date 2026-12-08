# Does a third hidden layer pay? The best cubeful net,
# optsplit2/gadam-s1/run/35879906.net (512,512, id qocrih), deepened to
# 512,512,512 by deepen 2, a relu layer of identity weights before the
# output, so that it starts computing what gadam-s1 did; trained 8 more
# hours by the GPU recipe (adam, batch 1024, 4096 slots, set gpu learn,
# sextet, cosine to 0.1 of alpha), on demand, one g6.4xlarge a run, two
# seeds an arm. The arms (jobs/runs.tsv says each id):
#
#   id      shape        alpha  warmup
#   zfjgzs  512,512      1e-4   none     control: gadam-s1 continued
#   dkpbla  512,512,512  1e-4   none
#   gcfzth  512,512,512  5e-5   none
#   oynmfy  512,512,512  2e-4   none
#   vaczhi  512,512,512  1e-4   2M games
#
# The control has the same 8 hours and a fresh schedule, so that depth is
# not credited with what more training of gadam-s1 gives. Deeper nets
# under adam often want a lower rate; a fresh layer and fresh adam
# moments may want a warmup.
#
# Episodes end the schedule at 90% of the hours, from the start's 35.88M
# games: the control at 7.4M games an hour, as at 512,512 before; the
# deep arms at 4.4M, the 512,512 rate over 1.7, the cost of their extra
# 262k weights a position, not yet measured on the GPU. Too low a guess
# ends a schedule early and holds its last net, which score-hours.sh
# scores as such; too high would leave it unannealed, as gpurules' dmp.
#
# Judge at score ply 0 on bench-gadam and bench-ref, each arm less the
# control at equal training hours:
#
#   tools/sky/score-hours.sh -s 1 -b zfjgzs deep3 ../runs/bench-gadam/cubeful.bm
#   SEEDS="1 2" tools/sky/contrast.sh deep3 ../runs/bench-ref/cubeful.bm dkpbla zfjgzs
#
# bench-ref is of another line than every arm; bench-gadam was rolled out
# by their common parent, and favours it.
#
# Chart, every checkpoint on both benchmarks, with a table every 2 hours:
#
#   tools/sky/chart.sh jobs/sky/deep3.sh ../runs/bench-gadam/cubeful.bm \
#       ../runs/bench-ref/cubeful.bm
#
#   tools/sky/launch.sh jobs/sky/deep3.sh
EXP=deep3
HIDDEN=512,512
RULES=cubeful
ALPHA=1e-4
THREADS=16
SPOT=no
EVERY=500000 # launched so; 100000 for new GPU runs (tools/sky/arm.sh)
FROM=optsplit2/gadam-s1/run/35879906.net
G=tools/sky/arm-gpu.yaml
T=set=schedule=cosine+set=schedule=end=0.1+set=slots=4096+set=batch=1024+set=optimizer=adam+set=gpu=learn

ARM_ID="ctl:zfjgzs d:dkpbla dlo:gcfzth dhi:oynmfy dwu:vaczhi"
ARM_LABEL="ctl:512,512=1e-4=(control) d:512,512,512=1e-4 dlo:512,512,512=5e-5 dhi:512,512,512=2e-4 dwu:512,512,512=1e-4=warmup"
ARM_PARENT="ctl:qocrihs1 d:qocrihs1 dlo:qocrihs1 dhi:qocrihs1 dwu:qocrihs1"
ARM_HIDDEN="d:512,512,512 dlo:512,512,512 dhi:512,512,512 dwu:512,512,512"
ARM_GROW="d:deepen=2 dlo:deepen=2 dhi:deepen=2 dwu:deepen=2"
ARM_ALPHA="dlo:5e-5 dhi:2e-4"
ARM_TRAINING="ctl:$T d:$T dlo:$T dhi:$T dwu:$T+set=warmup=2000000"
ARM_YAML="ctl:$G d:$G dlo:$G dhi:$G dwu:$G"
# 35879906 + 7.2 h at 7.4M and at 4.4M games an hour.
ARM_EPISODES="ctl:89159906 d:67559906 dlo:67559906 dhi:67559906 dwu:67559906"
RUNS="
ctl-s1 1301 sextet:28800
d-s1 1301 sextet:28800
dlo-s1 1301 sextet:28800
dhi-s1 1301 sextet:28800
dwu-s1 1301 sextet:28800
ctl-s2 1302 sextet:28800
d-s2 1302 sextet:28800
dlo-s2 1302 sextet:28800
dhi-s2 1302 sextet:28800
dwu-s2 1302 sextet:28800
"
