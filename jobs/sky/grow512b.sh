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
