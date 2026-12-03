# Does training on the GPU, in averaged batches (set gpu learn), beat the
# CPU at equal hours, and at which batch and rate?
#
# Every arm starts as grow512b's w512 does, from cube0's last net,
# s3://fern-runs/cube0c/cube0-s1/run/9279906.net (256,256 relu tesauro,
# cubeful, 9.28M games), widened to 512,512, and trains cubeful by sextet
# for 4 training hours, on its own on-demand g6.4xlarge (an L4 and 16
# vCPUs), with 4096 slots and adam:
#
#   b<B>r<R>   batch B, alpha R millionths: rates by about sqrt(B), each
#              batch at half, one and two times its middle rate
#   bell       batch 1024 at 1e-4 by bellman, the GPU's cheapest backup
#              relative to the CPU
#
# With 4096 slots a target is up to 4096 / B - 1 steps stale: 15 at 256,
# 3 at 1024, 0 at 4096. That is part of what is measured: each arm is the
# run one would make on this GPU. Adam's moments start afresh at a resume;
# on-demand VMs are not taken away, so that is once.
#
# The control is grow512b's w512-s1 and -s2: the same net, sextet, sgd at
# 0.0005 batch 1, on an on-demand c7i.2xlarge, 8 threads (tools/sky/
# arm.yaml). A g6.4xlarge costs about 3.7 times as much an hour.
#
# Judge at score ply 0 on ../runs/bench-ref/cubeful.bm first, at equal
# training hours: tools/sky/score-hours.sh gpubatch <bench>, and the same
# for grow512b, whose losses on the same file read on the same scale.
# One seed an arm: the best few then get more seeds before anything is
# concluded.
#
#   tools/sky/launch.sh jobs/sky/gpubatch.sh
EXP=gpubatch
HIDDEN=256,256
ALPHA=0.0001
THREADS=16
RULES=cubeful
FROM=cube0c/cube0-s1/run/9279906.net
EVERY=500000
SPOT=no
G=set=slots=4096+set=gpu=learn+set=optimizer=adam
ARM_HIDDEN="b256r25:512,512 b256r50:512,512 b256r100:512,512
b1024r50:512,512 b1024r100:512,512 b1024r200:512,512
b4096r100:512,512 b4096r200:512,512 b4096r400:512,512 bell:512,512"
ARM_GROW="b256r25:widen=512,512 b256r50:widen=512,512 b256r100:widen=512,512
b1024r50:widen=512,512 b1024r100:widen=512,512 b1024r200:widen=512,512
b4096r100:widen=512,512 b4096r200:widen=512,512 b4096r400:widen=512,512
bell:widen=512,512"
ARM_ALPHA="b256r25:0.000025 b256r50:0.00005 b256r100:0.0001
b1024r50:0.00005 b1024r100:0.0001 b1024r200:0.0002
b4096r100:0.0001 b4096r200:0.0002 b4096r400:0.0004 bell:0.0001"
ARM_TRAINING="b256r25:$G+set=batch=256 b256r50:$G+set=batch=256
b256r100:$G+set=batch=256 b1024r50:$G+set=batch=1024
b1024r100:$G+set=batch=1024 b1024r200:$G+set=batch=1024
b4096r100:$G+set=batch=4096 b4096r200:$G+set=batch=4096
b4096r400:$G+set=batch=4096 bell:$G+set=batch=1024"
ARM_YAML="b256r25:tools/sky/arm-gpu.yaml b256r50:tools/sky/arm-gpu.yaml
b256r100:tools/sky/arm-gpu.yaml b1024r50:tools/sky/arm-gpu.yaml
b1024r100:tools/sky/arm-gpu.yaml b1024r200:tools/sky/arm-gpu.yaml
b4096r100:tools/sky/arm-gpu.yaml b4096r200:tools/sky/arm-gpu.yaml
b4096r400:tools/sky/arm-gpu.yaml bell:tools/sky/arm-gpu.yaml"
RUNS="
b1024r100-s1 901 sextet:14400
b256r25-s1 901 sextet:14400
b256r50-s1 901 sextet:14400
b256r100-s1 901 sextet:14400
b1024r50-s1 901 sextet:14400
b1024r200-s1 901 sextet:14400
b4096r100-s1 901 sextet:14400
b4096r200-s1 901 sextet:14400
b4096r400-s1 901 sextet:14400
bell-s1 901 bellman:14400
"
