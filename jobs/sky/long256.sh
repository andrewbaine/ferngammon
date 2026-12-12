# deep256 at twice the length: does a longer schedule close the gap to
# PureTD's 3-layer nets? Scoring deep256's checkpoints over its runs
# found the last 2 hours, the cosine's tail, bought 0.0000-0.0002,
# which cannot say what more steps at a high rate would reach. These arms are
# deep256's cubeful and cubeless arms with nothing changed but the
# length: the same parents deepened by deepen 2 256, the same recipe
# (alpha 5e-5, adam, batch 1024, 4096 slots, set gpu learn, sextet,
# cosine to 0.1 of alpha), the same seeds, one g6.4xlarge on demand a
# run, 16 hours rather than 8 (jobs/runs.tsv says each id):
#
#   arm  id      rules     parent
#   cbf  mxtcpl  cubeful   qocrihs1  optsplit2/gadam-s1, 512,512
#   cbl  zobrca  cubeless  afulmis1  gpurules/cl-s1
#
# Episodes end the schedule at 90% of the hours, from each start's
# games, at deep256's planned rates: cubeful 5.8M games an hour,
# cubeless 4.7M, twice deep256's episodes past the start. deep256
# measured 5.7-5.9M and 4.5M, which puts the end at 14.2 to 15.0 hours,
# inside the 16.
#
# Four runs of about 15 h at about $1.33 an hour: about $80. Launched
# with the user's go-ahead, 2026-12-10.
#
# Judge each paired at 0-ply against deep256's run of the same arm and
# seed, at its end and at equal hours (timeline.tsv), on PureTD's
# benchmark of its rules (../runs/puretd-bench/) and on fern's, and
# against PureTD's 3-layer net of its rules (tools/sky/score-hours.sh).
#
#   tools/sky/launch.sh jobs/sky/long256.sh
EXP=long256
HIDDEN=512,512,256
ALPHA=5e-5
THREADS=16
SPOT=no
EVERY=100000
G=tools/sky/arm-gpu.yaml
T=set=schedule=cosine+set=schedule=end=0.1+set=slots=4096+set=batch=1024+set=optimizer=adam+set=gpu=learn

ARM_ID="cbf:mxtcpl cbl:zobrca"
ARM_LABEL="cbf:cubeful cbl:cubeless"
ARM_PARENT="cbf:qocrihs1 cbl:afulmis1"
ARM_RULES="cbf:cubeful cbl:cubeless"
ARM_FROM_NET="cbf:optsplit2/gadam-s1/run/35879906.net
cbl:gpurules/cl-s1/run/29350937.net"
ARM_GROW="cbf:deepen=2=256 cbl:deepen=2=256"
ARM_TRAINING="cbf:$T cbl:$T"
ARM_YAML="cbf:$G cbl:$G"
# start + 14.4 h at 5.8M and 4.7M games an hour.
ARM_EPISODES="cbf:119399906 cbl:97030937"
RUNS="
cbf-s1 1401 sextet:57600
cbl-s1 1401 sextet:57600
cbf-s2 1402 sextet:57600
cbl-s2 1402 sextet:57600
"
