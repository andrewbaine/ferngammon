# The cubeful half of ply256-mean.sh: repeat ply256's two cbf2 seeds from
# the same parent, with the mean of the 1- and 2-ply backups as the target
# for the value and for the cube. Judge against ply256's 0-ply controls,
# cbf0 (lyzolb). Its own file, so that launching it leaves the DMP arms be.
#
#   tools/sky/launch.sh jobs/sky/ply256-mean-cbf.sh
EXP=ply256-mean
HIDDEN=512,512,256
ALPHA=5e-6
THREADS=16
EVERY=2000
ARM_ID=cbf2:cnjfml
ARM_PARENT=cbf2:oscnlrs1
ARM_RULES=cbf2:cubeful
ARM_FROM_NET=cbf2:deep256/cbf-oscnlr-qocrihs1-d998-x-s1/run/77639906.net
ARM_TRAINING=cbf2:set=slots=256+set=batch=1024+set=optimizer=adam+set=gpu=learn+set=train=ply=2
ARM_YAML=cbf2:tools/sky/arm-gpu.yaml
RUNS="
cbf2-s1 1701 bellman:14400
cbf2-s2 1702 bellman:14400
"
