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

# Results of stage 1, 2026-12-04 (tools/sky/score-hours.sh -s 0.5 optsplit
# ../runs/bench-ref/cubeful.bm). Loss at score ply 0 on bench-ref, the mean
# of each run's last 3 checkpoints, its games an hour, and the schedule's
# factor it ended at (0.1 is the schedule's end):
#
#   gadam  5e-5 0.0079  1e-4 0.0073  2e-4 0.0075     7.4M/h   x0.13
#   gsgd   0.03 0.0092  0.1  0.0093  0.3  0.0089     7.4M/h   x0.13
#   cadam  5e-5 0.0089  1e-4 0.0090  2e-4 0.0089     0.4-0.6M/h
#   csgd   0.03 0.0097  0.1  0.0095  0.3  0.0101     0.45-0.48M/h
#   csgd1  5e-4 0.0096  1e-3 0.0093  2e-3 diverged   0.27-0.37M/h
#
# Paired on the same decisions, last checkpoint against last:
#
#   optimizer, GPU   gadam 1e-4 less gsgd 0.3    -0.0016 +/- 0.0005
#   optimizer, CPU   cadam 5e-5 less csgd 0.1    -0.0005 +/- 0.0003
#   hardware, adam   gadam 1e-4 less cadam 5e-5  -0.0017 +/- 0.0004
#   hardware, sgd    gsgd 0.3 less csgd 0.1      -0.0006 +/- 0.0004
#   batch            csgd 0.1 less csgd1 1e-3    +0.0001 +/- 0.0002
#
# - Adam and the GPU compound: each alone gains about 5%, together about
#   20%. Adam's lead grows with games: the GPU plays 15 to 20 times as
#   many an hour.
# - Averaging updates in batches of 1024, stale targets and all, costs sgd
#   nothing against batch 1 on the CPU.
# - Speeds: c7i.2xlarge VMs, every one a Xeon 8488C, ran the same arm at
#   rates up to 1.6 times apart (cadam 4,300 to 6,800 plies/s). Two CPU
#   runs ended short of their schedule (cadam 2e-4 at x0.23, csgd1 1e-3 at
#   x0.15); every GPU run at x0.13, at 7.4M games an hour, not the 9.7M
#   assumed. Stage 2 sets episodes from the slowest measured.
# - gsgd's best rate, 0.3, is the edge of its grid, though its three rates
#   are within a checkpoint's noise of each other: 0.6 and 1 are added.
# - The check that gadam and cadam agree at equal games does not hold as
#   designed: each schedule runs over its own arm's games, so at equal
#   games the two are at different rates. Stage 2 adds gcheck, gadam over
#   cadam's games, for it.
for r in 0.6 1; do
    add gsgd gsgd $r "$GSGD" "$G" 16 26279906 500000
done
# gsgd 0.6 and 1 diverged inside their first 500k games, before a
# checkpoint: 0.3 is gsgd's best rate, at the edge of stability.
