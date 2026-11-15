# A well-trained money net for the benchmark loop (docs/rollouts.md): a new
# 256,256 relu tesauro net through fern's whole curriculum, dmp,
# cubeless, cubeful, then money play with the Jacoby rule, 1M games each,
# on one spot c7i.2xlarge.
#
# schedule256 found no detectable difference at equal hours between the
# full backup and sampled -> sextet -> bellman (t = 1.7, 2 seeds of 3 for
# sxb), so this keeps bellman throughout, the backup every stage was tuned
# with. tesauro, not tesauro+derived: without gnubg's contact features a
# position costs a fraction as much to encode.
#
# The backups go as schedule256's sxb arm: sampled, then sextet, then
# bellman, each stage at least 1M games. Without the cube, sampled 3.65M,
# sextet 1.7M and bellman 250k games; with it, sampled 2.95M, sextet 2.3M
# and bellman 250k: the hours of a 1M-game bellman stage split 1:2:1 at a
# laptop's speeds for each backup.
#
# Timed by tools/sky/bench.sh on spot VMs (s3://fern-runs/bench), a
# c8i.4xlarge (Xeon 6975P-C, 8 cores) on 8 threads is the fastest buy:
# about 17 hours for all four stages, against 30 on a c7i.2xlarge's 4
# threads, for about the same money. 16 threads is no faster, and slower
# for sextet.
#
#   tools/sky/stages-launch.sh jobs/sky/money256.sh
#
# The money net is s3://fern-runs/money256/c2/money/6500000.net. c1 was a
# bellman-only start, cancelled.
EXP=money256
RUN=c2
FROM=
HIDDEN=256,256
ACTIVATION=relu
ENCODING=tesauro
NOCUBE=sampled/3650000,sextet/1700000,bellman/250000
CUBE=sampled/2950000,sextet/2300000,bellman/250000
STAGES="dmp:dmp:$NOCUBE cubeless:cubeless:$NOCUBE cubeful:cubeful:$CUBE money:jacoby:$CUBE"
SEED=2030
ALPHA=0.003
THREADS=8
EVERY=50000
INSTANCE=c8i.4xlarge
