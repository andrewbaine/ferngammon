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
#
# Results, 2026-12-01 (tools/sky/score-hours.sh -b s256x2; full output in
# s3://fern-runs/grow256/result-*.txt). Loss at score ply 0, each grown
# arm less s256x2 at 6 training hours, mean of the two seeds, negative
# better; each seed's paired se is 0.0005 to 0.0011:
#
#   bench    s256x2   d        w        wd
#   ref      0.0127   +0.0003  -0.0011  +0.0006
#   cube0    0.0119   +0.0005  -0.0001  +0.0008
#   c3m      0.0124   -0.0000  -0.0011  -0.0002
#
# - At 6 hours no way of growing beats scratch by more than its noise.
#   Widening (w) comes closest: ahead in 5 of 6 seed-bench pairs, by up to
#   9% of the loss on ref and c3m, even on cube0. Deepening (d, wd) is even
#   with scratch or behind it.
# - One checkpoint is a noisy reading. s256x2-s2's last five checkpoints,
#   25k games apart, scored 0.0125, 0.0119, 0.0126, 0.0139 and 0.0130 on
#   ref: a spread as wide as the differences above.
# - Averaged over each run's 5 newest checkpoints (score-hours.sh -k 5),
#   w less s256x2 is -0.0012 on ref, -0.0002 on cube0 and -0.0010 on c3m;
#   d is +0.0000, +0.0004 and -0.0001; wd +0.0002, +0.0011 and +0.0003.
#   Widening's lead survives the averaging on ref and c3m.
# - Corrected 2026-12-01: the ref row first recorded was taken at 5.93 h
#   from a stale local copy of w-s2's timeline (score-hours.sh now
#   refuses one).
# - Growing pays early and the lead fades. On bench-ref at 3 h, w was at
#   0.0139 and 0.0122 against scratch's 0.0151 and 0.0148, and d and wd
#   were about even; by 5 to 6 h scratch had caught up.
# - Small nets are worth more per hour early on: at 2 h p128x2 (0.0158,
#   0.0147) beat s256x2 (0.0170, 0.0171), and p128 and p256 trailed it.
#   p128 played 12M games in 2 h, against s256x2's 1.9M, but it is too
#   narrow, and wd, grown from it, ended worst.
# - A deepened net's identity layer made the steps jump at first: d-s2
#   hit max 4.7 within minutes, then settled. Nothing diverged.
# - Two seeds and one parent budget (2 h) cannot settle it. Worth trying
#   next: w with a 1 h parent, a longer budget, and alpha for the new
#   layer.
