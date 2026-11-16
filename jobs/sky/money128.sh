# The first money net for the benchmark loop (docs/rollouts.md): fern's
# curriculum at 128 units from cubeless128-tes, 1M games with the cube and
# gammons always counting, then 1M of money play with the Jacoby rule, as
# jobs/cubeful128.fern and jobs/jacoby128.fern, on one spot c7i.2xlarge.
#
#   aws s3 cp ../runs/cubeless128-tes/1000000.net \
#       s3://fern-runs/reference/cubeless128-tes-1000000.net
#   tools/sky/stages-launch.sh jobs/sky/money128.sh
#
# The money net is s3://fern-runs/money128/c1/money/1000000.net.
EXP=money128
RUN=c1
FROM=reference/cubeless128-tes-1000000.net
STAGES="cubeful:cubeful:1000000 money:jacoby:1000000"
SEED=2028
ALPHA=0.003
THREADS=4
EVERY=50000
