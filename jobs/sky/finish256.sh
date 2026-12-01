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
