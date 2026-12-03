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
#
# Results, 2026-12-03 (score-hours.sh -k 5 -b c256; s3://fern-runs/
# grow512/result-*.txt). w512-s2 diverged three times at alpha 0.001, at
# 13 min, on its first resume, and at 7.13 h, which used up arm.yaml's two
# restarts on errors and stopped it there; no diverged update was saved.
# So the verdict is at 7.13 h, the last hour both seeds reached. Loss at
# score ply 0, w512 less c256, mean of each seed's 5 newest checkpoints,
# then of the two seeds; each paired se about 0.0003:
#
#   bench    c256    w512 less c256
#   ref      0.0096  -0.0004 (seeds -0.0006, -0.0003)
#   cube0    0.0089  -0.0002
#   c3m      0.0089  +0.0000
#
# - Widening helps a little on bench-ref, the benchmark to judge by: both
#   seeds ahead, about 4%, and w512 scored below c256 at every hour from
#   2 on. On cube0's own two benchmarks it is even.
# - It is a small gain for 3 times the cost a ply: w512 played 2.0M to
#   2.4M games to c256's 7.1M. At its speed it is still learning; c256 is
#   not (0.0093 to 0.0100 throughout, as in finish256).
# - The doubles are alike (0.0035 to 0.0040 on ref); the gain is in
#   checker play, 0.0100 and 0.0102 against 0.0105 and 0.0106.
# - A widened 512,512 net is near the edge of stability at 0.001. Train
#   one at 0.0005, or halve alpha on a divergence as stages.sh does.
