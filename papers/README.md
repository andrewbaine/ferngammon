# Papers

The work ferngammon builds on, with what it takes from each. The papers are
cited here and not checked in: most are not ours to redistribute. Keep
local copies in this directory if you like; `*.pdf` here is gitignored.

## Backgammon

- **PureTD.** Alex Strehl, *PureTD: Self-Play Reinforcement Learning for
  Backgammon*, 2026. <https://github.com/alexstrehl/puretd> (MIT).
  Sampled and exact Bellman backups for TD(0), and the cube learnt by
  self-play as ordinary actions: training trains a cube decision toward
  `hold`, `2 * owned` or 1, as PureTD does (`README.md`, the cube).
- **Lin.** Andrew Lin, on learning cube action by self-play RL, as PureTD
  credits. <https://ieeexplore.ieee.org/document/9382451/>
- **TD-Gammon.** Gerald Tesauro, "Temporal Difference Learning and
  TD-Gammon", *Communications of the ACM* 38(3):58–68, 1995. The input
  encoding (`src/encode.*`, by way of speedy's `TesauroEncoder`) and the
  sampled backup, the one roll thrown.
- **Hilton.** Jacob Hilton, backgammon, the "1-ply amplified equity
  estimate". <https://github.com/jacobhilton/backgammon>. The exact
  Bellman backup over all 21 rolls, by way of PureTD.
- **GNU Backgammon.** <https://www.gnu.org/software/gnubg/>. Not a paper,
  but the reference for the game at the prompt, position IDs and bearoff
  databases. See `docs/licensing.md` for what fern may and may not take
  from it.

## Learning

- **TD learning.** Richard S. Sutton, "Learning to Predict by the Methods
  of Temporal Differences", *Machine Learning* 3:9–44, 1988.
- **Net2Net.** Tianqi Chen, Ian Goodfellow and Jonathon Shlens,
  "Net2Net: Accelerating Learning via Knowledge Transfer", ICLR 2016.
  <https://arxiv.org/abs/1511.05641>. `widen` and `deepen`: a bigger net
  that computes the same function (`src/net.h`).
- **Adam.** Diederik P. Kingma and Jimmy Ba, "Adam: A Method for
  Stochastic Optimization", ICLR 2015. <https://arxiv.org/abs/1412.6980>.
  `set optimizer adam`.
- **AdamW.** Ilya Loshchilov and Frank Hutter, "Decoupled Weight Decay
  Regularization", ICLR 2019. <https://arxiv.org/abs/1711.05101>. Weight
  decay apart from the gradient.
- **Population based training.** Max Jaderberg et al., "Population Based
  Training of Neural Networks", 2017.
  <https://arxiv.org/abs/1711.09846>. `tools/pbt.sh`.
- **He initialisation.** Kaiming He, Xiangyu Zhang, Shaoqing Ren and Jian
  Sun, "Delving Deep into Rectifiers", ICCV 2015.
  <https://arxiv.org/abs/1502.01852>. `set init he`.
- **Glorot initialisation.** Xavier Glorot and Yoshua Bengio,
  "Understanding the Difficulty of Training Deep Feedforward Neural
  Networks", AISTATS 2010. `set init xavier`.

## Speed

- **Vanhoucke.** Vincent Vanhoucke, Andrew Senior and Mark Z. Mao,
  "Improving the Speed of Neural Networks on CPUs", NIPS 2011 Deep
  Learning and Unsupervised Feature Learning Workshop.
  <https://research.google/pubs/pub37631/>. Data layout, batching and
  SIMD for a net on a CPU, and fixed-point arithmetic, which fern does
  not use.

## Random numbers

- **PCG.** Melissa E. O'Neill, "PCG: A Family of Simple Fast
  Space-Efficient Statistically Good Algorithms for Random Number
  Generation", Harvey Mudd College HMC-CS-2014-0905, 2014.
  <https://www.pcg-random.org/>. `src/rng.h`.
- **SplitMix.** Guy L. Steele Jr., Doug Lea and Christine H. Flood,
  "Fast Splittable Pseudorandom Number Generators", OOPSLA 2014. The
  splitmix64 mix that seeds rollout dice.
