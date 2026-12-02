# Why did cube0 stall? Its loss on bench-cube0 sat near 0.0100 from 3M to
# 8M games, on sextet backup at alpha 0.001. Three causes fit: the targets
# are too noisy for the net's error now (Bellman would help), the rate is
# too high (a lower alpha would help), or 256,256 has no more room (neither
# helps, and the next step is a bigger net).
#
# Every arm goes on from cube0's last net, s3://fern-runs/cube0c/cube0-s1/
# run/9279906.net (256,256 relu tesauro, cubeful, 9.28M games), cubeful, 8
# threads on its own on-demand c7i.2xlarge, for 6 training hours:
#
#   ctl   sextet  at 0.001: cube0 as it was, the control
#   b     bellman at 0.001: exact targets
#   l     sextet  at 0.0005: a lower rate
#   bl    bellman at 0.0005: both
#
# Two seeds, each arm's runs of a seed throwing the same first dice.
#
# Judge them at score ply 0 on ../runs/bench-ref/cubeful.bm first, then
# bench-cube0 and bench-c3m, each arm less ctl paired by seed at equal
# hours (tools/sky/score-hours.sh -b ctl). The decision it feeds:
#
#   b or bl ahead   finish every schedule on bellman
#   l ahead, b not  sextet at a lower rate is enough, and cheaper
#   none ahead      256,256 is spent: widen to 512,512
#
#   tools/sky/launch.sh jobs/sky/finish256.sh
EXP=finish256
HIDDEN=256,256
ALPHA=0.001
THREADS=8
RULES=cubeful
FROM=cube0c/cube0-s1/run/9279906.net
EVERY=10000
SPOT=no
ARM_ALPHA="l:0.0005 bl:0.0005"
RUNS="
ctl-s1 601 sextet:21600
b-s1 601 bellman:21600
l-s1 601 sextet:21600
bl-s1 601 bellman:21600
ctl-s2 602 sextet:21600
b-s2 602 bellman:21600
l-s2 602 sextet:21600
bl-s2 602 bellman:21600
"
#
# Results, 2026-12-02 (tools/sky/score-hours.sh -k 5 -b ctl; full output in
# s3://fern-runs/finish256/result-*.txt). Every run took 6.00 training
# hours on one VM. Loss at score ply 0, each arm less ctl, mean of each
# seed's 5 newest checkpoints, then of the two seeds; each paired
# difference has an se of about 0.0003:
#
#   bench    ctl     b        bl       l
#   ref      0.0096  -0.0001  -0.0001  -0.0001
#   cube0    0.0088  +0.0001  +0.0003  +0.0001
#   c3m      0.0087  -0.0000  +0.0000  -0.0002
#
# - No arm beats the control on any benchmark. Neither exact targets nor
#   a lower rate is what held cube0 back.
# - Bellman ran at about 5,400 plies/s to sextet's 13,000, so b and bl
#   played 3.1M to 3.5M games to ctl's 5.9M to 6.8M, and still came out
#   even: per game it learns more, per hour the same.
# - Against cube0's starting net, 6 more hours gained nothing on ref
#   (+0.0000 to +0.0002 for every run) but 0.0004 to 0.0009 on cube0 and
#   c3m. Those two were rolled out by cube0's own line, so the gain may be
#   the net agreeing with its own rollouts rather than playing better.
#   On the independent benchmark 256,256 is spent: widen to 512,512.
