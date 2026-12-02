# A money net with the cube at 0-ply: one of two starts, money0-old.sh the
# other. The only money net, s3://fern-runs/money256/c2/money/5500000.net,
# learned the cube at 1-ply, and nets trained so double badly at 0-ply.
#
#   mc0   cube0's last net (cubeful, cube at 0-ply, 9.28M games), trained
#         on under the jacoby rules: it knows the cube; only a gammon with
#         the cube centred changes worth
#   mold  money256's money net, trained on at 0-ply: it knows the rules;
#         its cube must be learned again (money0-old.sh)
#
# Both 256,256, sextet at alpha 0.001, 8 threads on their own on-demand
# c7i.2xlarge, 8 training hours, two seeds. Judged at score ply 0 on the
# money benchmark sampled and rolled out by money256's money net,
# s3://fern-runs/rollouts/money256-money/bench.bm. That benchmark is of
# mold's own line, so it favours mold; a second money benchmark from the
# better of the two is to follow.
#
#   tools/sky/launch.sh jobs/sky/money0-cube0.sh
#   tools/sky/launch.sh jobs/sky/money0-old.sh
EXP=money0
HIDDEN=256,256
ALPHA=0.001
THREADS=8
RULES=jacoby
FROM=cube0c/cube0-s1/run/9279906.net
EVERY=10000
SPOT=no
RUNS="
mc0-s1 801 sextet:28800
mc0-s2 802 sextet:28800
"
