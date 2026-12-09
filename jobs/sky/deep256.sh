# fern at PureTD's 3-layer shape (fg-3vc): each rules' best 512,512 net
# deepened to 512,512,256 by deepen 2 256, a relu layer of 256 before the
# output that sums the last layer's units in groups of one sign of output
# weight, so that it starts computing what its parent did; trained by
# deep3's winning recipe (dlo: alpha 5e-5, adam, batch 1024, 4096 slots,
# set gpu learn, sextet, cosine to 0.1 of alpha), 8 hours on demand, one
# g6.4xlarge a run, two seeds an arm (jobs/runs.tsv says each id):
#
#   arm  id      rules     parent
#   cbf  oscnlr  cubeful   qocrihs1  optsplit2/gadam-s1, 512,512
#   jac  zijkoi  jacoby    tgxspds2  gpurules/mgadam-s2
#   cbl  rqqydw  cubeless  afulmis1  gpurules/cl-s1
#   dmp  wgrofl  dmp       velcfxs1  gpurules/dmp-s1
#
# The cubeful parent is gadam-s1, not deep3's 512,512,512 net, so that the
# arm is a 3-layer net of PureTD's size grown from a 2-layer one, as all
# four are.
#
# Before training, PureTD's 3-layer nets less fern's best, paired, 0-ply
# (all decisions; the cubeful one is small_models' 27a728cf, the stronger
# of PureTD's two 512,512,256 cubeful nets):
#   cubeful vs deep3 dlo-s1 (512,512,512): bench-gadam +0.0016, bench-ref
#     +0.0000, bench-cube0 +0.0006, bench-c3m +0.0001: fern level or ahead
#   jacoby vs mgadam-s2: bench-mgadam -0.0012, bench-money -0.0014,
#     bench-mc0 -0.0009 (+/- 0.0003-0.0005): PureTD ahead
#   cubeless prob5-3l vs cl-s1: bench-cl512 -0.0009, bench-cl256 -0.0003
#   dmp-3l vs dmp-s1: bench-dmp512 +0.0007, bench-dmp256 +0.0006
#
# Episodes end the schedule at 90% of the hours, from each start's games,
# at 512,512's rate times 0.8, between it and 512,512,512's 0.64 by the
# weights a position (+131k to 366k, against +262k): cubeful and jacoby
# 5.8M games an hour, cubeless 4.7M, dmp 4.3M.
#
# Judge each against its parent and PureTD's 3-layer net of its rules, on
# every benchmark of its rules, and on PureTD's and gnubg's own
# benchmarks once fg-7xk makes them:
#
#   score ../runs/bench-mgadam/money.bm puretd:../runs/puretd/cubeful-3l-27a728cf.bin \
#       ../runs/deep256/jac-zijkoi-tgxspds2-d998-x-s1/run/68400000.net
#
#   tools/sky/launch.sh jobs/sky/deep256.sh
EXP=deep256
HIDDEN=512,512,256
ALPHA=5e-5
THREADS=16
SPOT=no
EVERY=100000
G=tools/sky/arm-gpu.yaml
T=set=schedule=cosine+set=schedule=end=0.1+set=slots=4096+set=batch=1024+set=optimizer=adam+set=gpu=learn

ARM_ID="cbf:oscnlr jac:zijkoi cbl:rqqydw dmp:wgrofl"
ARM_LABEL="cbf:cubeful jac:jacoby cbl:cubeless dmp:dmp"
ARM_PARENT="cbf:qocrihs1 jac:tgxspds2 cbl:afulmis1 dmp:velcfxs1"
ARM_RULES="cbf:cubeful jac:jacoby cbl:cubeless dmp:dmp"
ARM_FROM_NET="cbf:optsplit2/gadam-s1/run/35879906.net
jac:gpurules/mgadam-s2/run/26640000.net
cbl:gpurules/cl-s1/run/29350937.net dmp:gpurules/dmp-s1/run/27070609.net"
ARM_GROW="cbf:deepen=2=256 jac:deepen=2=256 cbl:deepen=2=256 dmp:deepen=2=256"
ARM_TRAINING="cbf:$T jac:$T cbl:$T dmp:$T"
ARM_YAML="cbf:$G jac:$G cbl:$G dmp:$G"
# start + 7.2 h at 5.8M, 5.8M, 4.7M and 4.3M games an hour.
ARM_EPISODES="cbf:77639906 jac:68400000 cbl:63190937 dmp:58030609"
RUNS="
cbf-s1 1401 sextet:28800
jac-s1 1401 sextet:28800
cbl-s1 1401 sextet:28800
dmp-s1 1401 sextet:28800
cbf-s2 1402 sextet:28800
jac-s2 1402 sextet:28800
cbl-s2 1402 sextet:28800
dmp-s2 1402 sextet:28800
"
