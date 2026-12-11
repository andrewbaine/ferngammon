# Does searching deeper in self-play pay at 512,512,256 (fg-1p1.11)? From
# each rules' best 512,512,256 net (deep256, docs/results.md), three arms
# train on for 4 hours at the parents' final rate, 5e-6 constant, adam,
# batch 1024, set gpu learn, one spot g6.4xlarge (an L4) a run:
#
#   <rules>0  train ply 0, sextet, 4096 slots: the control, deep256's
#             recipe at its floor
#   <rules>1  train ply 1, bellman (the search's backups), 4096 slots
#   <rules>2  train ply 2, bellman, 256 slots, the full filter (8
#             candidates within 0.16): each turn searched two plies deep,
#             cube included, the game following the search's choice
#
#   rules     ids (0, 1, 2)          parent
#   cbf       lyzolb ylhsmy andpgb   oscnlrs1  deep256 cbf s1, 77639906
#   jac       pkkebg smnkzy mxvjuo   zijkois2  deep256 jac s2, 68400000
#   cbl       djxgfi vtllmb aitsxf   rqqydws1  deep256 cbl s1, 63190937
#   dmp       oythwr pyamid mkmvjs   wgrofls2  deep256 dmp s2, 58030609
#
# Both seeds start from the same parent; the seed changes the dice, and
# the three arms of a seed throw the same first dice. 2-ply is fastest
# at 256 slots (tools/sky/ply-rate.yaml: 85 plies/s cubeful at 256 against
# 62 at 1024); batch 1024 still applies, its updates gathered over steps.
# Measured on an L4 (README, "Training at n-ply"), 4 hours is about:
#
#   rules     ply 0     ply 1    ply 2
#   cubeful   23.5M     1.07M    30k
#   jacoby    24.4M     1.13M    33k
#   cubeless  18.3M     1.40M    74k
#   dmp       16.4M     1.07M    57k
#
# Checkpoints about every 15 minutes by ARM_EVERY, so that a spot VM
# taken away loses little and score-hours.sh has 16 points a run.
#
# Judge each arm against its rules' 0-ply arm, paired by seed at equal
# hours, at score ply 0, on fern's best bench of the rules and PureTD's
# (tools/sky/score-hours.sh -b <rules>0), with the take/double split for
# cubeful and jacoby: ../runs/bench-gadam (cubeful), bench-mgadam
# (jacoby), bench-cl512 (cubeless), bench-dmp512 (dmp), and
# ../runs/puretd-bench/<rules>/.
#
#   tools/sky/launch.sh jobs/sky/ply256.sh
EXP=ply256
HIDDEN=512,512,256
ALPHA=5e-6
THREADS=16
EVERY=100000
G=tools/sky/arm-gpu.yaml
T=set=slots=4096+set=batch=1024+set=optimizer=adam+set=gpu=learn
T1=$T+set=train=ply=1
T2=set=slots=256+set=batch=1024+set=optimizer=adam+set=gpu=learn+set=train=ply=2

ARM_ID="cbf0:lyzolb cbf1:ylhsmy cbf2:andpgb
jac0:pkkebg jac1:smnkzy jac2:mxvjuo
cbl0:djxgfi cbl1:vtllmb cbl2:aitsxf
dmp0:oythwr dmp1:pyamid dmp2:mkmvjs"
ARM_PARENT="cbf0:oscnlrs1 cbf1:oscnlrs1 cbf2:oscnlrs1
jac0:zijkois2 jac1:zijkois2 jac2:zijkois2
cbl0:rqqydws1 cbl1:rqqydws1 cbl2:rqqydws1
dmp0:wgrofls2 dmp1:wgrofls2 dmp2:wgrofls2"
ARM_RULES="cbf0:cubeful cbf1:cubeful cbf2:cubeful
jac0:jacoby jac1:jacoby jac2:jacoby
cbl0:cubeless cbl1:cubeless cbl2:cubeless
dmp0:dmp dmp1:dmp dmp2:dmp"
CBF=deep256/cbf-oscnlr-qocrihs1-d998-x-s1/run/77639906.net
JAC=deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/68400000.net
CBL=deep256/cbl-rqqydw-afulmis1-d998-x-s1/run/63190937.net
DMP=deep256/dmp-wgrofl-velcfxs1-d998-x-s2/run/58030609.net
ARM_FROM_NET="cbf0:$CBF cbf1:$CBF cbf2:$CBF jac0:$JAC jac1:$JAC jac2:$JAC
cbl0:$CBL cbl1:$CBL cbl2:$CBL dmp0:$DMP dmp1:$DMP dmp2:$DMP"
ARM_TRAINING="cbf0:$T cbf1:$T1 cbf2:$T2 jac0:$T jac1:$T1 jac2:$T2
cbl0:$T cbl1:$T1 cbl2:$T2 dmp0:$T dmp1:$T1 dmp2:$T2"
ARM_YAML="cbf0:$G cbf1:$G cbf2:$G jac0:$G jac1:$G jac2:$G
cbl0:$G cbl1:$G cbl2:$G dmp0:$G dmp1:$G dmp2:$G"
ARM_EVERY="cbf0:1500000 jac0:1500000 cbl0:1100000 dmp0:1000000
cbf1:70000 jac1:70000 cbl1:90000 dmp1:70000
cbf2:2000 jac2:2000 cbl2:4500 dmp2:3500"
RUNS="
cbf0-s1 1701 sextet:14400
cbf1-s1 1701 bellman:14400
cbf2-s1 1701 bellman:14400
jac0-s1 1701 sextet:14400
jac1-s1 1701 bellman:14400
jac2-s1 1701 bellman:14400
cbl0-s1 1701 sextet:14400
cbl1-s1 1701 bellman:14400
cbl2-s1 1701 bellman:14400
dmp0-s1 1701 sextet:14400
dmp1-s1 1701 bellman:14400
dmp2-s1 1701 bellman:14400
cbf0-s2 1702 sextet:14400
cbf1-s2 1702 bellman:14400
cbf2-s2 1702 bellman:14400
jac0-s2 1702 sextet:14400
jac1-s2 1702 bellman:14400
jac2-s2 1702 bellman:14400
cbl0-s2 1702 sextet:14400
cbl1-s2 1702 bellman:14400
cbl2-s2 1702 bellman:14400
dmp0-s2 1702 sextet:14400
dmp1-s2 1702 bellman:14400
dmp2-s2 1702 bellman:14400
"
