# Money play at batch 1024. Each seed starts from the same trained net,
# and runs for three hours on an L4. The last arm switches from sextet
# to Bellman after two hours, keeping the optimizer state and rate.
#
#   tools/sky/launch.sh jobs/sky/backup1024.sh
EXP=backup1024
RULES=jacoby
HIDDEN=512,512,256
ALPHA=5e-6
THREADS=16
HALVINGS=0
FROM=deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/68400000.net
G=tools/sky/arm-gpu.yaml
T=set=optimizer=adam+set=slots=4096+set=batch=1024+set=gpu=learn+set=train=ply=0
ARM_ID="sampled:fmcyro sextet:hntpka bellman:rvqueb finish:klvmsg"
ARM_PARENT="sampled:zijkois2 sextet:zijkois2 bellman:zijkois2 finish:zijkois2"
ARM_YAML="sampled:$G sextet:$G bellman:$G finish:$G"
ARM_TRAINING="sampled:$T sextet:$T bellman:$T finish:$T"
# Faster arms save less often per game so their checkpoints are about as
# far apart in time. Finish uses a shorter interval for its Bellman hour.
ARM_EVERY="sampled:500000 sextet:120000 bellman:40000 finish:80000"
RUNS="
sampled-s1 2001 sampled:10800
sextet-s1 2001 sextet:10800
bellman-s1 2001 bellman:10800
finish-s1 2001 sextet:7200 bellman:3600
sampled-s2 2002 sampled:10800
sextet-s2 2002 sextet:10800
bellman-s2 2002 bellman:10800
finish-s2 2002 sextet:7200 bellman:3600
sampled-s3 2003 sampled:10800
sextet-s3 2003 sextet:10800
bellman-s3 2003 bellman:10800
finish-s3 2003 sextet:7200 bellman:3600
"
