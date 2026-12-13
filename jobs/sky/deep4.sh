# fern at PureTD's 4-layer shape, stage 1: each rules' best 512,512,256
# net (deep256's) deepened to 512,512,256,256 by deepen 3 256, a relu
# layer of 256 with identity weights and zero biases, so the grown net
# starts with exactly its parent's values (checked 2026-12-13: paired
# score of parent against grown, 0-ply, differ 0 and +0.0000 on all four
# rules' best benchmarks); trained by deep256's recipe unchanged (alpha
# 5e-5, adam, batch 1024, 4096 slots, set gpu learn, sextet, cosine to
# 0.1 of alpha, no warmup), 8 hours, one spot g6.4xlarge a run, two
# seeds an arm (jobs/runs.tsv says each id):
#
#   arm   id      rules     parent    what
#   cbf   lzxbau  cubeful   oscnlrs1  4L, deep256 cbf s1, 77639906 games
#   jac   wgntlx  jacoby    zijkois2  4L, deep256 jac s2, 68400000
#   cbl   whmppi  cubeless  rqqydws1  4L, deep256 cbl s1, 63190937
#   dmp   pzppko  dmp       wgrofls2  4L, deep256 dmp s2, 58030609
#   jac3  yfumjc  jacoby    zijkois2  3L control: the same, not deepened
#   cbl3  ofnpoe  cubeless  rqqydws1  3L control: the same, not deepened
#
# The 3L controls ask whether a 4L gain is the layer or the hours, on the
# two rules where PureTD leads: deep3 found the 512,512,512 layer was the
# gain, not the extra training, but its parents had not been annealed.
# Both 4L and control restart a cosine at 5e-5 from parents annealed to
# 5e-6, which deep3 found raises the loss for 1-3 h before it falls, so
# the pair is fair and the 4L arm's first hours are not its verdict.
#
# Episodes end the schedule at 90% of the hours, from each start's games,
# at deep256's measured 0-ply sextet rate of its rules (README, "Training
# at n-ply") times 512,512,256,256's sextet rate over 512,512,256's
# (README, gpu learn by shape): 0.84 with the cube, 0.89 without. So
# cubeful 4.93M games an hour, jacoby 5.13M, cubeless 4.07M, dmp 3.65M;
# the 3L controls at 6.11M and 4.57M.
#
# Stage 2, jobs/sky/deep4f.sh, finishes the s1 runs of the 4L arms by
# Bellman and by sextet; launch it once these have all ended.
#
# Judge each 4L arm at score ply 0, paired, against its parent, its 3L
# control (jac, cbl) at equal hours and PureTD's 4-layer net of its
# rules, on every benchmark of its rules, PureTD's included:
#
#   score ../runs/bench-mgadam/money.bm puretd:../runs/puretd/cubeful-4l.bin \
#       ../runs/deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net
#
#   tools/sky/launch.sh jobs/sky/deep4.sh
EXP=deep4
HIDDEN=512,512,256,256
ALPHA=5e-5
THREADS=16
EVERY=100000
G=tools/sky/arm-gpu.yaml
T=set=schedule=cosine+set=schedule=end=0.1+set=slots=4096+set=batch=1024+set=optimizer=adam+set=gpu=learn

CBF=deep256/cbf-oscnlr-qocrihs1-d998-x-s1/run/77639906.net
JAC=deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/68400000.net
CBL=deep256/cbl-rqqydw-afulmis1-d998-x-s1/run/63190937.net
DMP=deep256/dmp-wgrofl-velcfxs1-d998-x-s2/run/58030609.net
ARM_ID="cbf:lzxbau jac:wgntlx cbl:whmppi dmp:pzppko jac3:yfumjc cbl3:ofnpoe"
ARM_PARENT="cbf:oscnlrs1 jac:zijkois2 cbl:rqqydws1 dmp:wgrofls2
jac3:zijkois2 cbl3:rqqydws1"
ARM_RULES="cbf:cubeful jac:jacoby cbl:cubeless dmp:dmp
jac3:jacoby cbl3:cubeless"
ARM_HIDDEN="jac3:512,512,256 cbl3:512,512,256"
ARM_FROM_NET="cbf:$CBF jac:$JAC cbl:$CBL dmp:$DMP jac3:$JAC cbl3:$CBL"
ARM_GROW="cbf:deepen=3=256 jac:deepen=3=256 cbl:deepen=3=256
dmp:deepen=3=256"
ARM_TRAINING="cbf:$T jac:$T cbl:$T dmp:$T jac3:$T cbl3:$T"
ARM_YAML="cbf:$G jac:$G cbl:$G dmp:$G jac3:$G cbl3:$G"
# start + 7.2 h at 4.93M, 5.13M, 4.07M and 3.65M games an hour (4L),
# 6.11M and 4.57M (3L).
ARM_EPISODES="cbf:113139906 jac:105340000 cbl:92490937 dmp:84310609
jac3:112390000 cbl3:96090937"
RUNS="
cbf-s1 1801 sextet:28800
jac-s1 1801 sextet:28800
cbl-s1 1801 sextet:28800
dmp-s1 1801 sextet:28800
cbf-s2 1802 sextet:28800
jac-s2 1802 sextet:28800
cbl-s2 1802 sextet:28800
dmp-s2 1802 sextet:28800
jac3-s1 1801 sextet:28800
cbl3-s1 1801 sextet:28800
jac3-s2 1802 sextet:28800
cbl3-s2 1802 sextet:28800
"
