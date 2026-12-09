# Does a third hidden layer pay? The best cubeful net,
# optsplit2/gadam-s1/run/35879906.net (512,512, id qocrih), deepened to
# 512,512,512 by deepen 2, a relu layer of identity weights before the
# output, so that it starts computing what gadam-s1 did; trained 8 more
# hours by the GPU recipe (adam, batch 1024, 4096 slots, set gpu learn,
# sextet, cosine to 0.1 of alpha), on demand, one g6.4xlarge a run, two
# seeds an arm. The arms (jobs/runs.tsv says each id):
#
#   id      shape        alpha  warmup
#   zfjgzs  512,512      1e-4   none     control: gadam-s1 continued
#   dkpbla  512,512,512  1e-4   none
#   gcfzth  512,512,512  5e-5   none
#   oynmfy  512,512,512  2e-4   none
#   vaczhi  512,512,512  1e-4   2M games
#
# The control has the same 8 hours and a fresh schedule, so that depth is
# not credited with what more training of gadam-s1 gives. Deeper nets
# under adam often want a lower rate; a fresh layer and fresh adam
# moments may want a warmup.
#
# Episodes end the schedule at 90% of the hours, from the start's 35.88M
# games: the control at 7.4M games an hour, as at 512,512 before; the
# deep arms at 4.4M, the 512,512 rate over 1.7, the cost of their extra
# 262k weights a position, not yet measured on the GPU. Too low a guess
# ends a schedule early and holds its last net, which score-hours.sh
# scores as such; too high would leave it unannealed, as gpurules' dmp.
#
# Judge at score ply 0 on bench-gadam and bench-ref, each arm less the
# control at equal training hours:
#
#   tools/sky/score-hours.sh -s 1 -b zfjgzs deep3 ../runs/bench-gadam/cubeful.bm
#   SEEDS="1 2" tools/sky/contrast.sh deep3 ../runs/bench-ref/cubeful.bm dkpbla zfjgzs
#
# bench-ref is of another line than every arm; bench-gadam was rolled out
# by their common parent, and favours it.
#
# Chart, every checkpoint on both benchmarks, with a table every 2 hours:
#
#   tools/sky/chart.sh jobs/sky/deep3.sh ../runs/bench-gadam/cubeful.bm \
#       ../runs/bench-ref/cubeful.bm
#
#   tools/sky/launch.sh jobs/sky/deep3.sh
EXP=deep3
HIDDEN=512,512
RULES=cubeful
ALPHA=1e-4
THREADS=16
SPOT=no
EVERY=500000 # launched so; 100000 for new GPU runs (tools/sky/arm.sh)
FROM=optsplit2/gadam-s1/run/35879906.net
G=tools/sky/arm-gpu.yaml
T=set=schedule=cosine+set=schedule=end=0.1+set=slots=4096+set=batch=1024+set=optimizer=adam+set=gpu=learn

ARM_ID="ctl:zfjgzs d:dkpbla dlo:gcfzth dhi:oynmfy dwu:vaczhi"
ARM_LABEL="ctl:512,512=1e-4=(control) d:512,512,512=1e-4 dlo:512,512,512=5e-5 dhi:512,512,512=2e-4 dwu:512,512,512=1e-4=warmup"
ARM_PARENT="ctl:qocrihs1 d:qocrihs1 dlo:qocrihs1 dhi:qocrihs1 dwu:qocrihs1"
ARM_HIDDEN="d:512,512,512 dlo:512,512,512 dhi:512,512,512 dwu:512,512,512"
ARM_GROW="d:deepen=2 dlo:deepen=2 dhi:deepen=2 dwu:deepen=2"
ARM_ALPHA="dlo:5e-5 dhi:2e-4"
ARM_TRAINING="ctl:$T d:$T dlo:$T dhi:$T dwu:$T+set=warmup=2000000"
ARM_YAML="ctl:$G d:$G dlo:$G dhi:$G dwu:$G"
# 35879906 + 7.2 h at 7.4M and at 4.4M games an hour.
ARM_EPISODES="ctl:89159906 d:67559906 dlo:67559906 dhi:67559906 dwu:67559906"
RUNS="
ctl-s1 1301 sextet:28800
d-s1 1301 sextet:28800
dlo-s1 1301 sextet:28800
dhi-s1 1301 sextet:28800
dwu-s1 1301 sextet:28800
ctl-s2 1302 sextet:28800
d-s2 1302 sextet:28800
dlo-s2 1302 sextet:28800
dhi-s2 1302 sextet:28800
dwu-s2 1302 sextet:28800
"

# Results, 2026-12-08. All ten runs ran to their episodes: the 512,512,512
# arms 67559906 games in 6.7-6.9 h (4.6M games/h), ctl 89159906 in 7.0-7.2 h.
# Every arm, ctl included, lost ground in its first hour: each restarted the
# schedule at full rate with fresh adam moments from a net annealed to 1e-5.
#
# Final nets, 0-ply loss, all decisions (seeds 1, 2):
#   arm   bench-gadam     bench-ref
#   start 0.0041          0.0069         (optsplit2/gadam-s1 35879906)
#   ctl   0.0037 0.0039   0.0071 0.0071  512,512 barely moved
#   d     0.0031 0.0031   0.0064 0.0066
#   dlo   0.0030 0.0032   0.0064 0.0064
#   dhi   0.0033 0.0034   0.0065 0.0061
#   dwu   0.0033 0.0030   0.0066 0.0065
#
# contrast.sh SEEDS="1 2", arm less ctl, mean and 95% interval (t, 1 df):
#   bench-gadam: d -0.0007 [-0.0020, +0.0006]  dlo -0.0006 [-0.0028, +0.0015]
#                dhi -0.0005 [-0.0020, +0.0010]  dwu -0.0007 [-0.0014, -0.0001]
#   bench-ref:   d -0.0007 [-0.0028, +0.0015]  dlo -0.0007 [-0.0009, -0.0005]
#                dhi -0.0008 [-0.0017, +0.0000]  dwu -0.0006 [-0.0008, -0.0004]
# Eight seed pairs out of eight are 0.0004-0.0009 below ctl on both
# benchmarks; the wide intervals are two seeds' t at 1 df, not disagreement.
# Each final 512,512,512 net paired with the start: -0.0007 to -0.0011
# (+/- 0.0003) on bench-gadam, -0.0003 to -0.0008 on bench-ref.
#
# Verdict: the third layer pays, about 20% less loss than 512,512 trained
# as long, on 40% fewer games. Rate and warmup hardly matter; 5e-5 (dlo) is
# the safe pick. dlo-s1, cbf-gcfzth-qocrihs1-d999-x-s1/run/67559906.net,
# is the new best cubeful net (docs/results.md): against its parent -0.0011
# +/- 0.0003 bench-gadam, -0.0005 +/- 0.0002 bench-ref, -0.0006 +/- 0.0003
# bench-cube0, -0.0011 +/- 0.0004 bench-c3m.
#
# In play (fg-t36.4), 2026-12-09: match, cubeful, 40,000 games, paired
# dice, seed 21, every side at 0-ply, fern 2c8a693; the row's net's points
# a game, each +/- 0.012 to 0.013 (s1, s2):
#   arm   vs ctl, same seed   vs start         vs gnubg 0-ply
#   ctl   -                   -0.002 -0.014    +0.065 +0.057
#   d     +0.019 +0.013       +0.011 +0.016    +0.058 +0.069
#   dlo   +0.008 +0.021       +0.008 +0.008    +0.079 +0.082
#   dhi   +0.032 +0.040       +0.031 +0.025    +0.095 +0.069
#   dwu   +0.026 +0.018       +0.018 +0.007    +0.069 +0.087
#   start                                      +0.053 (gadam-s3 +0.054)
# Every deep net is ahead of ctl and of the start in all 16 games of
# them; ctl is level with the start. Averaged over arms and seeds, deep
# less ctl is +0.022 (+/- about 0.004), as the benchmarks have it. dhi
# plays best though its benchmark losses were the highest: dhi less dlo
# head to head is +0.013 and +0.005 (+/- 0.012), level within errors, so
# dlo-s1 stays the listed net. Against PureTD (puretd:<export>):
#   dlo-s1  -0.024 cubeful-4l   +0.032 cubeful-3l
#   dhi-s1  -0.017 cubeful-4l
#   start   -0.041 cubeful-4l   -0.003 cubeful-3l   (gadam-s3 -0.055, +0.026)
# and dlo-s1 against gnubg at 1-ply -0.038 +/- 0.026 over 10,000 games.
# The third layer closes about half of the start's gap to PureTD's 4-layer
# net in play, and puts fern ahead of its 3-layer one. Logs:
# runs/deep3/match.log, match2.log, match3.log.
