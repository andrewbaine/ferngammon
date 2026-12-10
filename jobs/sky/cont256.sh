# Going on from an annealed net (fg-1p1.10, fg-rr3): the deep256
# 512,512,256 finals of cubeful and cubeless, which ended their cosine at
# 0.1 of 5e-5, continued 8 hours more by the same recipe at a lower peak,
# 2e-5, with a warmup of 2M games, cosine to 0.1 again. Both seeds start
# from the s1 final, as deep3's arms all started from gadam-s1; the seed
# changes the dice. fg-rr3 found a fresh schedule at full rate from an
# annealed parent raises its loss for 1-3 h; this asks whether a gentler
# restart turns the extra hours into gain. The arms (jobs/runs.tsv):
#
#   arm  id      rules     parent
#   cbf  ztainp  cubeful   oscnlrs1  deep256 cbf s1, 77639906 games, 7.12 h
#   cbl  bjezmm  cubeless  rqqydws1  deep256 cbl s1, 63190937 games, 7.50 h
#
# The control is long256 (fg-1p1.2): the same 512,512 parents deepened and
# trained 16 h by one 2x schedule. These runs' timelines start at 0, so
# add the parent's hours to compare at equal total hours. Episodes end the
# schedule at 7.2 h, at deep256's measured 5.87M (cbf) and 4.51M (cbl)
# games an hour.
#
# Judge at score ply 0, paired, against the parent final and long256 at
# equal total hours, on ../runs/puretd-bench/<rules>/<rules>.bm and fern's
# best bench of the rules (bench-gadam, bench-cl512).
#
#   tools/sky/launch.sh jobs/sky/cont256.sh
EXP=cont256
HIDDEN=512,512,256
ALPHA=2e-5
THREADS=16
SPOT=no
EVERY=100000
G=tools/sky/arm-gpu.yaml
T=set=schedule=cosine+set=schedule=end=0.1+set=slots=4096+set=batch=1024+set=optimizer=adam+set=gpu=learn+set=warmup=2000000

ARM_ID="cbf:ztainp cbl:bjezmm"
ARM_LABEL="cbf:cubeful cbl:cubeless"
ARM_PARENT="cbf:oscnlrs1 cbl:rqqydws1"
ARM_RULES="cbf:cubeful cbl:cubeless"
ARM_FROM_NET="cbf:deep256/cbf-oscnlr-qocrihs1-d998-x-s1/run/77639906.net
cbl:deep256/cbl-rqqydw-afulmis1-d998-x-s1/run/63190937.net"
ARM_TRAINING="cbf:$T cbl:$T"
ARM_YAML="cbf:$G cbl:$G"
# start + 7.2 h at 5.87M and 4.51M games an hour.
ARM_EPISODES="cbf:119903906 cbl:95662937"
RUNS="
cbf-s1 1601 sextet:28800
cbl-s1 1601 sextet:28800
cbf-s2 1602 sextet:28800
cbl-s2 1602 sextet:28800
"
