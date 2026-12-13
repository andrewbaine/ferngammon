# Stability check for the mean of the 1- and 2-ply targets: repeat only
# ply256's two dmp2 seeds from the same parent, using its original 0-ply
# controls. A cubeful check is a separate launch, conditional on DMP.
EXP=ply256-mean
HIDDEN=512,512,256
ALPHA=5e-6
THREADS=16
EVERY=3500
ARM_ID=dmp2:vhzqkl
ARM_PARENT=dmp2:wgrofls2
ARM_RULES=dmp2:dmp
ARM_FROM_NET=dmp2:deep256/dmp-wgrofl-velcfxs1-d998-x-s2/run/58030609.net
ARM_TRAINING=dmp2:set=slots=256+set=batch=1024+set=optimizer=adam+set=gpu=learn+set=train=ply=2
ARM_YAML=dmp2:tools/sky/arm-gpu.yaml
RUNS="
dmp2-s1 1701 bellman:14400
dmp2-s2 1702 bellman:14400
"
