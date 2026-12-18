# Batching: a plan

Status, 2026-12-17: Phases 0 to 2 are built, and the experiments in
place of Phase 3 have made a recipe that trained the best net of every
rules. The plan below is the proposal of 2026-12-01, kept as it was
written; this section says what came of it.

**Built.**

- **Phase 0:** `noise <positions>` measures the TD gradient's noise
  under each backup and the batch each wants (results under Phase 0).
- **Phase 1:** `set slots S` trains S games in lockstep, a ply each a
  step, stopping at exactly the last game, deterministic at any thread
  count; one slot trains exactly as before. The optimizer's moments and
  the slots' games are kept in `<games>.state` beside each checkpoint,
  so a resumed run trains as one not stopped. `set schedule` (constant,
  linear, cosine, with an end and a warmup) sets the rate over a run.
  It is `set slots`, not `set games` as proposed, which named the game
  count already.
- **Phase 2:** `make CUDA=1`, `set gpu on` (the lockstep's evaluations on
  the GPU) and `set gpu learn` (the optimizer's steps too, a batch's mean
  gradient a step). `test_gpu` checks the GPU against the CPU to
  rounding. On one g6.4xlarge (an NVIDIA L4) 512,512 trains at about
  81,000 plies/s by sextet and 23,000 by Bellman, against 3,300 on a
  c7i.2xlarge's CPU path: the gate is passed many times over.
- **Not built:** EMA, the in-process population (Phase 4), GPU move
  generation, GPU rollouts.

**Found** (each in its job file's results):

- **`jobs/sky/gpubatch.sh`:** every GPU arm beat the CPU control by up
  to 22% at equal hours. Batch 256 suffers at high rates, its targets up
  to 15 steps stale; 1024 and 4096 hold over a factor of 4 in rate.
  Bellman at half the games an hour matched the best sextet arm.
- **`jobs/sky/optsplit.sh`, `optsplit2.sh`:** the gain taken apart, 3
  seeds an arm, under a cosine schedule. Adam beats sgd, by more on the
  GPU; the GPU beats the CPU, by more under adam; the two compound to 22
  to 27% lower loss than the old recipe on all three cubeful benchmarks.
  Batches of 1024 cost sgd nothing; the GPU learner ends level with the
  CPU's over the same games.
- **The recipe:** 512,512, adam, batch 1024, 4096 slots, `set gpu learn`,
  sextet, cosine from alpha 1e-4 to a tenth, about 4 training hours on
  one L4 (about $5.30 on demand, at $1.32 an hour).
- **`jobs/sky/gpurules.sh`:** the recipe for money, cubeless and dmp,
  each halving the loss of the best net of its rules before. Money
  learns best from the best cubeful net, not from the old money line.
  `docs/results.md` lists all four nets.

- **`jobs/sky/backup1024.sh`:** late in a run, at equal hours, sampled
  falls behind sextet, while Bellman and a Bellman finish are level
  with it. The recipe keeps sextet ("At batch 1024 on the GPU", under
  Phase 0).

**Not yet tried:** rate against batch as a grid (Phase 3), PBT on the
GPU (Phase 4), deeper nets such as 512,512,256,256 and a curriculum at
that size (Phase 5), sampled early in a run under the recipe
([early1024](experiments/early1024.md), designed), and
adam's own settings, which are its defaults.

The goal is strong cubeful and money (Jacoby) nets, at PureTD's
512,512,256,256 or larger. The way there is many games advancing in
lockstep, with their evaluations and their updates batched together, on a
GPU. CUDA is allowed as a dependency.

Batching serves two ends, and it is worth keeping them apart:

1. **Throughput.** Positions per second per dollar. A GPU only reaches its
   speed on very large batches, which means thousands of games at once.
2. **Gradient quality.** A step that averages B independent samples has
   1/B of the variance of a step on one sample, so it can take a larger
   step. That holds up to the *critical batch size*. Past it, extra
   samples per step are mostly wasted.

The GPU wants the *evaluation* batch as large as possible. The optimizer
wants its batch near the critical size, which may be much smaller. Much
of this plan is about separating those two numbers.

## Where fern is

- One game, one set of weights. A ply expands the rolls, evaluates the
  successors across the thread pool (one `net_values` batch of about 350
  states under Bellman), then makes one update.
- `set batch n` averages the gradients of n consecutive updates **of the
  same game** into one step. These updates are correlated, so they add
  little variety of positions. Each one is still its own single-row
  backward pass, which waits on memory. After each step, `trainer_step`
  also runs `net_value` once per pending state, one position at a time,
  just to measure `step`.
- Measured on this laptop (i9-9880H, 8 threads, 512,512,256,256, `bench 8`):

  | optimizer, batch | sampled plies/s | Bellman plies/s |
  | ---------------- | --------------: | --------------: |
  | sgd, 1           | 3,569           | 651             |
  | sgd, 64          | 2,965           | 509             |
  | adam, 1          | 778             | 389             |
  | adam, 64         | 3,046           | 677             |

  On one thread, Bellman runs at 145 plies/s, about 48 GFLOP/s. That is
  close to what the core can do, so the CPU forward pass is not the
  problem; the arithmetic is. A c7i.8xlarge (16 cores) makes about 2,030
  Bellman plies/s at this shape (README).
- **Cost of a PureTD-scale run on CPU.** PureTD's cubeful chain was about
  200M games, most of them 1-ply (Bellman), so about 1e10 plies. At 2k
  plies/s that is about 57 days on one c7i.8xlarge. That is why we need a
  GPU.

## What PureTD does, and what to take from it

- It collects 1000 episodes per round with a frozen net, on CPU workers.
  Then it trains one shuffled epoch of minibatches of 256 with Adam, at
  learning rates from about 5e-5 down to 3e-7. Every target in a round
  comes from the weights at the start of the round, so in effect it has a
  target network that updates once per round.
- `gpu_eval_server.py` merges the 1-ply forward passes of about 20 CPU
  workers into one GPU batch. That gets 2.1 to 2.5 times the best CPU
  configuration on a 16-core machine with an RTX 4080. Its Python move
  generation caps its cubeful GPU path at about 300 episodes/s. fern's
  `expand` takes about 50 to 80 µs per Bellman ply on one core, so we do
  not have that cap.
- Its curriculum:
  - grow the net (Net2Net);
  - train 0-ply (sampled) first, then long 1-ply (Bellman) anneals;
  - run a "second anneal", which helps for reasons nobody has established;
  - warm up only on task transfers.

  It never saves optimizer state, so every resume resets Adam. That may be
  why the second anneal helps.

What to take:
- Adam at batch 256 with small rates is known to work at this size.
- Grow the net.

What to do differently:
- Use one process, with the game, the net and the optimizer all in it.
  No eval server or queues.
- Keep the weights resident on the GPU.
- Choose staleness on purpose rather than living with a round's worth.

## The engine: lockstep games

`set games N`: N games advance together, one ply per lockstep step. This
is the core change, and it comes before any CUDA code. A step:

1. **Cube.** For every game where the player on turn may double, the hold
   and owned states (2 per game) go through one batch, and the 0-ply
   decision is made per game. That gives one update per game that
   decided. Dropped games end and start again.
2. **Expand.** CPU threads expand each game's rolls (every roll, the
   sextet, or the thrown one) into one ragged batch, with per-game and
   per-roll offsets. Each game draws its dice from its own PCG stream,
   made from (seed, game index). The work is split across threads by game,
   so the results do not depend on the thread count. Positions a bearoff
   database covers are marked during expansion, along with their exact
   values.
3. **Evaluate.** The batch goes to the evaluator (CPU pool or GPU). Covered
   positions take their exact values. A segmented reduction gives each
   game its target (the backup) and the best play for the thrown roll.
   On a GPU, only those two numbers per game come back, not 350 values.
4. **Update.** The N root states, plus the cube updates, are the
   learner's samples, with their targets (step 6 says how they become
   optimizer steps).
5. **Play.** Each game plays its best move and throws its dice. A game that
   ends restarts in its slot, so the batch stays full.

Interfaces:
- An `Evaluator` (`eval batch → values`, `reduce → targets, plays`) and a
  `Learner` (`samples → step`), each with a CPU implementation and a CUDA
  implementation. The CPU ones are the reference, and they keep the
  laptop able to build and run everything.
- N = 1 with batch 1 must reproduce today's runs bit for bit. That keeps
  every existing result comparable.

**6. Separate the evaluation batch from the optimizer batch.**
- N is set by the hardware. On a GPU it might be 2k to 16k games.
- B is set by the gradient noise (see the Theory section). When B < N,
  each lockstep step makes k = N/B optimizer steps over its samples in a
  fixed order. Later minibatches' targets then come from weights up to
  k−1 steps old, a bounded and deterministic staleness.
- k = 1 is fully on-policy. Measure what k costs before trusting it.
- Other ways to use a large N without a large B:
  - several population members share the GPU (see PBT);
  - pipelining (below);
  - more expensive targets (see Further).

**Pipelining.**
- Two cohorts of N/2 games alternate: the CPU expands cohort A while the
  GPU evaluates and trains on cohort B.
- Each cohort sees the weights after the other cohort's step, which is
  still deterministic.
- This hides the CPU time spent on move generation and the PCIe copies
  behind the GPU's work.

**Optimizer state in checkpoints.**
- A sidecar `<games>.opt`, so the `.net` format and its float order do not
  change.
- `resume` and PBT read it. That is needed for spot preemption in any case,
  and it removes the "Adam reset" confound from every schedule comparison.

**EMA of the weights** (Polyak averaging), as an option:
- one sweep per step, spread over B samples;
- score and play with the average.

It usually beats the raw weights late in training, and it smooths PBT's
fitness.

## The GPU backend

- **Build:**
  - `make CUDA=1` builds `src/cuda/*.cu` with nvcc behind `FERN_CUDA`.
  - The laptop (an Intel Mac) cannot run CUDA, so the CPU build stays
    whole and remains the oracle.
  - GPU tests run as a SkyPilot job on a GPU VM.
  - AGENTS.md's "only libc and pthreads" becomes "plus CUDA, behind
    `FERN_CUDA`". The vector-extension rule stays for the C code.
- **Weights stay on the device.** Checkpoints copy them back.
- **Upload states, not features.**
  - A state is 32 bytes. A Bellman batch of 4k games is about 1.4M states,
    or 45 MB, about 2 ms over PCIe 4.
  - The tesauro encoding runs in a kernel.
  - The input layer can be a gather of about 20 rows per position, or a
    dense 201-wide GEMM. Pick whichever is faster; the maths is the same.
- **Dense layers are GEMMs** over the whole ragged batch.
  - cuBLAS, or our own kernels if determinism needs them.
  - fp32 first. TF32 and bf16 for target generation only once 0-ply loss
    shows they cost nothing. The learner stays fp32.
- **The reductions are kernels:** max over each roll's plays, mean over
  rolls, with the sextet's weights and the bearoff patches.
- **The learner is on the device:**
  - a batched forward and backward pass;
  - Adam, or SGD with per-layer rates;
  - weight decay and EMA;
  - all in a CUDA graph per step, so launch overhead does not matter at
    small B.
- **Determinism.**
  - No atomics in reductions.
  - Fixed GEMM algorithms (`CUBLAS_WORKSPACE_CONFIG`, no split-K with
    atomics), or our own kernels.
  - The invariant becomes "the same weights for a seed, per backend and
    device model, at any CPU thread count".
  - A parity test against the CPU evaluator checks that values agree to
    about 1e-5 and that plays mostly agree. Exact equality across
    backends is not possible.
- **Throughput estimate (to verify, not a promise).**
  - A 512,512,256,256 position costs about 1.1 MFLOP forward, so a Bellman
    ply costs about 390 MFLOP.
  - An L4 or A10G that sustains about 18 TF fp32 makes about 45k Bellman
    plies/s, about 20 times a c7i.8xlarge, at under half its price.
  - TF32 might double that.
  - Move generation then needs about 3 to 4 CPU cores at fp32 and about 8
    with TF32, so use a .4xlarge or .8xlarge. Past that point, the CPU is
    the bottleneck, and GPU move generation (see Further) is the answer.
- **Sampled on the GPU.**
  - About 30 positions per ply, so the GPU could do about 500k plies/s.
  - Move generation for one roll costs about 5 µs, so that rate needs about
    3 cores.
  - The learner's forward and backward pass (about 3.4 MFLOP a sample)
    becomes about 10% of the work. That is fine.

## Theory: batch size and the three backups

All three backups estimate the same target, `E_dice[max_play(V)]`, without
bias. Bootstrapping biases that target, but equally for all three. So they
differ only in variance and cost. The gradient of a sample is
`(target − V(s)) ∇V(s)`. Its noise has three sources:

- **state noise** `σ_s²`: which positions the batch happened to contain;
- **dice noise** `σ_d²`: the target's own variance. It is about 20 times
  smaller for sextet than for sampled, and zero for Bellman;
- **correlation** between plies of one game. Lockstep batches over games
  remove it from a batch. Today's `set batch` keeps it.

The consequences:

1. **Critical batch size.**
   - McCandlish et al. (2018) give `B_noise ≈ tr Σ / |G|²`.
   - Below it, doubling B lets you about double the SGD rate, or multiply
     the Adam rate by about √2 (Malladi et al., 2022), so throughput turns
     directly into progress. Above it, the extra samples are wasted.
   - `B_noise` is **largest for sampled and smallest for Bellman**.
   - It **grows as training goes on**, since `|G|` shrinks while the dice
     noise does not. So the right B rises over a run. Smith et al. (2017)
     suggest raising B instead of decaying the rate.
2. **When to switch backups.**
   - Below the critical batch, a unit of gradient information costs about
     `cost_per_sample × (σ_s² + σ_d²)`.
   - So Bellman beats sampled once
     `(σ_s² + σ_d²_sampled) / σ_s² > cost_bellman / cost_sampled`.
   - PureTD's loss floors (sampled about 0.004, Bellman about 0.0001) put
     the variance ratio near 40 late in training.
   - The cost ratio is about 5 to 12, whether CPU or GPU. It is the
     ratio of evaluations, unless the GPU is waiting on move generation,
     in which case Bellman's extra evaluations are nearly free.
   - That explains schedule256's sampled, sextet, then Bellman. It
     also predicts that the switch comes earlier on any machine where the
     GPU is idle.
   - Phase 0 measures these quantities instead of guessing them.
3. **Cube samples have no dice noise.** Their targets (hold, `2·owned`, 1)
   are 0-ply values with no roll.
   - Lockstep games put a steady share of cube decisions into every step,
     where a single game meets them in bursts. That should damp the
     drop attractor, the self-reinforcing loop of doubles and drops.
   - A loss weight on cube samples is a cheap knob if they turn out scarce.
4. **The targets are heavy-tailed** under gammons and the cube: ±3, and
   `2·owned` up to ±6. money256 diverged at 0.003 with steps of about 6.
   - A batch dilutes outliers at equal per-sample rate.
   - The `step` diagnostic stays, measured per sample as
     (rate/B)·|g_i|², the quantity that predicts divergence.
   - Gradient clipping by norm is a cheap guard to try.
5. **Reusing samples.** Under Bellman, the learner costs about 1% of
   making the targets. So several gradient passes per batch, or a small
   replay buffer, are nearly free. Both are worth testing against fresh
   samples at equal hours.

## Rates and PBT

**Per-layer or uniform:**
- The 128-wide `pbt-pilot`, under SGD, chose an input-layer rate about 8
  times its output-layer rate (0.0149 against 0.0019). So under SGD the
  profile across layers matters.
- With **Adam**, the per-parameter normalization absorbs most of that, so
  use one rate. The exception is the sparse input layer: Adam's moments
  decay for unused rows, and the step jumps when a row comes back. Test
  one input-layer multiplier before trusting a uniform rate.
- With **SGD**, use a fixed µP-style profile scaled by one global rate:
  hidden rates ∝ 1/fan-in, plus input and output multipliers. That makes
  1 to 3 dimensions to search, not 5, and the profile carries over as
  `widen` grows the net.

**A population on one GPU.**
- Members of the same shape run in one process. Their GEMMs are batched
  over members (strided or grouped GEMM), and each member has its own
  games.
- 16 members × 512 games is a full GPU. Exploit and explore then become a
  copy of weights and optimizer state on the device.
- No generation barrier across machines, no stragglers, and no reloading.
- The same mechanism runs **several seeds of an experiment** at once, so
  the seeds of every comparison share their hardware exactly.

**Batch size can be a PBT dimension on the GPU.** On the CPU it could not:
members with different B made games at different speeds, so equal games
was not equal hours. On the GPU, target generation dominates and costs the
same per game whatever B is. So equal games is equal hours, and B can be
mutated along with the rates. Check that assumption by measuring the
learner's share.

**Fitness is 0-ply loss on a dev split of a benchmark of the target
rules**, not match ppg:
- It is paired: every member sees the same decisions.
- It takes seconds. On the GPU, the whole benchmark is one batch.
- It is the key metric (AGENTS.md).
- A 2000-game match has a standard error of 0.03 ppg, too coarse to
  separate late-training rates.
- Keep a test split that the search never sees. Aim for about 10k
  decisions; bench-ref has about 2k.

**PBT is greedy:** a lower rate looks better in the short run, so it anneals
too soon. Mitigations:
- longer generations, measured in games;
- EMA fitness;
- confirming the winning schedule with 3 fixed-schedule seeds, as
  schedule256 did, before adopting it.

## AWS hardware

Prices are approximate on-demand rates in us-east, to check before
budgeting. Spot is typically 40–70% less, and GPU spot is preempted often,
hence the optimizer sidecar.

| instance | GPU | fp32 TF | vCPU | for us |
| --- | --- | --- | --- | --- |
| g6.4xlarge / 8xlarge | L4 24 GB | ~30 | 16 / 32 | Best value to start; ≈ $1.3 / $2/h |
| g5.4xlarge / 8xlarge | A10G 24 GB | ~31 | 16 / 32 | Similar; more memory bandwidth |
| g6e.4xlarge / 8xlarge | L40S 48 GB | ~90 | 16 / 32 | Once an L4 is saturated; PBT populations |
| p5.4xlarge | H100 80 GB (1 GPU) | ~60 (TF32 far more) | 16 | Large nets or deeper targets; CPU-bound without GPU move generation |
| g4dn | T4 | ~8 | — | Cheapest; probably too weak for 512² |
| c8i / c7i / c7a / c8g | — | — | — | The CPU path, small nets, rollouts until the GPU path does them |

Check the G and P vCPU quotas first, since they start at zero on new
accounts. SkyPilot takes `accelerators: L4:1`. Development needs a GPU VM,
such as an interactive `sky launch` of a g6.xlarge.

## Plan

### Phase 0: measure (CPU, now, small)

- **A `noise` command:**
  - It plays K positions with a fixed net and no training.
  - For each position it computes the Bellman, sextet and sampled targets
    on the same position, and the per-sample gradient.
  - It reports `σ_d²` per backup, `σ_s²`, `|G|²` and `B_noise`, in total
    and per layer.
- **Run it on checkpoints we have:**
  - money256's dmp, cubeless, cubeful and money stages;
  - grow256;
  - cube0c.
- **Batch `trainer_step`'s re-forwards** through `net_values`.

Its numbers set the first B, the backup switch points and the layer
profile.

**First results** (`noise 50000`, seed 11, 256,256 relu; noise scale
`tr Σ / |G|²` of the whole net, and of the input layer and the output):

| net | td rms | design | Bellman | sextet | sampled | input / output (Bellman) |
| --- | --- | --- | ---: | ---: | ---: | --- |
| money256 dmp at 100k games | 0.069 | 3.0 | 501 | 554 | 1,734 | 592 / 205 |
| dmp 1M | 0.059 | 3.1 | 16 | 19 | 83 | 104 / 4.8 |
| dmp 5.5M | 0.023 | 1.8 | 1,892 | 4,336 | 57,720 | 3,736 / 1,131 |
| cubeless 100k | 0.068 | 3.3 | 27 | 33 | 160 | 79 / 8.6 |
| cubeless 1M | 0.053 | 2.7 | 508 | 683 | 4,533 | 834 / 311 |
| cubeless 5.5M | 0.029 | 1.6 | 1,693 | 4,145 | 55,630 | 6,446 / 666 |
| cube0 (cubeful, cube at 0-ply) | 0.028 | 1.5 | 833 | 1,924 | 24,000 | 2,116 / 277 |

The money256 nets of the cube stages were trained with the cube at 1-ply.
Under today's 0-ply cube their td rms is about 0.14, five times cube0's,
and cube decisions they were never trained toward dominate their
gradients. They are left out of the table.

What they say:

- **The useful batch is large, and it grows.**
  - Converged nets have a noise scale near 1,000 to 2,000 under Bellman, and
    about 25,000 to 58,000 under sampled.
  - So under Bellman, batches into the hundreds should still nearly scale
    linearly. That is good news for the GPU: B in the low thousands is not
    wasteful late in a run.
  - The scale is small (16 to 30) while the net is learning fast: dmp at
    1M games, and cubeless just after its transfer from dmp. So B should
    start small and rise. (At 100k games, dmp's net is still near random
    and its mean gradient small, which makes its scale large.)
- **When to switch backups.**
  - Late in a run, the sampled gradient's variance is about 30 times
    Bellman's, which agrees with PureTD's loss floors (about 40). That is
    above Bellman's cost ratio (5 to 16 on CPU), so Bellman is cheaper per
    unit of information.
  - Early in a run, at dmp 1M games, the ratio is about 5, so sampled is
    cheaper.
  - Sextet's ratio to Bellman goes from 1.2 early to about 2.3 late, near
    its cost ratio (about 3). So late in a run sextet and Bellman cost
    about the same per unit of information.
  - This is the volume-first schedule that schedule256 found, and it
    gives a rule for the switch: change backup when the trace ratio
    passes the cost ratio.
- **Per layer.** The input layer's noise scale is 3 to 20 times the
  output's. Its gradients are noisier relative to their mean, so a single
  SGD rate is too high for the input layer or too low for the output. That
  is the opposite direction to the pilot PBT's picks, which came from a
  128-wide net early in training; check it again with PBT.
- **Correlation.** Without the cube, plies of one game are positively
  correlated (design effect 1.6 to 3). A batch of consecutive plies is
  worth a half to a third of independent ones, so lockstep games are the
  right way to batch. Under the cube the effect is near 1.5 for cube0.

**At batch 1024 on the GPU: is Bellman needed? Is sextet?** (Measured
2026-12-09.) `noise 200000`, seed 11, on the best net of each
rules, all trained by the GPU recipe (adam, batch 1024, sextet), so late
in a run. Noise scale `tr Σ / |G|²` of the whole net:

| net | Bellman | sextet | sampled | sextet / Bellman | sampled / Bellman |
| --- | ---: | ---: | ---: | ---: | ---: |
| `gpurules/dmp-s1`, 512,512 | 1,721 | 8,525 | 154,700 | 5.0 | 90 |
| `gpurules/cl-s1`, 512,512 | 549 | 2,387 | 41,760 | 4.3 | 76 |
| `optsplit2/gadam-s1`, 512,512 cubeful | 3,171 | 12,470 | 196,100 | 3.9 | 62 |
| `deep3` dlo-s1, 512,512,512 cubeful | 472 | 2,600 | 44,630 | 5.5 | 95 |
| `gpurules/mgadam-s2`, 512,512 jacoby | 1,544 | 6,628 | 108,500 | 4.3 | 70 |

The ratios are larger than the 256,256 nets' above (sextet 2.3, sampled
30): these nets are further on, and their mean gradient smaller.

In the critical-batch model, the time to a given loss at batch B is
about the cost of a ply times `1 + B_noise / B`. At B = 1024:

- **Sampled against Bellman.** The GPU's cost ratio is 9.2 (215,000
  against 23,300 plies/s, "The GPU" in README.md). Sampled needs 27 to
  57 times as many plies here, so it reaches the same loss 3 to 6 times
  slower than Bellman. The batch does not cover sampled's dice noise: it
  would break even only at B of 4,500 to 20,000.
- **Sextet against Bellman.** Sextet needs 2.2 to 3.5 times Bellman's
  plies at B = 1024, the most at dmp. Its cost ratio on the GPU is not measured
  (README's table has no `gpu learn` figure for it); by evaluations it
  is about 3.5 (6 rolls to 21). At 3.5 sextet and Bellman cost about the
  same, sextet 0.6 to 1.0 of Bellman's time; at 2, Bellman is 1.1 to 1.7
  times faster. Sextet's break-even batch at 3.5 is 190 to 1,000, so at
  1024 they are level.

So the prediction is that at batch 1024 late in a run, **Bellman is
needed over sampled** (3 to 6 times), and **sextet is about as good as
Bellman**, the choice resting on sextet's GPU plies/s, which is the
first thing to measure (`bench` with `set backup sextet`, `gpu learn`,
on an L4).

Measured (README's "The GPU", 2026-12-09): under `gpu learn`
sextet runs 3.2 to 3.7 times Bellman's plies a second (3.5 at
512,512,512, 3.2 at 512,512,256,256), which puts sextet at 0.6 to 1.0
of Bellman's time to the same loss: level, or a little ahead, so the
GPU recipe's sextet stays. Bellman itself measured 14,500 plies/s at
512,512,256,256, not 23,300, so sampled's cost ratio is about 15, not
9.2, and sampled is 1.8 to 3.8 times slower than Bellman late in a run
rather than 3 to 6: still behind, and further behind sextet. Early in a run, when the noise scale is 16 to 500 (the table
above), sampled at 1024 is already past its critical batch and is the
cheapest. This is the model's answer, not an experiment's;
paired arms at equal hours would check it.

Checked (2026-12-17, `docs/experiments/backup1024.md`). Four arms
continued from a money 512,512,256 net for 3 hours each on an L4,
with three paired seeds. All used the recipe at a constant 5e-6.
Results at 0-ply, over the last hour, against sextet:

- Sampled is behind on all four benchmarks, by 0.0002 ± 0.0001 on
  `bench-mgadam` (95% over seeds).
- Bellman is level, within 0.0001.
- Sextet for 2 hours then Bellman is level too, so a Bellman finish
  does not pay at this batch.

The model's prediction holds. **On the GPU at batch 1024, sextet stays
the default.** The experiment did not test early training, where the
model favours sampled.

### Phase 1: lockstep engine (CPU, reference)

- **Changes:**
  - `set games N`;
  - per-game RNG streams;
  - the ragged batch and the segmented reduction;
  - the `Evaluator` and `Learner` interfaces;
  - k = N/B steps per lockstep step;
  - the optimizer sidecar;
  - EMA.
- **CPU learner:** batched over samples, reusing `forward_batch`'s blocked
  kernels for the backward GEMMs. That alone fixes sampled training's poor
  thread scaling.
- **Tests:**
  - N = 1 matches today bit for bit;
  - N > 1 gives the same weights at any thread count;
  - smoke checks for the new settings and their errors;
  - ASan and TSan.

### Phase 2: CUDA evaluator and learner

- **Build:**
  - `make CUDA=1`;
  - the encoding kernel;
  - the GEMMs;
  - the reductions;
  - the device learner in a CUDA graph;
  - pipelined cohorts.
- **Tests:**
  - a parity test against the CPU evaluator and learner;
  - a determinism test on a fixed device;
  - a smoke script as a SkyPilot job.
- **Bench:**
  - plies/s against N, for each backup and width (256², 512²);
  - on g6, g5 and g6e;
  - the CPU share;
  - the learner share.

Gate: the plies per dollar against a c8i, under Bellman at 512².

### Phase 3: rate against batch (GPU)

- **Grid:** B ∈ {64, 256, 1k, 4k} × 5 rates × 2 seeds × {Adam, SGD with a
  profile} × {sampled, Bellman}.
- **Rules and length:** cubeful, from money256's cubeless net, at 256² and
  then 512².
- **Hardware:** many arms per GPU, as above.
- **Measure:**
  - 0-ply loss against games;
  - the cost of k (staleness);
  - whether rates scale linearly or as √B;
  - the critical B, compared with Phase 0's prediction.

### Phase 4: PBT on the GPU

- An in-process population over rates, and B on the GPU.
- Benchmark-loss fitness, EMA, and 3-seed confirmation.
- Run it on the cube stages, cubeful then Jacoby.

### Phase 5: the big nets

- **Grow:** with `widen` and `deepen`, 256² → 512,512,256 →
  512,512,256,256. Larger is possible if Phase 2's speeds allow.
- **Curriculum:** dmp → cubeless → cubeful → Jacoby.
- **Within each stage:**
  - sampled at a large B, then sextet, then Bellman, switching where
    Phase 0's ratios say on this hardware;
  - PBT's schedule;
  - a final anneal, or a step up in B;
  - EMA.
- **Judge:** 0-ply loss on our cubeful and Jacoby benchmarks, with
  PureTD's released net (`../puretd-compare`) as the outside bar.

## Further: what the GPU makes possible

- **Move generation on the GPU.**
  - `expand` ported to CUDA: one warp or block per game, the 32-byte state
    in registers, and deduplication through a per-game hash in shared
    memory.
  - That makes self-play fully resident on the device, with nothing
    crossing PCIe but checkpoints. It is the only way to feed an H100.
  - The golden digest and `test/reference.c` are a ready-made oracle: it
    must match play for play, in the same order.
  - Worth doing once Phase 2 shows the CPU as the bottleneck.
- **Rollouts and benchmarks on the GPU.**
  - A rollout is 1296 × alternatives games in lockstep, which is exactly
    this engine.
  - Bigger and better benchmarks make a sharper fitness for PBT and a
    tighter key metric.
  - That would replace the c7i.48xlarge shards in `docs/rollouts.md`.
- **Targets with less bias, not just less variance.**
  - Batching only removes variance. Bootstrapping from V is the remaining
    error, and a deeper target reduces it.
  - Option: a 2-ply target with pruning: the 0-ply top few plays per roll,
    each backed up over the opponent's 21 rolls. That is about 15k
    evaluations per ply, about 40 times Bellman.
  - Affordable on the GPU for a final stage, which is PureTD's own open
    TODO.
- **Larger nets.** On the GPU, cost scales with FLOPs, so widths of 1024
  become reachable. Play, `hint` and `score` stay on the CPU, so a net
  still has to be fast enough at 0-ply there.
- **Distillation:** a large net's 0-ply values, or 2-ply targets, as
  labels for a smaller, faster net used in play.

## What not to do (yet)

- **Multi-GPU data parallelism, or actors and learners on separate
  machines.** That brings large changes to determinism and staleness, for
  scale we have not run out of. A population across GPUs comes first.
- **Comparisons at equal games across different hardware or different
  backups.** Equal training hours, on the same hardware, is the rule.
- **bf16 or TF32 for training evaluations** before measuring their effect
  on 0-ply loss.
