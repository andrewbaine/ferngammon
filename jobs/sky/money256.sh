# A well-trained money net for the benchmark loop (docs/rollouts.md): a new
# 256,256 relu tesauro+derived net through fern's whole curriculum, dmp,
# cubeless, cubeful, then money play with the Jacoby rule, 1M games each,
# on one spot c7i.2xlarge.
#
# schedule256 found no detectable difference at equal hours between the
# full backup and sampled -> sextet -> bellman (t = 1.7, 2 seeds of 3 for
# sxb), so this keeps bellman throughout, the backup every stage was tuned
# with. Its 256,256 cubeless runs trained at about 1,600 plies/s on 4
# threads, and the cube costs about twice as much a ply, so at about 55
# plies a game a stage is roughly 10 hours without the cube and 15 to 20
# with it: about 2 days in all. Training does not speed up past 4 threads.
#
# 1M games is the floor asked for. The last stage can be extended once it
# is done, by raising "episodes" in money/config.json and resuming, if its
# checkpoints are still improving; the earlier stages cannot.
#
#   tools/sky/stages-launch.sh jobs/sky/money256.sh
#
# The money net is s3://fern-runs/money256/c1/money/1000000.net.
EXP=money256
RUN=c1
FROM=
HIDDEN=256,256
ACTIVATION=relu
ENCODING=tesauro+derived
STAGES="dmp:dmp:1000000 cubeless:cubeless:1000000 cubeful:cubeful:1000000 money:jacoby:1000000"
SEED=2030
ALPHA=0.003
THREADS=4
EVERY=50000
