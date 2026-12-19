# Money by volume: fern's money best trained on for 24 hours under one
# schedule. In play it is -0.0099 +/- 0.0018 a game against PureTD's
# ~250M-episode money net (6afda0f8) and -0.0205 against its current one
# (3aad8855, 6afda0f8 plus 500M exact-Bellman episodes), after about 141M
# games of its own; PureTD's retraining curve stood where fern stands at
# 110M to 130M episodes (docs/results.md, "What PureTD's 4-layer lead is
# made of"). So the question is whether more games, by fern's recipe
# unchanged, close the gap (docs/experiments/money24.md).
#
#   arm  id      rules   parent    what
#   jac  qenqkm  jacoby  wgntlxs1  deep4's money best, 24 h, one schedule
#
# deep4's recipe unchanged: 512,512,256,256, sextet, adam, alpha 5e-5,
# a new cosine to 0.1 of alpha with fresh moments and no warmup
# (docs/experiments/deep3-restart.md), batch 1024, 4096 slots, set gpu
# learn, train ply 0; one spot g6.4xlarge a run, two seeds. The parent
# is the net listed as money's best, whose matches against both PureTD
# nets are measured, not its 4-hour sextet finish (gkebuk s1,
# 123840000): that leg's 18.5M games, at 1e-5 falling to 1e-6, are what
# a new schedule at 5e-5 would undo first.
#
# Episodes end the schedule at 90% of the hours, 21.6 h, at 5.09M games
# an hour, the mean of deep4's four jacoby 512,512,256,256 sextet runs
# from their timeline.tsv (5.01M to 5.14M), which puts the end between
# 21.4 and 21.9 hours. A checkpoint every 250,000 games, about 20 an
# hour, keeps each run near 1 GB.
#
# Judge at score ply 0, paired with the parent, on bench-mgadam,
# bench-money, bench-mc0 and puretd-jacoby every 2 hours, the
# behind-with-2+-back class included; and in play, luck-adjusted, 10,000
# games at 8 and 16 hours and at the final, against the parent and
# PureTD's 6afda0f8 and 3aad8855, as ../runs/gap4l/go.sh plays them.
#
#   tools/sky/launch.sh jobs/sky/money24.sh
EXP=money24
HIDDEN=512,512,256,256
ALPHA=5e-5
THREADS=16
EVERY=250000
G=tools/sky/arm-gpu.yaml
T=set=schedule=cosine+set=schedule=end=0.1+set=slots=4096+set=batch=1024+set=optimizer=adam+set=gpu=learn

ARM_ID="jac:qenqkm"
ARM_PARENT="jac:wgntlxs1"
ARM_RULES="jac:jacoby"
ARM_FROM_NET="jac:deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net"
ARM_TRAINING="jac:$T"
ARM_YAML="jac:$G"
# start + 21.6 h at 5.09M games an hour.
ARM_EPISODES="jac:215280000"
RUNS="
jac-s1 2201 sextet:86400
jac-s2 2202 sextet:86400
"
