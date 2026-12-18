# Stage 1 of docs/experiments/early1024.md: sampled against sextet early
# in a run, on the GPU at batch 1024. Each seed trains a 512,512 cubeless
# net from random weights by the GPU recipe for two L4 hours, once by
# sampled and once by sextet. A seed gives both arms the same starting
# weights and first dice.
#
# Cubeless, not a rules with the cube: from random weights the cube falls
# into the drop attractor at once (every double dropped from 40,000 games
# on, td 0 from 160,000, under jacoby and cubeful alike), so a fresh line
# starts without it, as every line here has. The rate is held at the
# recipe's peak, 1e-4, rather than its cosine. The cosine runs over
# games, which sampled plays about five times as fast, so stage 2's two
# continuations can share one schedule in time only if stage 1 has none.
# A run that diverges is recorded as diverged, not retried at a lower
# rate.
#
#   tools/sky/launch.sh jobs/sky/early1024.sh
EXP=early1024
RULES=cubeless
HIDDEN=512,512
ALPHA=1e-4
THREADS=16
HALVINGS=0
G=tools/sky/arm-gpu.yaml
T=set=optimizer=adam+set=slots=4096+set=batch=1024+set=gpu=learn+set=train=ply=0
ARM_ID="sampled:obtlhw sextet:efqbtf"
ARM_PARENT="sampled:root sextet:root"
ARM_YAML="sampled:$G sextet:$G"
ARM_TRAINING="sampled:$T sextet:$T"
# About 30 seconds apart in either arm, so as to see the first minutes:
# sampled plays about five times sextet's games an hour. Where a
# checkpoint falls does not change how a run trains.
ARM_EVERY="sampled:200000 sextet:40000"
RUNS="
sampled-s1 2101 sampled:7200
sextet-s1 2101 sextet:7200
sampled-s2 2102 sampled:7200
sextet-s2 2102 sextet:7200
sampled-s3 2103 sampled:7200
sextet-s3 2103 sextet:7200
"
