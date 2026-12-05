# Stage 2 of jobs/sky/optsplit.sh: each arm at its best stage-1 rate, three
# seeds, 4 training hours, from the same net (cube0's 9.28M-game net
# widened to 512,512), cubeful by sextet, a cosine schedule to 0.1:
#
#   arm    rate     hardware        optimizer  slots, batch
#   gadam  1e-4     g6.4xlarge, L4  adam       4096, 1024
#   gsgd   0.3      g6.4xlarge, L4  sgd        4096, 1024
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
# gsgd at 0.3: in stage 1, 0.6 and 1 diverged inside 500k games.
add gsgd 0.3 "$SCHED+$BIG+set=optimizer=sgd+set=gpu=learn" "$G" 16 35879906 500000

# Results, 2026-12-05. Every run ended its schedule inside its 4 hours (GPU
# arms at 3.5 to 3.6 h, CPU at 2.3 to 3.4 h, gcheck at 0.19 h) and held its
# last net after; none diverged. Each line is a less b by tools/sky/
# contrast.sh: per seed the paired score of the 3 newest checkpoints at
# score ply 0, then the mean over 3 seeds and its 95% interval. Negative is
# a better.
#
#                               bench-ref         bench-cube0       bench-c3m
#   optimizer, GPU  gadam-gsgd   -0.0015 [-21,-9]  -0.0022 [-36,-8]  -0.0022 [-40,-4]
#   optimizer, CPU  cadam-csgd   -0.0007 [-15,+2]  -0.0006 [-8,-3]   -0.0013 [-18,-9]
#   hardware, adam  gadam-cadam  -0.0015 [-19,-11] -0.0021 [-33,-8]  -0.0018 [-28,-9]
#   hardware, sgd   gsgd-csgd    -0.0006 [-11,-2]  -0.0005 [-15,+5]  -0.0010 [-23,+4]
#   batch           csgd-csgd1   -0.0000 [-6,+5]   -0.0000 [-4,+4]   +0.0009 [-1,+18]
#   GPU learner     gcheck-cadam +0.0002 [-5,+9]   -0.0001 [-6,+3]   +0.0000 [-8,+8]
#   all together    gadam-csgd1  -0.0022 [-30,-13] -0.0027 [-40,-13] -0.0023 [-27,-18]
#
# (Intervals in units of 0.0001.) Losses on bench-ref at the end: gadam
# 0.0069 to 0.0072, gsgd 0.0085 to 0.0088, cadam 0.0083 to 0.0088, csgd and
# csgd1 0.0090 to 0.0094.
#
# - Adam beats sgd on both machines, and by more on the GPU (-0.0015 to
#   -0.0022 against -0.0006 to -0.0013): the more games, the more adam
#   gains. Every interval for the GPU excludes 0.
# - The GPU beats the CPU with either optimizer, by more under adam: the
#   two compound. adam on the GPU against the recipe until now (csgd1) is
#   22 to 27% lower loss on all three benchmarks.
# - Batches of 1024, averaged, with targets up to 3 steps stale, cost sgd
#   nothing on bench-ref and bench-cube0; on bench-c3m they lean worse
#   (+0.0009, the interval just reaching 0).
# - The GPU learner is the CPU's: gcheck, the same algorithm over the same
#   games, ends level with cadam on every benchmark.
#
# The recipe from here: adam, batch 1024, 4096 slots, set gpu learn, a
# cosine schedule from 1e-4. The rate was set by a 2-hour pilot at one
# seed, and adam's beta1, beta2 and epsilon are its defaults.
