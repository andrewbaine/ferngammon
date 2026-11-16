# A well-trained money net for the benchmark loop (docs/rollouts.md): a new
# 256,256 relu tesauro net through fern's whole curriculum, dmp,
# cubeless, cubeful, then money play with the Jacoby rule, at least 1M games each,
# on one spot c8i.4xlarge.
#
# tesauro, not tesauro+derived: without gnubg's contact features a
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
# The first launch diverged three times in the cubeless stage, at 2.45M,
# 3.1M and 4.5M games: with gammons the largest steps grew to about 6, past
# the 2 at which an update overshoots, and a run of them blew up. dmp, at
# 0.003, never passed 2.6 and improved all the way. So cubeless and the cube
# stages train at 0.001, which divides every step by 3; cubeless goes on from
# its last checkpoint, 4.5M games, at that rate. stages.sh now halves a
# stage's alpha and resumes on its own if it diverges again.
#
#   tools/sky/stages-launch.sh jobs/sky/money256.sh
#
# The money net is s3://fern-runs/money256/c2/money/5500000.net. c1 was a
# bellman-only start, cancelled.
EXP=money256
RUN=c2
FROM=
HIDDEN=256,256
ACTIVATION=relu
ENCODING=tesauro
NOCUBE=sampled/3650000,sextet/1700000,bellman/250000
CUBE=sampled/2950000,sextet/2300000,bellman/250000
STAGES="dmp:dmp:$NOCUBE:0.003 cubeless:cubeless:$NOCUBE:0.001 cubeful:cubeful:$CUBE:0.001 money:jacoby:$CUBE:0.001"
SEED=2030
ALPHA=0.003
THREADS=8
EVERY=50000
INSTANCE=c8i.4xlarge
