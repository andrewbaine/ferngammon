# Pilot: is growing a net by Net2Net (widen, deepen) a cheaper way to a
# good 256,256 net than training it from scratch, at equal training hours?
#
# Every arm ends as a 256,256 relu tesauro net trained cubeful with sextet
# backup at alpha 0.001 (as cube0c's cubeful stage), 8 threads on its own
# on-demand c7i.2xlarge, for 6 training hours in all:
#
#   s256x2   256,256 from random weights for 6 h: the control
#   p128     128 from random weights for 2 h, the parent of wd
#   wd       p128's net, widen 256 then deepen 1, for 4 h more
#   p256     256 from random weights for 2 h, the parent of d
#   d        p256's net, deepen 1, for 4 h more: deepening alone
#   p128x2   128,128 from random weights for 2 h, the parent of w
#   w        p128x2's net, widen 256,256, for 4 h more: widening alone
#
# A grown arm waits on its VM for its parent of the same seed, then goes on
# from the parent's last checkpoint and training time (tools/sky/arm.sh,
# FROM_RUN), so its timeline.tsv counts the parent's 2 h and its own 4 h:
# the arms compare at equal hours from start to finish. Two seeds; the
# same seed gives each scratch arm its own starting weights, as the widths
# differ, and the same dice.
#
# Judge them at score ply 0 on ../runs/bench-ref/cubeful.bm, which no arm
# made, by score-run of each arm's checkpoints at equal hours, and by the
# paired score of each grown arm's last net against s256x2's of its seed.
#
#   tools/sky/launch.sh jobs/sky/grow256.sh
EXP=grow256
HIDDEN=256,256
ALPHA=0.001
THREADS=8
RULES=cubeful
EVERY=25000
SPOT=no
ARM_HIDDEN="p128:128 p256:256 p128x2:128,128"
ARM_FROM="wd:p128 d:p256 w:p128x2"
ARM_GROW="wd:widen=256+deepen=1 d:deepen=1 w:widen=256,256"
RUNS="
s256x2-s1 501 sextet:21600
p128-s1 501 sextet:7200
wd-s1 501 sextet:21600
p256-s1 501 sextet:7200
d-s1 501 sextet:21600
p128x2-s1 501 sextet:7200
w-s1 501 sextet:21600
s256x2-s2 502 sextet:21600
p128-s2 502 sextet:7200
wd-s2 502 sextet:21600
p256-s2 502 sextet:7200
d-s2 502 sextet:21600
p128x2-s2 502 sextet:7200
w-s2 502 sextet:21600
"
