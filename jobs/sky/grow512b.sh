# grow512 again, for longer and at a safer rate: does 512,512's small lead
# on bench-ref grow with time?
#
# grow512 widened cube0 (256,256, cubeful, 9.28M games) to 512,512 and
# trained it 8 hours at alpha 0.001: about 4% better than cube0 trained on
# at 256,256, on bench-ref, at 7.13 h, and still learning. One seed
# diverged three times at that rate. So both arms here train at 0.0005,
# for 16 hours, and tools/sky/arm.sh halves alpha if one diverges anyway.
#
#   w512   cube0 widened to 512,512, then trained
#   c256   cube0 at 256,256, trained on: the control at equal hours
#
# From s3://fern-runs/cube0c/cube0-s1/run/9279906.net, cubeful, sextet, 8
# threads on its own on-demand c7i.2xlarge, two seeds.
#
# Judge at score ply 0 on bench-ref first, then bench-cube0 and bench-c3m:
# tools/sky/score-hours.sh -k 5 -b c256 grow512b <bench>.
#
#   tools/sky/launch.sh jobs/sky/grow512b.sh
EXP=grow512b
HIDDEN=256,256
ALPHA=0.0005
THREADS=8
RULES=cubeful
FROM=cube0c/cube0-s1/run/9279906.net
EVERY=10000
SPOT=no
HALVINGS=3
ARM_HIDDEN="w512:512,512"
ARM_GROW="w512:widen=512,512"
RUNS="
w512-s1 711 sextet:57600
c256-s1 711 sextet:57600
w512-s2 712 sextet:57600
c256-s2 712 sextet:57600
"
#
# Results, 2026-12-04 (score-hours.sh -k 5 -b c256; s3://fern-runs/
# grow512b/result-*.txt). Every run took 16.00 training hours on one VM,
# with no divergence at 0.0005. w512 less c256, mean of each seed's 5
# newest checkpoints, then of the two seeds; each paired se about 0.0004:
#
#   bench    c256    w512 less c256
#   ref      0.0094  -0.0006 (seeds -0.0006, -0.0007)
#   cube0    0.0087  -0.0001
#   c3m      0.0087  -0.0004
#
# Each run's checkpoint at 16 hours less cube0c/cube0-s1/run/9279906.net,
# where both started, paired:
#
#   net                              ref               cube0             c3m
#   grow512b/w512-s1/run/14512311    -0.0007 +/- 0.0004 -0.0008 +/- 0.0004 -0.0011 +/- 0.0004
#   grow512b/w512-s2/run/14549886    -0.0006 +/- 0.0004 -0.0012 +/- 0.0005 -0.0009 +/- 0.0005
#
# - 512,512 is better: on bench-ref, the benchmark to judge by, both seeds
#   lead c256 at equal hours and lead cube0 itself, about 7%. w512 scored
#   below c256 at every 2-hour mark from 4 on; c256 stayed at 0.0092 to
#   0.0097 throughout, as in finish256.
# - The gain is in checker play: doubles on bench-ref are 0.0037 and
#   0.0035, against cube0's 0.0038.
# - It costs about 3 times as much a ply in training and in play: w512
#   played 5.2M games in 16 hours to c256's 16M to 18.6M.
# - w512-s1 and w512-s2 are alike: s1 less s2 -0.0001 +/- 0.0002 on ref,
#   +0.0004 +/- 0.0004 on cube0, -0.0002 +/- 0.0005 on c3m.
