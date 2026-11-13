# Does speedy's schedule beat the full backup at equal hours?
#
# A fresh 256,256 relu net, tesauro+derived, cubeless with gammons, alpha
# 0.003, three seeds per arm, each run on its own c7i.2xlarge (4 threads)
# for 15 hours of training:
#
#   bell   bellman for all 15 hours: what fern has always done
#   sxb    sampled 3.75 h, sextet 7.5 h, then bellman 3.75 h: cheap volume
#          first, exactness last, a quarter / half / quarter of the time
#
# Arms of one seed start from the same weights. Judge them by match, paired
# by seed, at equal training hours from timeline.tsv: against
# reference/tpd128-1000000.net and against each other.
#
#   tools/sky/launch.sh jobs/sky/schedule256.sh
EXP=schedule256
HIDDEN=256,256
ALPHA=0.003
THREADS=4
RUNS="
bell-s1 101 bellman:54000
bell-s2 102 bellman:54000
bell-s3 103 bellman:54000
sxb-s1 101 sampled:13500 sextet:27000 bellman:13500
sxb-s2 102 sampled:13500 sextet:27000 bellman:13500
sxb-s3 103 sampled:13500 sextet:27000 bellman:13500
"
