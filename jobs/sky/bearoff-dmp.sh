# Does training with the bearoff database make a stronger dmp net at equal
# hours (README.md, "Bearoff databases")?
#
# A fresh 256,256 relu tesauro net under dmp, alpha 0.003, bellman
# throughout, three seeds per arm, each run on its own c7i.2xlarge on 8
# threads for 6 hours of training:
#
#   off      no database: what fern has always done
#   backup   exact targets wherever a successor is covered by (15,6), and
#            games played on through the races it covers
#   stop     the same targets, each game ended at its first covered
#            position: more games an hour, but the net comes to need the
#            database
#
# Arms of one seed start from the same weights. Judged by
# tools/sky/compare.sh with -b, so every match loads the database and both
# sides play its races exactly, as they would in use; the reference is the
# dmp stage of money256, a 256,256 tesauro net of 5.6M games:
#
#   tools/sky/compare.sh -r reference/dmp256-5600000.net \
#       -b ../runs/bearoff/dmp-15-6.db bearoff-dmp backup off
#
# and stop against off, and stop against backup. What a stop net loses
# without its database is measured apart, with set bearoff requirement off.
#
#   tools/sky/launch.sh jobs/sky/bearoff-dmp.sh
EXP=bearoff-dmp
RULES=dmp
HIDDEN=256,256
ALPHA=0.003
THREADS=8
BEAROFF=bearoff/dmp-15-6.db
BEAROFF_TRAINING="off:off backup:backup stop:stop"
RUNS="
off-s1 301 bellman:21600
off-s2 302 bellman:21600
off-s3 303 bellman:21600
backup-s1 301 bellman:21600
backup-s2 302 bellman:21600
backup-s3 303 bellman:21600
stop-s1 301 bellman:21600
stop-s2 302 bellman:21600
stop-s3 303 bellman:21600
"
