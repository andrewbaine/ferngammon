# Does widening cube0 to 512,512 get past where 256,256 stopped?
#
# finish256 found cube0 (256,256, cubeful, 9.28M games) no better on
# bench-ref after 6 more hours by sextet or Bellman at either rate, and
# grow256 found widening the one growth that helped. Both arms go on from
# cube0's last net, s3://fern-runs/cube0c/cube0-s1/run/9279906.net,
# cubeful, sextet at alpha 0.001, 8 threads on their own on-demand
# c7i.2xlarge, for 8 training hours:
#
#   w512   cube0 widened to 512,512 (widen 512,512), then trained
#   c256   cube0 at 256,256, trained on: the control at equal hours
#
# 512,512 costs about 4 times as much a ply (1,700 plies/s against 7,000
# on a laptop's 4 threads), so w512 plays about a quarter of the games.
# Two seeds.
#
# Judge at score ply 0 on bench-ref first, as README.md's "Benchmarks"
# says, then bench-cube0 and bench-c3m, which cube0's own line made:
# tools/sky/score-hours.sh -k 5 -b c256 grow512 <bench>.
#
#   tools/sky/launch.sh jobs/sky/grow512.sh
EXP=grow512
HIDDEN=256,256
ALPHA=0.001
THREADS=8
RULES=cubeful
FROM=cube0c/cube0-s1/run/9279906.net
EVERY=10000
SPOT=no
ARM_HIDDEN="w512:512,512"
ARM_GROW="w512:widen=512,512"
RUNS="
w512-s1 701 sextet:28800
c256-s1 701 sextet:28800
w512-s2 702 sextet:28800
c256-s2 702 sextet:28800
"
