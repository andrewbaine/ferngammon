# Stage 2 of jobs/sky/optsplit.sh: each arm at its best stage-1 rate, three
# seeds, 4 training hours, from the same net (cube0's 9.28M-game net
# widened to 512,512), cubeful by sextet, a cosine schedule to 0.1:
#
#   arm    rate     hardware        optimizer  slots, batch
#   gadam  1e-4     g6.4xlarge, L4  adam       4096, 1024
#   gsgd   (below)  g6.4xlarge, L4  sgd        4096, 1024
#   cadam  1e-4     c7i.2xlarge     adam       4096, 1024
#   csgd   0.1      c7i.2xlarge     sgd        4096, 1024
#   csgd1  0.001    c7i.2xlarge     sgd        1, 1
#   gcheck 1e-4     g6.4xlarge, L4  adam       4096, 1024, cadam's games
#
# cadam's three rates were within noise of each other; 1e-4 is gadam's,
# so that the two are one algorithm. gcheck is gadam over cadam's
# episodes: at the end of their schedules, the same algorithm on the same
# games, so gcheck less cadam, paired by seed, should be within noise. If
# it is not, the GPU learner differs from the CPU's.
#
# Episodes end each schedule inside its hours at the slowest speed stage 1
# measured: GPU 7.40M games an hour at 90% of 4 h; c7i adam 0.40M, sgd at
# 1024 0.45M, sgd at 1 0.32M, each at 85%, since c7i speeds varied 1.6
# times. A faster VM finishes early and holds its last net.
#
# The seed of run k is the same in every arm, so k's arms start from the
# same widened net and throw the same first dice. Judge at score ply 0 on
# ../runs/bench-ref/cubeful.bm, then bench-cube0 and bench-c3m:
# tools/sky/score-hours.sh -s 0.5 -k 3 -b <arm> optsplit2 <bench>, at the
# last hour every run reached.
#
#   tools/sky/launch.sh jobs/sky/optsplit2.sh
EXP=optsplit2
HIDDEN=512,512
RULES=cubeful
FROM=cube0c/cube0-s1/run/9279906.net
SPOT=no
G=tools/sky/arm-gpu.yaml
SCHED=set=schedule=cosine+set=schedule=end=0.1
BIG=set=slots=4096+set=batch=1024

ARM_GROW= ARM_ALPHA= ARM_TRAINING= ARM_YAML= ARM_EPISODES= ARM_THREADS=
ARM_EVERY= RUNS=
# add arm rate training yaml threads episodes every
add() {
    ARM_GROW="$ARM_GROW $1:widen=512,512"
    ARM_ALPHA="$ARM_ALPHA $1:$2"
    ARM_TRAINING="$ARM_TRAINING $1:$3"
    [ "$4" = cpu ] || ARM_YAML="$ARM_YAML $1:$4"
    ARM_THREADS="$ARM_THREADS $1:$5"
    ARM_EPISODES="$ARM_EPISODES $1:$6"
    ARM_EVERY="$ARM_EVERY $1:$7"
    for k in 1 2 3; do
        RUNS="$RUNS
$1-s$k 110$k sextet:14400"
    done
}
add gadam 1e-4 "$SCHED+$BIG+set=optimizer=adam+set=gpu=learn" "$G" 16 35879906 500000
add cadam 1e-4 "$SCHED+$BIG+set=optimizer=adam" cpu 8 10629906 50000
add csgd 0.1 "$SCHED+$BIG+set=optimizer=sgd" cpu 8 10819906 50000
add csgd1 0.001 "$SCHED+set=optimizer=sgd" cpu 8 10369906 50000
add gcheck 1e-4 "$SCHED+$BIG+set=optimizer=adam+set=gpu=learn" "$G" 16 10629906 50000
# gsgd at its best rate once stage 1's 0.6 and 1 are in: GSGD_RATE=<rate>.
[ -z "${GSGD_RATE:-}" ] ||
    add gsgd "$GSGD_RATE" "$SCHED+$BIG+set=optimizer=sgd+set=gpu=learn" "$G" 16 35879906 500000
