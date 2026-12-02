# A money net with the cube at 0-ply: the other start, money0-cube0.sh the
# first, which says what both are for.
EXP=money0
HIDDEN=256,256
ALPHA=0.001
THREADS=8
RULES=jacoby
FROM=money256/c2/money/5500000.net
EVERY=10000
SPOT=no
RUNS="
mold-s1 801 sextet:28800
mold-s2 802 sextet:28800
"
