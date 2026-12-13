# fern at PureTD's 4-layer shape, stage 2: the s1 finals of jobs/sky/
# deep4.sh's 4L arms finished by a short annealed leg, Bellman against
# sextet at equal hours. Launch only once those runs have all ended:
# the nets below are their last checkpoints, which are their episodes
# if the schedule ran out before the hours did. If one stopped on hours
# first, put its newest checkpoint in ARM_FROM_NET and move both its
# legs' episodes by the difference before launching.
#
# PureTD finished its money nets by exact Bellman backups at 0-ply, with
# low, decaying rates (best_models/experimental/small_models/README.md in
# the PureTD repository: 1.8e-5 to 3e-7, then 1.62e-5 to 2.7e-7, adam,
# each leg gated and its best checkpoint kept). The behind-with-back-
# checkers positions where fern trails PureTD most were measured to move
# about twice as fast by Bellman as by sextet in an hour (critical batch
# along their mean gradient, ../runs/money-noise), and overall at 0.8-0.9.
# So the question is whether a Bellman finish beats a sextet finish of the
# same hours and schedule, overall and on that class.
#
#   arm   id      rules     parent    backup
#   cbfb  uocguf  cubeful   lzxbaus1  bellman
#   cbfx  wceuoo  cubeful   lzxbaus1  sextet
#   jacb  tayczg  jacoby    wgntlxs1  bellman
#   jacx  gkebuk  jacoby    wgntlxs1  sextet
#   cblb  ivckup  cubeless  whmppis1  bellman
#   cblx  mlfoun  cubeless  whmppis1  sextet
#   dmpb  uisqis  dmp       pzppkos1  bellman
#   dmpx  yhteqz  dmp       pzppkos1  sextet
#
# Every leg: 4 hours, alpha 1e-5 (twice the parent's final 5e-6) with a
# warmup over its first 10% of games from 0.1 of that, cosine to 0.1
# (1e-6), adam, batch 1024, 4096 slots, set gpu learn, train ply 0. The
# rate is low, so that the restart from an annealed net does not undo it
# (deep3: a fresh 5e-5 costs 1-3 h). Both seeds start from the s1 final;
# the seed changes the dice. PureTD's 1.8e-5 steps once per 256
# positions, fern's per 1024 plies, so its rate is not fern's.
#
# Episodes end the schedule at 90% of the hours: Bellman at the deep256
# 0-ply Bellman rate of its rules times 512,512,256,256's over
# 512,512,256's (0.85 with the cube, 0.87 without), cubeful 1.52M games
# an hour, jacoby 1.61M, cubeless 1.20M, dmp 1.08M; sextet at deep4.sh's.
#
# Judge each b leg less its x leg, paired by seed at equal hours, at
# score ply 0, on every benchmark of its rules, PureTD's included, and
# on the behind-with-back-checkers class of the money benchmarks.
#
#   tools/sky/launch.sh jobs/sky/deep4f.sh
EXP=deep4
HIDDEN=512,512,256,256
ALPHA=1e-5
THREADS=16
EVERY=100000
G=tools/sky/arm-gpu.yaml
T=set=schedule=cosine+set=schedule=end=0.1+set=slots=4096+set=batch=1024+set=optimizer=adam+set=gpu=learn

CBF=deep4/cbf-lzxbau-oscnlrs1-d9988-x-s1/run/113139906.net
JAC=deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net
CBL=deep4/cbl-whmppi-rqqydws1-d9988-x-s1/run/92490937.net
DMP=deep4/dmp-pzppko-wgrofls2-d9988-x-s1/run/84310609.net
ARM_ID="cbfb:uocguf cbfx:wceuoo jacb:tayczg jacx:gkebuk
cblb:ivckup cblx:mlfoun dmpb:uisqis dmpx:yhteqz"
ARM_PARENT="cbfb:lzxbaus1 cbfx:lzxbaus1 jacb:wgntlxs1 jacx:wgntlxs1
cblb:whmppis1 cblx:whmppis1 dmpb:pzppkos1 dmpx:pzppkos1"
ARM_RULES="cbfb:cubeful cbfx:cubeful jacb:jacoby jacx:jacoby
cblb:cubeless cblx:cubeless dmpb:dmp dmpx:dmp"
ARM_FROM_NET="cbfb:$CBF cbfx:$CBF jacb:$JAC jacx:$JAC
cblb:$CBL cblx:$CBL dmpb:$DMP dmpx:$DMP"
# The warmup is a tenth of each leg's games.
ARM_TRAINING="cbfb:$T+set=warmup=550000 cbfx:$T+set=warmup=1770000
jacb:$T+set=warmup=580000 jacx:$T+set=warmup=1850000
cblb:$T+set=warmup=430000 cblx:$T+set=warmup=1470000
dmpb:$T+set=warmup=390000 dmpx:$T+set=warmup=1310000"
ARM_YAML="cbfb:$G cbfx:$G jacb:$G jacx:$G cblb:$G cblx:$G dmpb:$G dmpx:$G"
# Bellman's checkpoints come about 3.3 times as slowly as sextet's.
ARM_EVERY="cbfb:30000 jacb:30000 cblb:30000 dmpb:30000"
# start + 3.6 h: Bellman at 1.52M, 1.61M, 1.20M and 1.08M games an
# hour, sextet at 4.93M, 5.13M, 4.07M and 3.65M.
ARM_EPISODES="cbfb:118639906 cbfx:130839906 jacb:111140000 jacx:123840000
cblb:96790937 cblx:107190937 dmpb:88210609 dmpx:97410609"
RUNS="
cbfb-s1 1901 bellman:14400
cbfx-s1 1901 sextet:14400
jacb-s1 1901 bellman:14400
jacx-s1 1901 sextet:14400
cblb-s1 1901 bellman:14400
cblx-s1 1901 sextet:14400
dmpb-s1 1901 bellman:14400
dmpx-s1 1901 sextet:14400
cbfb-s2 1902 bellman:14400
cbfx-s2 1902 sextet:14400
jacb-s2 1902 bellman:14400
jacx-s2 1902 sextet:14400
cblb-s2 1902 bellman:14400
cblx-s2 1902 sextet:14400
dmpb-s2 1902 bellman:14400
dmpx-s2 1902 sextet:14400
"
