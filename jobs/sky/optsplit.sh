# gpubatch's GPU arms beat the CPU at equal hours, but changed three things
# at once: the optimizer (adam against sgd), the batch (1024 averaged
# against 1) and the hardware. This takes them apart, every arm under the
# same cosine schedule, one factor between any two arms compared:
#
#   arm      hardware        optimizer  slots, batch
#   csgd1    c7i.2xlarge     sgd        1, 1        the recipe until now
#   csgd     c7i.2xlarge     sgd        4096, 1024
#   cadam    c7i.2xlarge     adam       4096, 1024
#   gsgd     g6.4xlarge, L4  sgd        4096, 1024
#   gadam    g6.4xlarge, L4  adam       4096, 1024
#
#   optimizer   cadam against csgd, gadam against gsgd
#   hardware    gadam against cadam, gsgd against csgd: one algorithm, so
#               only the plies an hour differ
#   batch       csgd against csgd1: averaging, and targets up to 3 steps
#               stale
#
# gadam and cadam are one algorithm, so at equal games, not hours, their
# losses should agree to within noise; if not, the GPU learner differs.
#
# Every arm starts from cube0's last net, s3://fern-runs/cube0c/cube0-s1/
# run/9279906.net (256,256 relu tesauro, cubeful, 9.28M games), widened to
# 512,512, and trains cubeful by sextet. Its rates run a cosine from alpha
# down to 0.1 of it over its games, which are set to end about 10% inside
# its hours at its machine's speed, so that every arm finishes its
# schedule. Measured 2026-12-04, 512,512 cubeful sextet: a c7i.2xlarge on
# 8 threads made 3,600 plies/s by sgd at batch 1 (grow512b's w512 3,300 to
# 3,500), 3,400 by sgd at 1024 and 5,000 by adam at 1024 (bench, random
# weights), a g6.4xlarge on 16 threads 81,000 by adam at 1024 (gpubatch).
# About 30 plies a game, so at 90% of the hours:
#
#   2 h   c7i, sgd: 0.75M games; c7i, adam: 1.05M; g6: 17M
#   4 h   twice those
#
# Stage 1 (pilot): every arm at three peak rates, one seed, 2 hours, no
# halving: a rate that diverges is too high, and says so in diverged.
# adam 5e-5, 1e-4 and 2e-4 (gpubatch's best constant rates, 5e-5 at 1024
# and 1e-4 to 2e-4 at 4096, and a schedule can start higher); sgd at 1024
# 0.03, 0.1 and 0.3 (linear scaling from batch 1 at 0.0005 says 0.5, if
# it held); sgd at batch 1 0.0005, 0.001 and 0.002 (0.0005 is grow512b's).
# Stage 2: each arm at its best pilot rate, three seeds, 4 hours.
#
# Judge at score ply 0 on ../runs/bench-ref/cubeful.bm first, then
# bench-cube0 and bench-c3m, at equal training hours: tools/sky/
# score-hours.sh -s 0.5 optsplit <bench>. A run that ends its episodes
# early holds its last net from then on.
#
#   tools/sky/launch.sh jobs/sky/optsplit.sh      # stage 1
EXP=optsplit
HIDDEN=512,512
RULES=cubeful
FROM=cube0c/cube0-s1/run/9279906.net
SPOT=no
EVERY=100000
G=tools/sky/arm-gpu.yaml

# Settings by kind of arm. Each arm's name is <kind>r<rate>, as gadamr1e-4.
SCHED=set=schedule=cosine+set=schedule=end=0.1
BIG=set=slots=4096+set=batch=1024
GADAM=$SCHED+$BIG+set=optimizer=adam+set=gpu=learn
GSGD=$SCHED+$BIG+set=optimizer=sgd+set=gpu=learn
CADAM=$SCHED+$BIG+set=optimizer=adam
CSGD=$SCHED+$BIG+set=optimizer=sgd
CSGD1=$SCHED+set=optimizer=sgd

ARM_HIDDEN= ARM_GROW= ARM_ALPHA= ARM_TRAINING= ARM_YAML= ARM_EPISODES=
ARM_THREADS= ARM_EVERY= ARM_HALVINGS= RUNS=
# arm kind rate training yaml threads episodes(2 h) every
add() {
    a=$1r$3
    ARM_GROW="$ARM_GROW $a:widen=512,512"
    ARM_ALPHA="$ARM_ALPHA $a:$3"
    ARM_TRAINING="$ARM_TRAINING $a:$4"
    [ "$5" = cpu ] || ARM_YAML="$ARM_YAML $a:$5"
    ARM_THREADS="$ARM_THREADS $a:$6"
    ARM_EPISODES="$ARM_EPISODES $a:$7"
    ARM_EVERY="$ARM_EVERY $a:$8"
    ARM_HALVINGS="$ARM_HALVINGS $a:0"
    RUNS="$RUNS
$a-s1 1001 sextet:7200"
}
for r in 5e-5 1e-4 2e-4; do
    add gadam gadam $r "$GADAM" "$G" 16 26279906 500000
    add cadam cadam $r "$CADAM" cpu 8 10329906 50000
done
for r in 0.03 0.1 0.3; do
    add gsgd gsgd $r "$GSGD" "$G" 16 26279906 500000
    add csgd csgd $r "$CSGD" cpu 8 10029906 50000
done
for r in 0.0005 0.001 0.002; do
    add csgd1 csgd1 $r "$CSGD1" cpu 8 10029906 50000
done
