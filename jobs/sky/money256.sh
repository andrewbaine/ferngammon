# A well-trained money net for the benchmark loop (docs/rollouts.md): a new
# 256,256 relu tesauro net through fern's whole curriculum, dmp,
# cubeless, cubeful, then money play with the Jacoby rule, 1M games each,
# on one spot c7i.2xlarge.
#
# schedule256 found no detectable difference at equal hours between the
# full backup and sampled -> sextet -> bellman (t = 1.7, 2 seeds of 3 for
# sxb), so this keeps bellman throughout, the backup every stage was tuned
# with. tesauro, not tesauro+derived: without gnubg's contact features a
# position costs a fraction as much to encode, so training and rollouts
# are faster. On a laptop's 4 threads a 256,256 tesauro net trains at about
# 1,400 plies/s without the cube, 2.4 times tesauro+derived, so at about
# 55 plies a game a stage is several hours without the cube and more with
# it, perhaps a day and a half in all on a c7i.2xlarge.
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
ENCODING=tesauro
STAGES="dmp:dmp:1000000 cubeless:cubeless:1000000 cubeful:cubeful:1000000 money:jacoby:1000000"
SEED=2030
ALPHA=0.003
THREADS=4
EVERY=50000
