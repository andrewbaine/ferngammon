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

# Results (fg-t36.3), 2026-12-11. All six runs ran to their episodes:
# jacoby in 6.6 and 6.8 h (5.0 and 4.9M games an hour, not the 4.6M
# planned), cubeless 7.3 h, dmp 7.4 and 7.6 h. Final nets, 0-ply loss, all
# decisions (seeds 1, 2), and each paired with deep256's 512,512,256 of
# its rules and seed, 512,512,512 less 512,512,256, and with its parent
# (runs/deep3r/score.sh, score.log, fern f04c010):
#
#   rules     benchmark        loss           less deep256      less parent
#   jacoby    bench-mgadam     0.0032 0.0031  -0.0002 -0.0001   -0.0009 -0.0010
#             bench-money      0.0085 0.0081  +0.0002 -0.0003   -0.0003 -0.0007
#             bench-mc0        0.0049 0.0049  +0.0003 +0.0001   -0.0007 -0.0006
#             puretd-jacoby    0.0027 0.0026  -0.0001 -0.0003   -0.0008 -0.0009
#   cubeless  bench-cl512      0.0023 0.0021  +0.0002 -0.0000   -0.0007 -0.0008
#             bench-cl256      0.0028 0.0030  -0.0001 -0.0000   -0.0004 -0.0002
#             puretd-cubeless  0.0023 0.0022  +0.0002 +0.0000   -0.0005 -0.0006
#   dmp       bench-dmp512     0.0016 0.0016  -0.0002 -0.0000   -0.0005 -0.0005
#             bench-dmp256     0.0028 0.0028  -0.0001 -0.0001   -0.0002 -0.0002
#             puretd-dmp       0.0021 0.0021  -0.0001 -0.0001   -0.0005 -0.0005
#
# Paired errors are 0.0001 to 0.0003 against deep256, and 0.0001 to
# 0.0005 against the parent. All twenty differences from the parent are
# negative, sixteen of them by two errors or more; the four within two
# errors are jacoby s1 on bench-money, cubeless s2 on bench-cl256 and
# both dmp seeds on bench-dmp256. Verdict: depth pays under every rules,
# as for cubeful, but a third layer of 512 is no better than one of 256:
# of the twenty differences from deep256, eighteen are within two errors
# and two are at two errors, one each way (bench-dmp512 s1 -0.0002 and
# puretd-cubeless s1 +0.0002, +/- 0.0001), and the signs are split.
# The narrower layer costs less a ply, so 512,512,256 stays the shape and
# deep256's nets stay listed. Against PureTD's 3-layer net the picture is
# deep256's: PureTD 3L less 512,512,512 at money is -0.0003 / -0.0002
# (+/- 0.0002) on bench-mgadam, -0.0011 / -0.0007 (+/- 0.0006, 0.0005)
# on bench-money, -0.0002 / -0.0003 (+/- 0.0003, 0.0002) on bench-mc0
# and -0.0001 / +0.0000 (+/- 0.0003) on puretd-jacoby: PureTD 3L ahead
# on all three of fern's, each within two errors alone, level on
# PureTD's.
#
# In play, 2026-12-11 (runs/deep3r/match.sh, match.log, fern f04c010):
# paired dice, seed 21, every side at 0-ply; the 512,512,512 net's points
# a game, raw over 40,000 games, adjusted over 10,000 by PureTD's 4-layer
# net of the rules (prob5 for cubeless):
#
#   head to head with deep256's 512,512,256 of the same seed (s1, s2):
#   jacoby    raw -0.010 +0.001 (+/- 0.011)   adjusted +0.0003 +0.0006 (+/- 0.0018)
#   cubeless  raw +0.000 +0.006 (+/- 0.005)   adjusted +0.0005 +0.0004 (+/- 0.0008)
#   dmp       raw +0.002 +0.002 (+/- 0.004)   adjusted +0.0008 +0.0003 (+/- 0.0008)
#
#   jac-s2, cbl-s2 and dmp-s1, raw / adjusted, beside deep256's best
#   (docs/results.md "In play") adjusted:
#   jacoby    gnubg 0-ply  +0.078 / +0.0678   deep256 +0.0679
#             PureTD 4L    -0.031 / -0.0249   deep256 -0.0261
#             PureTD 3L    -0.006 / -0.0114   deep256 -0.0106
#   cubeless  gnubg 0-ply  +0.037 / +0.0361   deep256 +0.0334
#             PureTD 4L    -0.011 / -0.0142   deep256 -0.0141
#             PureTD 3L    -0.011 / -0.0062   deep256 -0.0062
#   dmp       gnubg 0-ply  +0.047 / +0.0388   deep256 +0.0369
#             PureTD 4L    +0.005 / +0.0040   deep256 +0.0038
#             PureTD 3L    +0.022 / +0.0225   deep256 +0.0221
#
# Level in play as on the benchmarks: no head to head is two errors from
# zero. Against gnubg and PureTD each row differs from deep256's by
# less than two errors of the difference (separate matches, each +/-
# 0.0009 to 0.0025): by 0.5 errors or less against PureTD, by 1.3 for dmp
# against gnubg (+0.0388 to +0.0369) and 1.7 for cubeless against gnubg
# (+0.0361 to +0.0334, +/- 0.0011 each). Under money fern still trails
# PureTD's 3-layer net by 0.011 a game adjusted, six errors, whichever
# third layer it has: the gap fg-3vc.2 is about is not the third layer's
# width.
