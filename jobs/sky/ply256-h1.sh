# 2-ply play trained toward the free 1-ply backup H1 (E1 for the cube),
# which is 0-ply's Bellman backup: so only the play is 2-ply's. Repeats
# ply256's dmp2 seeds from the same parent, as ply256-mean.sh does with
# the mean target, so that it is paired with the same 0-ply controls and
# beside the mean and H2 arms (docs/experiments/ply256.md).
EXP=ply256-h1
HIDDEN=512,512,256
ALPHA=5e-6
THREADS=16
EVERY=3500
ARM_ID=dmp2:sgnmpg
ARM_PARENT=dmp2:wgrofls2
ARM_RULES=dmp2:dmp
ARM_FROM_NET=dmp2:deep256/dmp-wgrofl-velcfxs1-d998-x-s2/run/58030609.net
ARM_TRAINING=dmp2:set=slots=256+set=batch=1024+set=optimizer=adam+set=gpu=learn+set=train=ply=2+set=train=target=h1
ARM_YAML=dmp2:tools/sky/arm-gpu.yaml
RUNS="
dmp2-s1 1701 bellman:14400
dmp2-s2 1702 bellman:14400
"
