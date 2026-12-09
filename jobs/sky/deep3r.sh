# deep3's winning recipe on the other rules (fg-t36.3): each rules' best
# 512,512 net deepened to 512,512,512 by deepen 2 and trained as deep3's
# dlo arm was (alpha 5e-5, adam, batch 1024, 4096 slots, set gpu learn,
# sextet, cosine to 0.1 of alpha), 8 hours on demand, one g6.4xlarge a
# run, two seeds an arm (jobs/runs.tsv says each id):
#
#   arm  id      rules     parent
#   jac  oegffl  jacoby    tgxspds2  gpurules/mgadam-s2
#   cbl  ivcsvj  cubeless  afulmis1  gpurules/cl-s1
#   dmp  zowvcw  dmp       velcfxs1  gpurules/dmp-s1
#
# Episodes end the schedule at 90% of the hours, from each start's games,
# at 512,512's rate times 0.64, as deep3's 512,512,512 ran: jacoby 4.6M
# games an hour, cubeless 3.7M, dmp 3.4M (deep256 measured 6.0, 4.5 and
# 4.1M at 512,512,256, which runs at 0.8 of 512,512).
#
# Six runs of 8 h at about $1.33 an hour: about $64. Launched with the
# user's go-ahead, 2026-12-09.
#
# Judge each against its parent and deep256's 512,512,256 arm of its rules
# on every benchmark of its rules, then in play against the parent,
# gnubg 0-ply and PureTD as deep3 did (tools/sky/score-hours.sh,
# tools/sky/contrast.sh).
#
#   tools/sky/launch.sh jobs/sky/deep3r.sh
EXP=deep3r
HIDDEN=512,512,512
ALPHA=5e-5
THREADS=16
SPOT=no
EVERY=100000
G=tools/sky/arm-gpu.yaml
T=set=schedule=cosine+set=schedule=end=0.1+set=slots=4096+set=batch=1024+set=optimizer=adam+set=gpu=learn

ARM_ID="jac:oegffl cbl:ivcsvj dmp:zowvcw"
ARM_LABEL="jac:jacoby cbl:cubeless dmp:dmp"
ARM_PARENT="jac:tgxspds2 cbl:afulmis1 dmp:velcfxs1"
ARM_RULES="jac:jacoby cbl:cubeless dmp:dmp"
ARM_FROM_NET="jac:gpurules/mgadam-s2/run/26640000.net
cbl:gpurules/cl-s1/run/29350937.net dmp:gpurules/dmp-s1/run/27070609.net"
ARM_GROW="jac:deepen=2 cbl:deepen=2 dmp:deepen=2"
ARM_TRAINING="jac:$T cbl:$T dmp:$T"
ARM_YAML="jac:$G cbl:$G dmp:$G"
# start + 7.2 h at 4.6M, 3.7M and 3.4M games an hour.
ARM_EPISODES="jac:59760000 cbl:55990937 dmp:51550609"
RUNS="
jac-s1 1501 sextet:28800
cbl-s1 1501 sextet:28800
dmp-s1 1501 sextet:28800
jac-s2 1502 sextet:28800
cbl-s2 1502 sextet:28800
dmp-s2 1502 sextet:28800
"
