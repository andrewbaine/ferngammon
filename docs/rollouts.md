# Rollout benchmarks

A benchmark is a file of hard decisions, each with the rolled-out equities
of its alternatives. A net, or a net with a search, is scored by the equity
it gives up against the rollout ("Scoring").

Making one takes two steps:

1. `sample` plays the net against itself at n-ply and writes the hard
   decisions it meets: move decisions with their candidate plays, and cube
   decisions.
2. `rollout` rolls out every decision of a sample file and writes the
   benchmark. It runs anywhere; large runs go to AWS through SkyPilot, split
   into shards that can be stopped and resumed.

The spec first fixes terms and conventions, then says what a rollout
estimates, what must always hold, and what each setting is guaranteed to
improve. The steps, the file format and the operations follow. The cost of
each search depth is in the appendix.

This takes ideas from gnubg's `.bm` files, which speedy reads, but it is a
format of fern's own: it needs the cube, cube decisions and standard errors,
which `.bm` has none of.

## Terms

- **Decision.** A position where the player on roll has a choice: a move
  decision (the roll is known; which play?) or a cube decision (before the
  roll; double, and if so take or drop?).
- **Mover.** The player on roll at the decision. Every equity in a file is
  theirs.
- **Alternative.** One option of a decision whose value is rolled out: a
  candidate play, or one of ND and DT.
- **Candidate.** A play kept for a move decision, written as the position
  it leads to.
- **ND, DT, DP.** No double; double and take; double and drop. DP is always
  +1 and is never rolled out.
- **Record.** One line of a file, holding one decision: `m` for a move
  decision, `c` for a cube decision. One `c` record answers both double or
  not and take or drop.
- **Weight.** How many times sampling met a decision.
- **`E0`.** The net's value of a position, for the player on roll.
- **π.** The rollout player: the net, playing both sides as the rollout
  settings say.

Letters used throughout:

| letter  | meaning                                          |
| ------- | ------------------------------------------------ |
| `s`     | the decision's position                          |
| `t`     | any position                                     |
| `x`     | a candidate's position, the opponent on roll     |
| n       | a search depth, in plies                         |
| `N`     | the most candidates a move decision keeps        |
| `delta` | the candidate window below the best              |
| `G`     | games per alternative, a multiple of 1296        |
| `T`     | plies before a rollout game is cut off           |
| `i/k`   | shard `i` of `k`                                 |

"Parameters" below adds the symbols for the other settings and for the
quantities they determine, such as the budget `B`.

## A benchmark belongs to one net

A benchmark is made with one net, and both steps play under that net's
rules. No setting changes them. The equities in a file mean what they mean
under its rules:

| rules    | fern's name | cube | gammons                       | `c` records |
| -------- | ----------- | ---- | ----------------------------- | ----------- |
| dmp      | `dmp`       | no   | never count                   | no          |
| cubeless | `cubeless`  | no   | count                         | no          |
| cubeful  | `cubeful`   | yes  | always count                  | yes         |
| money    | `jacoby`    | yes  | count once the cube is turned | yes         |

A dmp benchmark and a cubeless benchmark of the same positions are
different files. The header identifies the net by the FNV-1a 64 hash of the
checkpoint file's bytes, so the link survives the file being copied, moved
or renamed.

## Plies

A ply is one turn: the cube action, if there is one, then the roll and the
play. A ply ends when the turn passes or the game ends.

- **A roll with no legal play is a ply.** The dice were thrown and the turn
  passes; fern already makes the pass the play (`state_next`).
- **A double and drop is a ply.** It is a complete turn that ends the game.
  It has no roll, so it has no luck term and no move decision.

So double, take, 8/5 6/5; then 8/4 6/4; then 24/23 24/22; then double, drop,
is 4 plies.

### Counting

Three kinds of number, each counted as gnubg counts it:

- **Depths count from 0.** An n-ply search looks n plies past the decision:
  0-ply is the bare net, 1-ply averages one roll, 2-ply two.
- **Plies in a rollout count from 1.** Ply 1 is the first turn after the
  decision: the opponent's after a candidate, the mover's for ND and DT. A
  candidate's own move comes before ply 1. `T` is a count of these plies.
- **Indexes count from 0:** game `g` of a rollout, ordered roll `a` (0 to
  35), a record's index in a sample file, and shard `i` of `k`.

## The cube: location at a decision, level in a game

A decision needs only the cube's location: centred, the mover's or the
opponent's. That is all the net sees, it decides who may double, and it is
all the Jacoby rule depends on (`rules_points` asks only whether the cube is
centred). Equity is per unit of the cube, so a decision is the same at any
cube level, and files hold no level.

A rollout game does track the level, because doubles inside the game change
what it is worth. Every rollout starts at `cube_turns = 0`, the cube at 1
wherever it lies, and a game ends worth its points times `2^cube_turns`.
Two double/takes then a gammon is +8; no doubles then a lost backgammon is
-3. The cap of 12 doublings (`CUBE_TURNS_MAX`) therefore counts only the
doublings made inside the game.

### Rebuilding a decision's state

A position ID holds only the checkers. A decision's state is rebuilt as:

- the checkers from the ID, with the mover on roll;
- the cube's location from the record's cube field, and `cube_turns = 0`;
- for a `c` record, `can_double` true. The mover may double, so a `c` record
  never has the cube `o`;
- for an `m` record, `can_double` false. The roll is already thrown, and
  `state_next` sets it for the successors.

## Evaluation at n-ply

`E` is the equity of the player on roll, before they roll, per unit of the
cube. `t^` is `state_double(t)`: the player on roll has doubled and been
taken, so the other side owns the cube and the doubler is still on roll and
cannot double.

- `E0(t)` is the net's value of `t`. The net is trained with the option to
  double, so `E0` already counts the cube decision at `t`. A position whose
  game is over is worth exactly what the rules score it, as in `net_value`.
- `Hn(t)`, for n >= 1, is the equity of holding: the player on roll rolls
  without doubling. It is the dice-weighted mean over the 21 rolls of
  `-E(n-1)(b)`, where `b` is the roll's best play by 0-ply.
- `En(t)`, for n >= 1, decides the cube first, as training does. If the
  rules have a cube and the player on roll may double, let `ND = Hn(t)` and
  `DT = 2 Hn(t^)`, both per unit of the cube before the double. Then `En(t)`
  is `ND` when `min(DT, 1) <= ND`, and `min(DT, 1)` otherwise; the `min` is
  the opponent's take or drop. This is `cube_action`. Otherwise
  `En(t) = Hn(t)`.

Every node of the tree decides its own cube with the depth it has left, and
moves inside the tree are always chosen at 0-ply. `E1` is exactly the target
`trainer_ply` trains `E0` toward, so the search carries on what the net was
trained to do.

- **A play's** n-ply value is `-En(x)`, so the opponent's cube decision is
  part of it.
- **A double** at n-ply, n >= 1, is made when `min(DT, 1) > ND`, and taken
  when `DT < 1`, with `ND = Hn(s)` and `DT = 2 Hn(s^)`. The double and the
  take rest on the same DT, so the two sides never contradict each other.

### What n means

n counts the same thing in every kind of decision: the plies averaged over
after the decision is made.

| decision      | what is decided          | the first of the n rolls is | leaves at          |
| ------------- | ------------------------ | --------------------------- | ------------------ |
| checker play  | the play `x`, roll known | the opponent's              | n plies after `x`  |
| double or not | the cube action at `s`   | the mover's                 | n plies after `s`  |
| take or drop  | the take, giving `s^`    | the doubler's               | n plies after `s^` |

Measured from before the roll, a 2-ply checker play therefore looks one ply
deeper than a 2-ply cube decision, since its own move comes first; gnubg
counts the same way.

**Double or not at 0-ply** is decided like any other choice, from the
net's values of the positions it leads to. `E0(s)` is trained toward
`max(ND, min(DT, 1))`, the value with the decision already made, and
cannot be split back into ND and DT, so the decision reads them from other
inputs: ND is `E0` of `s` with the double declined, the same checkers and
cube with no double available, and DT is `2 E0(s^)`. Training makes the
same decision and so trains those inputs on every turn that reaches them.
Training, play, the sampler, the rollout player and the scorer at 0-ply
all decide the cube this way. At n-ply each decides it at n-ply, as
above: a turn's cube is decided at the depth of its play. A net trained when the cube was decided at
1-ply has seen the declined double only at the opening, and plays the
cube badly at 0-ply.

### Candidates

A move decision's candidates are the best play by 0-ply, then up to `N - 1`
other plays whose 0-ply value is at most `delta` below it, in order of
0-ply value, ties broken by `expand`'s order. Raising `N` or `delta` can
only add candidates, at the end. `N` is at least 2.

The same rule, with its own `N` and `delta`, makes the sampler's play
filter (below).

## What a rollout estimates

For one alternative `a`, three values matter:

| value      | meaning                                                     |
| ---------- | ----------------------------------------------------------- |
| `V*(a)`    | the value under perfect play by both sides                  |
| `Vπ(a)`    | the value when both sides play π to the end of the game     |
| `VπT(a)`   | the same, but cut off after `T` plies and scored with `E0`  |

In version 2, π plays checkers and the cube at 0-ply. The rollout's
estimate `Y` is the mean of `G` game results. Its error has three parts:

```
Y - V*  =  (Y - VπT)  +  (VπT - Vπ)       +  (Vπ - V*)
           noise         truncation bias     player bias
```

- **Noise** has mean zero and shrinks with `G`. It is the only part that
  more computing removes for certain.
- **Truncation bias** is zero with `truncate off`. Otherwise it is the
  net's error at the leaves, which no number of games removes.
- **Player bias** is the price of rolling out with π rather than perfect
  play. Nothing in version 2 changes it.

**A truncated rollout is a search.** Under dmp and cubeless, π's play is
exactly the search's: moves at 0-ply, no cube. So `VπT(x) = -ET(x)` for a
candidate, and a truncated rollout is a Monte Carlo estimate of the T-ply
search value. Under the cube they differ: π decides the cube at 0-ply, the
search with the depth left.

## Invariants

These hold for every record, and each is tested.

1. **Determinism.** Each game result of each alternative is a function of
   the build, the net, the rollout settings, `rollout.seed`, the decision
   and the game index `g`, and of nothing else. Threads, shards, the order
   of the sample file, resuming and the rest of the sample file make no
   difference. Tests: 1 and 4 threads give identical files; shards 0/2 and
   1/2 merged give the unsharded file; a sample file in reverse order gives
   the same records.
2. **Independence of the other alternatives.** A candidate's results do not
   depend on which other candidates the record has. So a record with more
   candidates, from a wider `delta`, repeats the narrower record's
   equities exactly and adds to them. Test: a record rolled out with `N = 2`
   and `N = 4` agrees on its first two candidates.
3. **Prefix stability.** Game `g` depends only on `g`, not on `G`, so the
   first `G` games of a longer rollout are the shorter rollout. Test: the
   sums over the first 1296 games of a 2592-game rollout equal a 1296-game
   rollout's.
4. **Unbiasedness of the dice and of variance reduction.** Stratification,
   common dice and variance reduction leave the expected result exactly
   `VπT`, so `vr on` and `vr off` estimate the same value. Tests:
   - the luck terms of the two stratified rolls sum to zero over a block of
     1296 games, up to rounding;
   - on fixed decisions, `vr on` and `vr off` agree within their errors;
   - under dmp and cubeless, a 1296-game rollout truncated at 2 throws
     every two-roll sequence exactly once and so equals `-E2(x)` exactly,
     up to rounding, with `vr` on or off.
5. **Exact values.** DP is +1. A candidate that ends the game is worth its
   points, with a standard error of 0. With `vr off` and no truncation,
   every game result is ±1 under dmp, and ±1, ±2 or ±3 under cubeless.
6. **Units and order.** Every equity is the mover's, per unit of the cube at
   the decision, and ND and DT are per the cube before the double. A
   record's best candidate comes first, then the rest by loss; losses are
   at least 0 and ascending. The reader checks this.
7. **Conservative standard errors, in expectation.** With games stratified
   by their opening rolls, the plain per-game estimate of the variance
   exceeds the true variance of the mean by a between-strata term that is
   never negative. This follows from the algebra and is not tested.

## Parameters

Every setting that shapes a benchmark, with its header key, and the
quantities they determine together. "What each setting guarantees" gives
the reasoning behind the last column, and "Budget" how to choose them.

**The net and the sampler**

| symbol       | header key                | meaning                                              | range, default          | raising it                                                   | guaranteed |
| ------------ | ------------------------- | ---------------------------------------------------- | ----------------------- | ------------------------------------------------------------ | ---------- |
| net          | `net.hash`                | sets the rules; plays the sampler and π; judges the screen and the leaves | any checkpoint | a stronger net: more realistic positions, smaller player and leaf bias | no |
| `n_s`        | `sample.ply`              | the sampler's search depth                           | >= 0; 2                 | positions closer to strong play, at about 20 times the cost a ply | no (odd-ply effect) |
| `N_p`, `δ_p` | `sample.play-candidates`, `sample.play-delta` | the sampler's play filter       | 8; 0.16                 | a fuller search, at more cost                                | no         |
| `S`          | `sample.games`            | self-play games                                      | >= 1                    | more decisions `D`                                           | yes: a superset |
| `N`          | `sample.candidates`       | most candidates recorded a move decision             | >= 2; 8                 | fewer engine picks outside the candidates; more rollouts; a larger winner's curse | yes: a superset |
| `δ`          | `sample.delta`            | window for recorded candidates                       | 0.16                    | more move decisions, with more candidates each               | yes: a superset |
| `δ_c`        | `sample.cube-delta`       | closeness for a cube decision to be kept             | 0.16                    | more cube decisions                                          | yes: a superset |
|              | `sample.candidate-ply`, `sample.cube-screen-ply` | depths of the candidate filters and the cube screen | fixed: 0 and 0 | | |
|              | `sample.seed`             | the sampler's dice                                   | any                     | other games of the same kind                                 | no change in expectation |

**The rollout**

| symbol       | header key                | meaning                                              | range, default          | raising it                                                   | guaranteed |
| ------------ | ------------------------- | ---------------------------------------------------- | ----------------------- | ------------------------------------------------------------ | ---------- |
| `G`          | `rollout.games`           | games per alternative                                | a multiple of 1296; 1296 | noise variance falls as `1/G`; cost grows as `G`            | yes        |
| `T`          | `rollout.truncate`        | plies before a game is scored by `E0`                | >= 2 or `off`; `off`    | less leaf bias, more noise a game; cost grows as `ℓ(T)`      | no steady trend; no bias at `off` |
| vr           | `rollout.vr`              | the net's luck terms subtracted                      | `on`, `off`; `on` until the pilot | less noise if the net is good; about 20 times the cost a game without the cube, nearly free with it | unbiased: yes; better: no |
| `n_c`, `n_q` | `rollout.checker-ply`, `rollout.cube-ply` | π's checker and cube depth           | fixed: 0 and 0          | a stronger π and less player bias, at a large cost           | no         |
|              | `rollout.stratified-rolls` | opening rolls enumerated                            | fixed: 2                |                                                              |            |
|              | `rollout.seed`            | the dice after the stratified rolls                  | any                     | other noise                                                  | no change in expectation |
| `C`, `P`     | `rollout.bearoff`         | the bearoff database: a game stops at the first race it covers, scored exactly | none, or `load bearoff` | less noise, and none of the net's error in those races | no change in expectation |

**What they determine**

| symbol             | meaning                                                         | depends on                       |
| ------------------ | --------------------------------------------------------------- | -------------------------------- |
| `D`                | records in the benchmark                                        | `S`, `n_s`, `δ`, `δ_c`, the net  |
| `A`                | alternatives a record: its candidates, or 2 for ND and DT       | `N`, `δ`                         |
| `ℓ(T)`             | plies a rollout game plays, on average: `E[min(T, length)]`     | `T`, the phase of the game       |
| `c`                | CPU a ply played                                                | vr, the cube, the encoding       |
| `B`                | the rollout's cost: `D x A x G x c x ℓ(T)`, `A` taken as a mean | all of the above                 |
| `b_Δ(T)`, `σ²_Δ(T)` | the bias and the per-game variance of a loss, truncated at `T` | the net, `T`, vr; the pilot measures them |

## What each setting guarantees

A setting is a **Pareto improvement** if it never makes any part of the
error worse in expectation. It is **guaranteed** if that follows from the
mathematics for every net and every position, not from measurement.

### Rollout settings

| setting                | noise                                    | truncation bias | player bias | cost per decision | guaranteed            |
| ---------------------- | ---------------------------------------- | --------------- | ----------- | ----------------- | --------------------- |
| `G` up                 | variance falls as `1/G`, exactly         | none            | none        | grows as `G`      | yes                   |
| stratified rolls       | no more than with independent dice       | none            | none        | none              | yes; always on        |
| common dice            | a loss's variance falls only if the alternatives' results correlate positively | none | none | none | no; always on |
| `vr on`                | falls only if the luck terms track the results closely enough | none | none | about 20 times, except under the cube | unbiased: yes; better: no |
| `truncate T`           | usually lower                            | added; see below | none       | about `T / 55` of a full game | no            |
| `rollout.seed`         | changes which noise, not how much        | none            | none        | none              | no change in expectation |
| deeper π (later)       | changes                                  | changes         | changes     | far higher        | no                    |

- **`G`.** Each block of 1296 games has independent dice after its
  stratified rolls, so blocks are independent and identically distributed,
  and the variance of the mean is exactly the variance of one block divided
  by the number of blocks. With invariant 3, doubling `G` keeps every game
  already played. More games are the one change that improves a benchmark
  for certain, at a cost in proportion.
- **Stratification** is proportional stratified sampling over the 1296
  equally likely pairs of opening rolls, which never has more variance than
  independent dice. It costs nothing, so it is not a setting.
- **Common dice** leave each alternative's estimate unchanged in
  distribution. For a loss, `Var(Ya - Yb) = Var(Ya) + Var(Yb) - 2 Cov(Ya,
  Yb)`, so they help when the alternatives' results are positively
  correlated, which on the same dice is the usual case but not a theorem.
  They cost nothing, so they are always on.
- **Variance reduction** subtracts the sum of luck terms `L` from the result
  `Y`. `Var(Y - L) < Var(Y)` exactly when `Cov(Y, L) > Var(L) / 2`. If `E0`
  equalled `Vπ`, `Y - L` would not vary at all; with a real net it is a bet
  on the net's accuracy. It also costs: expanding all 21 rolls at every ply
  is about 400 evaluations where playing the roll thrown is about 20. What
  counts is
  efficiency, `1 / (variance x cost)`, and that must be measured: see "The
  pilot".
- **Truncation** replaces the rest of the game with `E0` of the leaf. The
  bias is the leaf's error, `E0 - Vπ`, averaged over the games still going
  after `T` plies and scaled by their cubes. Under dmp and cubeless the
  bound `max |E0 - Vπ| x P(still going after T plies)` cannot grow as `T`
  grows, but the bias itself need not shrink steadily. Under the cube even
  the bound can grow, because the cube's level grows with `T`. Noise is
  usually lower, since `E0` of a leaf varies less than the game's outcome,
  but that too depends on the net.
- **A deeper rollout player,** such as `rollout.checker-ply 1`, changes π
  and so the player bias. Deeper is usually stronger, but not always: gnubg
  found an odd-ply effect, where 1-ply can be no better than 0-ply. Version
  2 fixes the rollout player; the header has keys for it.

### Sampling settings

The sampler plays its games with its own play filter, separate from the
filters that choose what is recorded. So the games depend only on the net,
`sample.ply`, the play filter and `sample.seed`, and the recording filters
only choose what to write from games that are the same either way.

| setting                         | effect on the file                                         | guaranteed |
| ------------------------------- | ---------------------------------------------------------- | ---------- |
| `sample.games` up               | the same games and more: a superset of decisions, no weight lower | yes |
| `sample.candidates` up          | the same games: a superset of move records, each with a superset of candidates | yes |
| `sample.delta` up               | as `sample.candidates`                                     | yes        |
| `sample.cube-delta` up          | the same games: a superset of cube records                 | yes        |
| `sample.ply` up                 | different games, usually closer to strong play             | no         |
| `sample.play-candidates`, `sample.play-delta` | different games                  | no         |
| `sample.seed`                   | different games of the same kind                           | no change in expectation |

- "Superset" is of decisions, with the same weights where the games are the
  same. With invariants 1 and 2, rolling out a superset repeats every result
  already computed, so only the new decisions and candidates are new work.
  Version 1 has no command to reuse an earlier benchmark's results, but the
  invariants make one possible.
- A decision met under two values of `sample.ply` has the same candidates
  and, for the same build and rollout settings, the same rolled-out
  equities. What differs between the files is which decisions they hold,
  their weights, the `action` of `c` records, and the header's counts.

## Budget

For a fixed rollout budget `B`, the decisions `D`, the games `G` and the
truncation `T` trade against one another, since
`G x ℓ(T) = B / (D x A x c)`.

### Games against truncation

For one loss, on a budget of `B_a` an alternative, `G = B_a / (c x ℓ(T))`,
and the error of the loss is

```
MSE(T) = b_Δ(T)²  +  σ²_Δ(T) / G  =  b_Δ(T)²  +  σ²_Δ(T) x c x ℓ(T) / B_a
```

A smaller `T` buys games and less variance a game, and pays in bias. The
best truncation `T*(B_a)` minimises the sum.

- **Small budgets truncate early**, since noise dominates; **large budgets
  truncate late or not at all**, since once the noise is small the bias
  dominates. `T*` grows with the budget whenever `b_Δ(T)` falls and
  `σ²_Δ(T) x ℓ(T)` rises with `T`. That is the usual case but not a
  theorem, since `b_Δ(T)` need not fall steadily.
- **The best error never rises with the budget.** This is guaranteed: with
  more budget the same `T` can be kept with more games.
- **`T = 2` has no noise.** The two stratified rolls throw every two-roll
  sequence once a block, and π is deterministic, so every block of 1296
  games has the same mean: π's two-ply value, which under dmp and cubeless
  is exactly `-E2(x)` for a candidate. `G = 1296` is all it needs, and
  more games are waste; `rollout` warns about it. Truncation therefore runs
  from a 2-ply search, biased and without noise, to a full rollout,
  unbiased under π and noisiest. (The per-game standard errors at `T = 2`
  with `vr on` are not zero, but by invariant 7 they only overstate.)
- **`G` moves in steps of 1296, `T` in steps of one ply**, so on a fixed
  budget `T` is the fine control. Below `1296 x c x ℓ(T)` an alternative,
  `G` is stuck at 1296, and `T` must shrink to fit.
- **`ℓ(T)` is capped by the game's length,** so truncation saves little in
  a race that ends in 15 plies anyway. Version 1 uses one `T` for every
  decision; a later version might choose it by phase.

### Losses, not equities

A move decision turns on paired differences, and on the same dice much of
the candidates' leaf error is shared and cancels. So `b_Δ` is probably far
smaller than the bias of an equity, and truncation is cheaper for move
decisions than equities suggest. This is likely, not guaranteed; the pilot
measures it.

Take or drop is the exception. It compares DT with the fixed number 1, so
nothing cancels and all of DT's bias counts. Cube decisions may need a
larger `T` than move decisions on the same budget.

### Decisions against labels

More decisions `D` reduce the benchmark's sampling error; fewer decisions
with more games or a larger `T` reduce the error of each label. Both errors
can be measured ("Measuring a benchmark"), so the split of a budget
between `D` and `G x ℓ(T)` can be chosen rather than guessed.

## Step 1: sample

`sample <games> <out>` plays `games` games of the loaded net against itself
under the net's rules, both sides at `sample.ply`, and writes the close
decisions met in any of them.

What is usually wanted is a number of decisions `D`, not of games. With
`set sample decisions <D>`, `sample` plays games in order until their
records number at least `D`, finishing the game that gets there, and
`<games>` is the most it may play. `sample.games` records how many it took.
Games run in parallel, but are counted in order and any begun past the one
that got there are left out, so the result is exactly the file a run of
that many games writes, at any thread count. If `<games>` games do not
reach `D`, nothing is written.

### The sampler's play

- **Moves.** The play filter, `sample.play-candidates` and
  `sample.play-delta`, chooses plays by 0-ply as in "Candidates". The
  sampler makes the one with the highest `sample.ply` value.
- **Cube actions** are made at `sample.ply`, as in "Evaluation at n-ply".

The recorded candidates come from a different filter, so the play the
sampler makes need not be among them.

### Which decisions are kept

At every ply:

- **A cube decision,** if the player on roll may double. The screen uses
  the 0-ply equities `ND0` and `DT0`, the cheapest there are. The decision
  is kept if it is close in either way:
  - `|min(DT0, 1) - ND0| <= cube-delta`, double against no double; or
  - `|DT0 - 1| <= cube-delta`, take against drop.
- **A move decision,** for the roll thrown, with the cube as it stands after
  any cube action. It is kept if it has at least two candidates.

Nothing is subsampled. The screen keeps the file to hard decisions, and it
is fixed before any rollout and uses only the position and the net. So the
kept decisions are the decisions this net's self-play meets that the
screen calls close, in the proportions play produces them. The two kinds
pass different screens, so the file's proportion of cube to move decisions
is that of close ones; the header's counts give the proportions before the
screen.

Decisions from one game are not independent: a prime or a game plan runs
through many plies. A scorer that treats them as independent gets error
bars that are somewhat too small, so `sample` records which games met each
decision ("Provenance").

### Repeated decisions

A decision met more than once, such as an opening move, is written once,
where it was first met, with its weight. Two decisions are the same when the
record type, the position, the cube and, for moves, the dice (high die
first) are the same. The screen and the candidates depend only on these, so
a repeated decision always gets the same record.

### Provenance

Alongside `<out>`, `sample` writes `<out>.games`: a line `<record> <game>`
each time a decision is met and kept, where `<record>` is the record's index
in `<out>` and `<game>` the game's index, both counted from 0, in order of
game, then ply. A record's weight is its number of lines. A scorer uses the
file to resample whole games, which is what makes its error bars honest.
The file is not needed by `rollout`, and copies of it go with the benchmark.

Both output paths must be new. The sampler writes unique temporary files,
then publishes provenance before the sample, without replacing any existing
path. Failed publication removes its newly published provenance. A process
killed between publications can leave an orphan `.games` file but no sample;
remove that orphan before retrying with the same name. Cancellation during
sampling discards both temporary files.

### Determinism

Game `g` takes its dice from a PCG32 seeded by a splitmix64 mix of
`sample.seed` and `g`, so the first games of a longer run are the games of a
shorter one. Records are written in order of game, then ply. The file and
its provenance depend only on the net, the settings and `sample.seed`, not
on `threads`.

## Step 2: rollout

`rollout <sample> <out> [<i>/<k>]` rolls out every record of the sample
file, or, with `i/k` where `0 <= i < k`, the records whose index is `i`
modulo `k`.

- **The rollout player π** is the loaded net, which must have the hash the
  sample file names. It plays both sides, checkers and the cube at 0-ply,
  as `net_player` does.
- **A candidate** is rolled out from its position, the opponent on roll.
- **ND** is rolled out from the decision's state with the mover on roll, who
  may not double on that turn.
- **DT** is rolled out from `s^`, the mover on roll, starting at
  `cube_turns = 1`, so its games are worth twice an ND game's. That puts DT
  per unit of the cube before the double.

### Results are the mover's

A game that ends is worth `points x 2^cube_turns` to the winner. The result
is that, plus when the mover won and minus when they lost. A drop inside a
rollout ends the game worth `2^cube_turns` to the doubler, with
`cube_turns` as it stood before the double.

### Dice

`G` must be a positive multiple of 1296; any other count is an error.

- **Stratified rolls.** Game `g` throws two rolls fixed by
  `j = g mod 1296`: the ordered roll `j / 36` first, then `j mod 36`.
  Ordered roll `a` is the dice `(a / 6 + 1, a mod 6 + 1)`. For a candidate
  these are the opponent's roll, then the mover's; for ND and DT, the
  mover's, then the opponent's. Every block of 1296 games throws every
  pair of opening rolls once. The 36 ordered rolls are already the right
  measure: a double gets 1/36, and each non-double 2/36 over its two
  orders.
- **Common dice.** After those two rolls, game `g` takes its dice from a
  PCG32 seeded by a splitmix64 mix of `rollout.seed`, the decision's key
  and `g`. The key is FNV-1a 64 over the record type, the position ID, the
  cube and, for moves, the dice. Every alternative of a decision throws the
  same dice in game `g`.

The dice depend on the decision and `g` alone, which is what invariants 1
to 3 rest on.

### Variance reduction

With `rollout.vr on`, the net's estimate of the luck of every roll is
taken out of the result, as in gnubg:

- **The luck of a roll.** Each ply's cube action comes first. Then all 21
  rolls of the position, with the cube as it now stands, are expanded and
  evaluated in one batch. For roll `r`, `V_r` is
  the value of its best play by 0-ply, for the roller: the largest `-E0`
  over its successors. The luck of the roll thrown is
  `V_r - sum_r' w_r' V_r'`, where `w` is each roll's probability.
- **Scale and sign.** Each luck term is multiplied by `2^cube_turns` after
  that ply's cube action, the scale of the game's points. It is subtracted
  from the result when the mover rolled, and added when the opponent did.
- **No extra cost for the move.** The play made is the best play of the
  roll thrown, which the batch has already valued.
- **Cube actions** are not chance events and have no luck term.
- **The stratified rolls get luck terms too.** Moves and cube actions are
  deterministic, so each first roll leads to one position, from which each
  second roll is thrown once a block. Their terms therefore sum to zero
  over every block and change no mean, but they take the opening's luck out
  of each game's result, and so out of its contribution to the standard
  error.

### Truncation

`rollout.truncate` is `off`, which plays every game to the end, or `T`, at
least 2. Any less would waste the stratified rolls, and `truncate 0` would
mean the bare net, which is not a rollout; both are errors.

- A game still going after `T` plies stops at the start of ply `T + 1`,
  before its cube action. It is scored as `E0` of the leaf for the side on
  roll, times `2^cube_turns`, plus when the mover is on roll and minus when
  the opponent is. `E0` includes the cube option, so stopping before the
  cube action loses nothing.
- A game that ends within `T` plies is scored as it ended.
- With variance reduction, the result is the leaf's value with the luck of
  its `T` plies applied.

Truncation is a legitimate setting for a benchmark, not only for testing. A
benchmark is a means to an end, and a truncated rollout is far closer to
perfect play than the bare net: `T` plies of real dice and play before the
net's judgement is used. It buys about `55 / T` times as many decisions for
the same money, and costs a bias that leans toward the benchmark's own net,
whose judgement scores the leaves. A scorer comparing that net with others
should keep this in mind.

### Equities and standard errors

- **A candidate's equity** is the mean of its `G` results. The best
  candidate is the one with the highest equity, which need not be the
  net's choice. Every other candidate's loss is the best's equity minus its
  own.
- **ND and DT** are the means of their results.
- **Standard errors.** An equity's is the standard deviation of its `G`
  results divided by `√G`. A loss's, and that of DT - ND, is the same over
  the per-game differences on the same dice, which is the error the
  decision turns on. By invariant 7 these overstate the true error, in
  expectation.
- **The winner's curse.** The best is the largest of several noisy
  estimates, so its equity is biased upward and the other candidates'
  losses with it. The bias grows with the number of candidates and their
  errors, and shrinks with `G` and with the correlation common dice bring.
  The record keeps every candidate's equity and error, so a scorer can
  allow for it.

### Builds, resuming and merging

- **The build.** The net's sums depend on `NET_LANES` and, under
  `-march=native`, on the CPU, so two builds can differ in the last bits of
  an equity. Invariant 1 holds for one build. The header records the lanes,
  the compiler and the CPU, and `rollout.build`, a hash of the three.
- **Appending.** Each record is appended as one line and flushed when it is
  done, in sample order.
- **Resuming.** If `<out>` exists, `rollout` checks that its header is
  exactly the one it would write, `rollout.build` included, and refuses the
  file if not. It drops a partial last line, skips the records already
  there and carries on. Running the same command again continues an
  interrupted run, which is what makes spot instances usable.
- **Progress.** A log line after each record gives the records done, the
  rate and an estimate of the time left.
- **Merging.** `merge <out> <sample> <shard>...` puts the shards back into
  sample order. It checks that their headers agree apart from
  `rollout.shard`, that all `k` shards are present, and that every record
  of the sample appears once. The merged file has no `rollout.shard` line.

## The format: `fernbm 2`

Version 2 decides the cube at 0-ply, in the screen and in π. Version 1
decided it at 1-ply; its files are refused, with a message that says so,
and must be sampled and rolled out again.

Plain text in UTF-8, one line per record, fields separated by single
spaces. Lines starting `#` are comments.

- Positions are fern's 14-character position IDs, seen from the mover.
- A candidate is the position ID of its position, seen from the opponent's
  side, as `state_next` leaves it.
- Equities and standard errors are written `%.6f`; weights, counts and dice
  are integers.

### The header

The header states everything that determined the file, one setting a line,
so that a reader never needs a default or this document. It includes the
values version 2 fixes, so that a later version that lets them vary needs no
new format, and comment lines that say what the records mean.

- The first line is `fernbm 2`.
- Every setting is a line `<key> <value>`. The key has no spaces; the value
  is the rest of the line and may have spaces, as the CPU's name does. Keys
  are padded to line up the values, and a reader splits at the first run of
  spaces.
- Keys are grouped by step, `net.`, `sample.` and `rollout.`, and always
  written in the order of the table below. Every key is present.
- The header ends at a line `end`. Records follow.
- The header has three parts. The opening comment and the `net.` and
  `sample.` keys, with their comments, are the **sample part**. The
  `rollout.` keys and their comment are the **rollout part**. Last comes
  the **record comment**, which describes the records of this kind of
  file.
- A sample file is the sample part, its own record comment, `end`, and its
  records. A benchmark copies its sample's sample part byte for byte, then
  adds the rollout part and the benchmark's record comment before `end`.
  The sample's record comment is not copied: it describes records the
  benchmark does not have.
- `rollout.sample-hash` is over the whole sample file, header and records.
- Comment lines are for people. A reader skips them, so changing their
  wording never breaks a file, but fern always writes the ones shown here.
- A reader refuses a missing, unknown, repeated or out-of-order key, a
  value that does not parse, and a fixed value it does not support:
  `sample.candidate-ply` other than 0, `sample.cube-screen-ply` other than
  0, `rollout.stratified-rolls` other than 2, `rollout.checker-ply` other
  than 0, `rollout.cube-ply` other than 0, and `rollout.start-cube-turns`
  other than 0.
- A reader checks the counts against each other and the records:
  `sample.cube-kept` is at most `sample.cube-met` and `sample.move-kept` at
  most `sample.move-met`; the records number `sample.records`, and their
  weights sum to `sample.cube-kept + sample.move-kept`. A benchmark that is
  a shard has the records of its shard instead, and does not check the
  sum.

A sample file's record comment:

```
#
# Records, one decision a line, from the side of the player on roll (the
# mover); cube is the cube's location: c centred, m mover's, o
# opponent's.
# c <id> <cube> <weight> <action>
#   a cube decision; action is what the sampler did: nd, dt or dp.
# m <id> <cube> <dice> <weight> <legal> <cand>...
#   a move decision; candidates are positions' IDs, in the net's
#   order.
end
```

A benchmark's header, in full:

```
fernbm 2
# A fern rollout benchmark, or the sample of decisions it is made from:
# hard decisions from self-play by one net. docs/rollouts.md in
# ferngammon describes the format.
#
# The net. Rollouts play under its rules, and equities are in its units.
net.file                 ../runs/jacoby128/2000000.net
net.hash                 9f3c0a1be4d27755
net.games                2000000
net.rules                jacoby
net.encoding             tesauro
net.hidden               128,64
net.activation           relu
#
# The sample: self-play that found the decisions.
sample.ply               2
sample.play-candidates   8
sample.play-delta        0.160000
sample.candidate-ply     0
sample.candidates        8
sample.delta             0.160000
sample.cube-screen-ply   0
sample.cube-delta        0.160000
sample.seed              7
sample.games             5000
sample.plies             271000
sample.cube-met          96000
sample.cube-kept         8100
sample.move-met          262000
sample.move-kept         30500
sample.records           36210
#
# The rollout: how the equities were measured.
rollout.sample-hash      51c2e07d9a83f610
rollout.games            1296
rollout.stratified-rolls 2
rollout.checker-ply      0
rollout.cube-ply         0
rollout.start-cube-turns 0
rollout.vr               on
rollout.truncate         off
rollout.seed             7
rollout.build            0be1c3a59f2e8d44
rollout.build-lanes      16
rollout.build-cc         gcc 13.2.0 fp-contract=fast
rollout.build-cpu        Intel(R) Xeon(R) Platinum 8488C
rollout.shard            0/8
#
# Records, one decision a line. Equities are for the player on roll at the
# decision (the mover), per unit of the cube there; cube is the cube's
# location from the mover's side: c centred, m mover's, o opponent's.
# c <id> <cube> <weight> <action> <nd> <nd-se> <dt> <dt-se> <diff-se>
#   a cube decision: double when min(dt, 1) > nd, take when dt < 1.
# m <id> <cube> <dice> <weight> <legal> <best> <eq> <se> [<cand> <loss> <se>]...
#   a move decision: the best play with its equity, then the other
#   candidates by ascending loss. A candidate is its position's ID.
end
```

The keys:

| key                        | value                                                          |
| -------------------------- | -------------------------------------------------------------- |
| `net.file`                 | the checkpoint as `sample` was given it, for people only; `puretd:<export>` for a PureTD net |
| `net.hash`                 | FNV-1a 64 of the checkpoint's (or export's) bytes; the only check of the net |
| `net.games`                | games the net was trained on                                   |
| `net.rules`                | `dmp`, `cubeless`, `cubeful` or `jacoby`                       |
| `net.encoding`, `net.hidden`, `net.activation` | the net's shape, for people; `puretd` for a PureTD net |
| `sample.ply`               | the sampler's search depth                                     |
| `sample.play-candidates`   | the sampler's play filter: most plays searched                 |
| `sample.play-delta`        | the sampler's play filter: window below the best               |
| `sample.candidate-ply`     | depth of the candidate filters; 0 in version 2                 |
| `sample.candidates`        | `N`: most candidates recorded, at least 2                      |
| `sample.delta`             | `delta`: window for recorded candidates                        |
| `sample.cube-screen-ply`   | depth of the cube screen; 0 in version 2                       |
| `sample.cube-delta`        | closeness for a cube decision to be kept                       |
| `sample.seed`              | the sampler's seed                                             |
| `sample.games`             | games played                                                   |
| `sample.plies`             | plies played in them                                           |
| `sample.cube-met`, `sample.cube-kept` | cube decisions met and kept, before merging repeats |
| `sample.move-met`, `sample.move-kept` | move decisions met and kept, before merging repeats |
| `sample.bearoff`           | `<C> <P> <hash>` of the bearoff database the sampler searched with, whose races it skipped; only when one was loaded |
| `sample.records`           | records written, after merging repeats                         |
| `rollout.sample-hash`      | FNV-1a 64 of the whole sample file, for provenance             |
| `rollout.games`            | `G`, a positive multiple of 1296                               |
| `rollout.stratified-rolls` | opening rolls enumerated; 2 in version 2                       |
| `rollout.checker-ply`      | π's checker play; 0 in version 2                               |
| `rollout.cube-ply`         | π's cube actions; 0 in version 2                               |
| `rollout.start-cube-turns` | `cube_turns` an ND game starts at; 0 in version 2              |
| `rollout.vr`               | `on` or `off`                                                  |
| `rollout.truncate`         | `T`, at least 2, or `off`                                      |
| `rollout.seed`             | the rollout's seed                                             |
| `rollout.bearoff`          | `<C> <P> <hash>` of the bearoff database that ended games, only when one was loaded |
| `rollout.build`            | FNV-1a 64 over the three build keys below                      |
| `rollout.build-lanes`      | `NET_LANES`                                                    |
| `rollout.build-cc`         | `build <hash>;` then compiler/version and floating-point mode |
| `rollout.build-cpu`        | the CPU's model name                                           |
| `rollout.shard`            | `<i>/<k>`, only in a shard's output                            |

Every rollout setting that can change an equity is a `rollout.` key, fixed
or not. The build hash in `rollout.build-cc` covers the source files, the
Makefile, compiler options (including `FPFLAGS`), and compiler predefined
macros for the target. It includes uncommitted changes and works in source
archives; it is independent of the worktree path. Changing compile flags
also rebuilds the objects, so an identity cannot describe stale objects.
Old files without this identity remain readable, but cannot be continued
by a newly identified build.

Resuming parses every completed record, including all numbers and legal
alternatives, and compares its candidate set with the sample. Merge makes
the same checks. A matching prefix alone is not enough.

### The cube field

The cube field is the cube's location from the mover's side: `c` centred,
`m` the mover's, `o` the opponent's. In dmp and cubeless files it is always
`c`. In an `m` record it is the location when the roll is played, after any
cube action: after a double and take it is `o`, though the `c` record
before it has `c` or `m`. A `c` record's cube is never `o`.

### Records in a sample file

```
c <id> <cube> <weight> <action>
m <id> <cube> <dice> <weight> <legal> <cand>...
```

- `action` is what the sampler did: `nd` no double, `dt` double and take,
  `dp` double and drop.
- `dice` is two digits, high die first, as in `31`.
- `legal` is the number of legal plays.
- The candidates follow in the order of "Candidates".

### Records in a benchmark

```
c <id> <cube> <weight> <action> <nd> <nd-se> <dt> <dt-se> <diff-se>
m <id> <cube> <dice> <weight> <legal> <cand> <eq> <se> [<cand> <loss> <se>]...
```

- **`c`.** `diff-se` is the error of `dt - nd`. The right actions follow
  from the numbers: double when `min(dt, 1) > nd`, take when `dt < 1`.
- **`m`.** The best candidate first, with its equity and that equity's
  error; then the others by ascending loss, each with its loss and the
  loss's error.
- **Order.** Records keep the order of the sample file.

The layout, with `<...>` for position IDs and made-up numbers:

```
c <id> c 3 nd 0.412300 0.002100 0.381500 0.003700 0.001900
m <id> o 31 1 16 <cand> 0.221300 0.001200 <cand> 0.034200 0.000800
```

The cube decision is a right no double and a take; the move decision has
two candidates of 16 legal plays. The first real benchmark's records will
replace these.

## Scoring

`score <bench> [<details>]` scores the loaded net, at `set score ply`
(default 0) with its play filter `set score play-candidates` and
`set score play-delta` (8 and 0.16), on a whole benchmark of the net's
rules. The net need not be the benchmark's: comparing nets is what a
benchmark is for.

- **A move decision.** The engine plays as the sampler does: the legal
  play with the highest n-ply value among those its filter keeps by 0-ply.
  It loses the record's loss for that play, 0 for the best. A play that is
  not among the record's candidates was not rolled out: it is charged the
  record's worst loss, which understates the true loss, and counted as a
  miss. The misses say how far the benchmark's candidates fit the engine.
- **Double or not,** on every cube decision. The engine decides by its own
  equities at `set score ply`, the same depth as its moves. It loses the
  rollout's value of
  the right action less that of its own: `max(nd, min(dt, 1))` less `nd`
  if it holds, or less `min(dt, 1)` if it doubles. A double is valued as
  the opponent answering it rightly.
- **Take or drop,** on the cube decisions where the sampler doubled
  (`action` `dt` or `dp`), so that takes are scored in the proportion play
  meets them. The engine takes when its `DT < 1`; it loses the better of
  `-dt` (take) and `-1` (drop) less the one it chose.
- **Weights.** Each decision counts as often as sampling met it.
- **Standard errors.** With `<bench>.games`, which `rollout` and `merge`
  copy from `<sample>.games`, the mean is a ratio over games, and its
  error comes from the variation between whole games: the decisions of one
  game are not independent. Without it, each record is its own unit.

A log line for each kind (move, double, take, all) gives the decisions, the
mean loss and its standard error, the share where the engine chose the
rollout's best, and the misses. `<details>` gets a line a scored decision:
`<record> <kind> <choice> <loss> <best> <miss>`, the record counted from 0.

### Comparing engines

`score <bench> <a.net> <b.net>` scores two nets on the same benchmark and
gives, for each kind, a's mean loss less b's with the standard error of
that difference, computed from the per-decision differences, grouped by
game as the losses are. Most decisions are played alike by two similar nets
and contribute no difference at all, so the paired error is much smaller
than either score's own: on 2,040 dmp decisions two neighbouring
checkpoints scored 0.0055 and 0.0060, each +/- 0.0004, and their paired
difference was -0.0005 +/- 0.0002. It also says how many decisions the two
chose differently, and each one's misses. A last line gives the move
decisions where neither missed, each one's loss on them and the paired
difference, and what each one's misses were charged per move decision.
A miss is charged the record's worst loss, so the charge is the most the
engine's move loss could fall if every play it missed were in truth the
best; the decisions where neither missed are free of that charge. Then
those decisions are split by class of position, a line a class, each
with both losses and the paired difference, its error grouped by game:
no contact, or contact by whether the mover trails the race by 11 pips
or more (behind) and has 2 or more checkers in the opponent's home board
or on the bar (2+ back); and, under rules with a cube, by whether the
cube is centred, the mover's or the opponent's. With `set score cap
<equity>`, each side's loss on a decision counts as at most the cap in
the lines where neither missed, which then say "each loss capped at"; the
other lines and the misses' charge are left whole. A few blunders can
carry a class's mean: on `bench-money/money.bm`, PureTD's
`cubeful-3l-27a728cf` against `deep256/jac-zijkoi-tgxspds2-d998-x-s2/run/
68400000.net`, behind with fewer than 2 back gave -0.0053 +/- 0.0053
uncapped and -0.0000 +/- 0.0009 capped at 0.05, while not behind with 2+
back went from -0.0010 +/- 0.0007 to -0.0011 +/- 0.0004. Either side may be
`puretd:<export>`, a PureTD net (`src/puretd.h`), which decides as it does
in play, at 0-ply whatever `set score ply` says; gnubg is scored by
`tools/gnubg/` instead.

`score-run <bench> <dir> [<every>]` scores every numbered checkpoint of a
run, or those at multiples of `every` games and the newest, oldest first,
each with its paired difference from the one before: a run's progress, and
where it stopped, in one command.

Both leave the session's net alone and use `set score ply` and the play
filter, as `score` does.

The loss is per decision, in the rules' units per unit of the cube, so a
cube decision's loss counts like a move's. gnubg's error rates and
performance ratings are scaled differently; this is plain equity.

### Scoring gnubg

`tools/gnubg/` scores gnubg on a benchmark, as `score` scores a net, so
that a net's loss has an outside engine's beside it. It needs gnubg
1.08.003 and python3; nothing in the build depends on it.

The standard is gnubg 1.08.003, which the agents' sandbox and Ubuntu
26.04's apt have: every `gnubg-<ply>.txt` and every gnubg score in
`docs/results.md` is of that version, since another has other nets and
makes other choices. 1.07.001, the standard until 2026-12-17, chooses
otherwise on 1 to 5% of a benchmark's records. Its moves are as good, but
its doubles at 0 and 1-ply are worse: on `bench-mc0/money.bm` at 1-ply it
loses 0.0162 a double against 0.0041, and 0.0070 against 0.0057 over all
decisions. `run.sh` runs the `gnubg` on the PATH and refuses one of
another version. `-g <gnubg>` names another program and `-i <image>` a
docker image with gnubg in `/usr/games`, such as the sandbox's own
(`docker/agent/`); of these it only prints the version. The
`andrewbaine/gnubg` image is 1.07.001: do not put its scores in a table
of 1.08.003's.

    tools/gnubg/run.sh ../runs/bench-ref/cubeful.bm 0 /tmp/gnubg-0.txt
    tools/gnubg/score.py ../runs/bench-ref/cubeful.bm /tmp/gnubg-0.txt

`run.sh <bench> <plies> <out>` has gnubg choose on every decision at that
depth, in shards side by side (`-j`, default one a processor), through
gnubg's own python (`choose.py`). gnubg plays under the benchmark's rules:
cubeful is a money session, cubeful, without the Jacoby rule or beavers;
cubeless the same without the cube; dmp a 1-point match; jacoby a money
session with the Jacoby rule. The cube is given at 1 wherever the record
says it lies, since a record does not hold its level and gnubg's money
equities per unit of the cube do not depend on it.

`score.py <bench> <choices>` scores the choices as `src/score.c` does,
misses and weights included, with errors over games from `<bench>.games`.
Given a net's `score <bench> <details>` file as well, it gives gnubg's
loss less the net's, paired decision by decision. Fed a net's own choices
it gives exactly what `score` gives.

Two things favour the net. The benchmark was rolled out by a fern net, so
where gnubg disagrees with it, gnubg is graded by fern's play. And a play
of gnubg's that is not among a record's candidates is charged the
record's worst loss, an understatement: 3 to 5% of gnubg's plays are
misses, against none for the net that made the benchmark. Given a net's
details, `score.py` also gives the paired difference on the move
decisions where neither missed, and each one's misses' charge, as
`score <bench> <a> <b>` does. gnubg's 0-ply
is also more than one net: it has its own for races and crashed
positions, and exact bearoff databases.

## Commands and settings

| command                            | does                                   |
| ---------------------------------- | -------------------------------------- |
| `sample <games> <out>`             | self-play with the loaded net          |
| `rollout <sample> <out> [<i>/<k>]` | rolls out a sample, or one shard of it |
| `score <bench> [<details>]`        | the loaded net's loss on a benchmark   |
| `score <bench> <a.net> <b.net>`    | two nets, paired decision by decision  |
| `score-run <bench> <dir> [<every>]` | a run's checkpoints, each against the one before |
| `merge <out> <sample> <shard>...`  | joins the shards in sample order; or `merge <out> <sample> <pattern> <k>` |

| setting                                | default | header key               |
| -------------------------------------- | ------- | ------------------------ |
| `set sample ply <n>`                   | 2       | `sample.ply`             |
| `set sample play-candidates <n>`       | 8       | `sample.play-candidates` |
| `set sample play-delta <equity>`       | 0.16    | `sample.play-delta`      |
| `set sample candidates <N>`            | 8       | `sample.candidates`      |
| `set sample delta <equity>`            | 0.16    | `sample.delta`           |
| `set sample cube-delta <equity>`       | 0.16    | `sample.cube-delta`      |
| `set sample decisions <D>\|off`        | off     | (`sample.games` it took) |
| `set rollout games <G>`                | 1296    | `rollout.games`          |
| `set rollout truncate <T>\|off`        | off     | `rollout.truncate`       |
| `set rollout vr on\|off`               | on, until the pilot decides | `rollout.vr` |
| `set seed <n>`                         | time    | `sample.seed`, `rollout.seed` |
| `load bearoff <file>`                  | none    | `sample.bearoff`, `rollout.bearoff` |
| `set score ply <n>`                    | 0       | (not in a file)          |
| `set score play-candidates <n>`        | 8       | (not in a file)          |
| `set score play-delta <equity>`        | 0.16    | (not in a file)          |
| `set score cap <equity>\|off`          | off     | (not in a file)          |

`threads` applies to both steps and is not in the header, since it changes
nothing in the file. Both steps need a net loaded with `load weights`, and
`rollout` refuses a net whose hash differs from the sample file's.

## Running on AWS

A sample runs as one SkyPilot managed job: `tools/sky/sample.yaml` runs
`tools/sky/sample.sh` on a 64-vCPU spot VM, and

```
tools/sky/sample-launch.sh <run> <net> <settings>
```

launches it with the net and `settings`, a fern script of `set seed` and
`set sample` lines. The job puts them in `s3://fern-runs/samples/<run>/`
("Inputs", below) and writes `sample.bm`, `sample.bm.games`, `sample.log` and `machines` beside them,
and `done` last. A sample is made in one go, so a preempted job starts it
again. Roll it out as below, from the bucket or from a copy of it.

Large rollouts run as SkyPilot managed jobs, one per shard:
`tools/sky/rollout.yaml` runs `tools/sky/rollout.sh` on a spot VM, and
`tools/sky/rollout-launch.sh` launches a run's shards, with its inputs, with
`sky`, which must be on PATH. The jobs share
`s3://fern-runs` (us-east-2) with fern's training experiments.

- **Bucket.** A run is `s3://fern-runs/rollouts/<run>/`:
  - `net.net`, the sample's checkpoint; `sample.bm`; `settings`, a fern
    script of `set seed` and `set rollout` lines; `commit`, the commit
    of the first launch;
  - `launch-<time>-<commit>`, one for each launch that has started: a line
    of its time, its commit and the shards it launched. Runs from before
    2026-12-17 have these lines in one file, `launches`;
  - for each shard, `shard-<i>-of-<k>.bm`, its `.log`, the `.machines` it
    ran on, and `.done` when it is finished.
- **Inputs.** The launch scripts need no AWS credentials. SkyPilot copies
  the inputs to each VM, and the job's first step, `tools/sky/inputs.sh`,
  puts them in the bucket with the cluster's role. Where the run has one
  already it must be the same, or the job fails before any work. A sample
  given as `s3://fern-runs/samples/<run>` is fetched by that step instead,
  with its `.games`, and checked the same way; the job fails if that run
  has no `done` yet. A session that can read the bucket makes the same checks before it
  launches, and refuses there.
- **Instances.** `c7i.48xlarge` spot instances in us-east-2 only, one type
  for every shard of a run, so that every shard has the same build. fern is
  built on the instance, with `-DNET_LANES=16` where the CPU has AVX-512,
  in seconds. A shard continued on a different build is refused, not
  mixed: the job then fails, and the shard must be started afresh.
- **A job:**
  1. copies the inputs from the bucket, and its shard too if an earlier
     attempt left one;
  2. runs `rollout` on every CPU, or `THREADS`;
  3. copies its shard up every 5 minutes and at the end, then writes
     `.done`.

  Writing locally and copying the whole file avoids appending to an object
  in S3.
- **Preemption.** SkyPilot restarts a preempted job, which continues its
  shard, losing at most the records of its last 5 minutes.
- **Launching:**

  ```
  tools/sky/rollout-launch.sh <run> <net> <sample> <settings> <k> [i ...]
  ```

  `<sample>` is a local file, or `s3://fern-runs/samples/<run>` for what a
  finished `sample-launch.sh` run left there, which needs no copy here and
  so no access to the bucket.

  Inputs are put in the bucket only if the run has none, and refused if
  it has others, so launching again to restart a shard is safe; a shard that is
  done is skipped.

  Shards built from different sources do not merge: `merge` refuses them
  as made by "another net, setting or build", after they have cost their
  rollout. So a launch is refused if `src/`, the `Makefile` or
  `tools/fingerprint.c`, the sources of the build id, differ from those of
  any earlier launch's commit; for a run with no record of launches, those
  of its `commit`, once it has a shard. A launch that has started is not
  checked again, so its preempted shards go on whatever came later. To relaunch a shard of
  such a run, launch it from the commit named in the refusal, from a
  clean worktree:

  ```
  git switch --detach <commit>
  tools/sky/rollout-launch.sh <run> <net> <sample> <settings> <k> <i>
  git switch -
  ```

  `ANY_BUILD=1` launches anyway, with a warning, for a shard that will
  not be merged with the others. A launch from an older commit runs that
  commit's `rollout-launch.sh`: before 2026-12-17 it needs AWS credentials
  that write the bucket, and before 2026-12-10 it neither checks nor
  records the launch.
- **Joining.** When every shard is done:

  ```
  aws s3 sync s3://fern-runs/rollouts/<run>/ <dir>/
  fern --exec merge <dir>/bench.bm <dir>/sample.bm <dir>/shard-%d-of-<k>.bm <k>
  ```

  `merge` also takes the shards' names one by one, but a command line holds
  only 16 words, so a pattern is the way for many shards.
- **The API server.** `sky` talks to the SkyPilot API server in the
  container `fern-sky-api`, which asks for a password and holds only a
  scoped AWS key (`tools/sky/server.md`). Every `tools/sky/*-launch.sh`
  brings it up first if it is down (`tools/sky/api.sh`), and stops if
  `sky` is not logged in to it: without the password in its endpoint,
  `sky` starts a server of its own on the Mac instead. Such a server
  keeps the cwd of the shell that started it, and started from an
  agent's worktree it loses that cwd when aoe deletes the worktree: every
  launch after that half fails, with `Failed to rsync up ...
  original_user_yaml` (rsync code 3) or getcwd errors, and jobs that are
  registered but sit PENDING. Seen on 2026-12-09, before the container.

## Cost

Estimates for the retired tesauro+derived encoding at about 3 us an
evaluation, over games of about 55 plies; tesauro, now the only encoding,
is cheaper, since it computes no contact features. Both commands log their measured rates, and those are the figures to
trust before a large run.

- **Sampling.** Every ply is played at 2-ply: a few plays at 9,000 to 34,000
  evaluations each, and a cube decision at 26,000 to 34,000 whenever a
  double is possible (table in the appendix). That is up to about 150,000
  evaluations a ply, up to 25 s a game. If one ply in five gives a kept
  decision, sampling costs about 2 s a decision, nothing beside its
  rollout.
- **Rollouts.**
  - A game with `vr off` and no cube evaluates only the roll thrown: about
    20 evaluations a ply, 3 ms a game. With `vr on` it is about 400 a ply,
    70 ms a game.
  - Under the cube, the 0-ply cube actions cost two evaluations a ply
    whenever the player on roll may double, so a game costs about what
    it does without the cube. These costs were measured in version 1,
    whose 1-ply cube cost about 800 evaluations a ply.
  - A move decision with 5 candidates, a guess at the average that
    `sample` will report, and 1296 games: about 7.5 CPU-minutes with
    `vr on` and no cube, 20 seconds with `vr off`, 15 minutes under the
    cube. A cube decision, two rollouts: about 6 CPU-minutes.
  - 10,000 cubeful decisions: about 2,000 CPU-hours, or 10 hours on a
    handful of 192-vCPU spot instances.
  - Truncation divides these by about `55 / T`: at `T = 11`, about 400
    CPU-hours for the same 10,000.

## Measuring a benchmark

A benchmark exists to estimate an engine's weighted mean equity loss over
its decisions, `L(A)`, and above all the difference `L(A) - L(B)` between
two engines. Its quality is how accurately it does that. The error has four
sources, each measurable:

| source            | the question                         | measured by                                      |
| ----------------- | ------------------------------------ | ------------------------------------------------ |
| decision sampling | are there enough decisions?          | resampling whole games, with `<out>.games`       |
| label noise       | are the rollouts long enough?        | the standard errors, checked by a second rollout |
| label bias        | are π and `T` good enough?           | a stronger reference on a subset                 |
| validity          | does the score follow real strength? | `match` results between nets                     |

### From the file alone

These cost nothing and a tool can print them for any benchmark:

- **Resolved fraction.** The share of move records whose second-best loss
  is more than twice its error, and of cube records whose actions are
  clear by twice the error. Unresolved records add noise and do not
  separate engines.
- **Expected mislabels.** For each candidate, about `Φ(-loss / se)` is the
  chance it is in fact better than the listed best, under π. Their sum,
  weighted, is the expected number of decisions with the wrong best.
- **Noise floor.** The loss a perfect-under-π engine would still be charged
  because the labels are noisy, from the same numbers. Engines scoring near
  the floor cannot be ranked against each other.
- **Headroom.** The score of a random pick among the candidates. A good
  benchmark spreads engines widely between the floor and that.

### With more computing

- **A second rollout.** A subset rolled out again with another
  `rollout.seed`; how often the two agree on the best candidate and the
  cube actions. This checks the standard errors directly; by invariant 7
  they should if anything run high.
- **A stronger reference** on a subset measures label bias:
  - a stronger π, such as `rollout.checker-ply 1` or a better net, once
    later versions allow it: if the labels barely move, they are stable;
  - gnubg's rollouts, which speedy already runs on AWS: dmp is its 1-away
    1-away score, and cubeless and Jacoby money are standard settings;
  - exact bearoff values, in the endgames they cover (`load bearoff`);
  - `truncate off` against `T`, which the pilot does.
- **Validity.** Score a ladder of nets whose strengths `match` and
  `compare` have measured, such as the checkpoints of `../runs/dmp128`, and
  check that the scores rank them as the matches do. The decisions needed
  to separate two nets at 2 standard errors, against the paired games
  `match` needs, says whether the benchmark is worth its cost. The
  benchmark's own net should not score better than its match results
  justify; if it does, that is the home-net bias of its candidates and,
  with truncation, its leaves.
- **Coverage.** For each engine scored, the share of its picks outside the
  recorded candidates. Raising `N` or `δ` is guaranteed to lower it, so this
  is the measure that sets them.

The scorer will compute these; version 1 of this spec only makes them
possible.

## The pilot

Two of the defaults rest on measurement, not on the guarantees: variance
reduction, and the truncation a budget calls for. Before the first large
run, on the first benchmark's net (`../runs/dmp128/latest.net`, dmp), on
about 100 sampled decisions:

1. **Variance reduction.** Roll out each decision with `vr on` and
   `vr off` at `G = 1296`, timing both. For each alternative and each loss,
   the ratio of variances, `vr off` over `vr on`, against the ratio of
   costs. `vr on` stays the default only if it wins on efficiency,
   `1 / (variance x cost)`. Under dmp its cost is about 20 times; under the
   cube it is nearly free, so a cubeful net's pilot may differ.
2. **Common dice.** From the same runs, each loss's paired error against
   `√(se_a² + se_b²)`, the error without pairing. This checks that the
   correlation is positive, as the design assumes.
3. **Truncation.** Roll out the same decisions with `T` = 2, 3, 5, 7, 11
   and 17 and with `truncate off`, at the same `G`. For each `T`, against
   `off`: the bias `b_Δ(T)` of the losses, their per-game variance
   `σ²_Δ(T)`, the plies `ℓ(T)`, and how often the best candidate changes.
   Separately for move decisions and, on a cubeful net, take decisions.
   From these, a table of `T*` and `G` for budgets of about 1, 10 and 100
   CPU-seconds an alternative, and the share of the budget best spent on
   more decisions.
4. **A second rollout** of the same decisions with another `rollout.seed`,
   to check the standard errors.

The results go into this document, with the defaults they decide.

### The first pilot, 2026-11-13

`../runs/dmp128/latest.net` (dmp, 128 relu, tesauro+derived, since retired;
1M games), 109 move
decisions from 3 games of 2-ply sampling (seed 2026, 5.9 candidates each),
`G = 1296`, each setting one `c7i.16xlarge` spot job (64 vCPUs, AVX-512).
The reference is the full rollout with variance reduction, seed 1. The
results are in `../runs/pilot/res/`.

| setting           | CPU-s | cost | loss se | bias    | rms Δloss | same best | efficiency |
| ----------------- | ----- | ---- | ------- | ------- | --------- | --------- | ---------- |
| `T = 2`           | 31    | 0.08 | 0.0007  | -0.0076 | 0.023     | 80 / 109  | 1685       |
| `T = 3`           | 50    | 0.13 | 0.0010  | -0.0063 | 0.021     | 88        | 484        |
| `T = 5`           | 73    | 0.20 | 0.0016  | -0.0064 | 0.018     | 89        | 144        |
| `T = 7`           | 124   | 0.33 | 0.0020  | -0.0064 | 0.016     | 90        | 50         |
| `T = 11`          | 176   | 0.47 | 0.0030  | -0.0063 | 0.014     | 91        | 17         |
| `T = 17`          | 254   | 0.68 | 0.0042  | -0.0053 | 0.012     | 98        | 5.7        |
| off, `vr off`     | 22    | 0.06 | 0.0283  | -0.0005 | 0.027     | 64        | 1.5        |
| off, seed 2       | 422   | 1.13 | 0.0084  | -0.0008 | 0.012     | 83        | 0.9        |
| off, the reference | 375  | 1    | 0.0083  | 0       | 0         | 109       | 1          |

CPU-s is the job's wall time on 64 threads; cost is relative to the
reference. Loss se is the rms of the losses' paired standard errors. Bias
and rms Δloss compare each setting's losses with the reference's, for the
same candidates, measured from the reference's best: for the two other full
rollouts that is noise alone, for truncation bias and noise. Efficiency is
the reference's `se² x cost` over the setting's, ignoring bias: how much
cheaper the setting is for the same noise.

What it says, for this net, under dmp:

- **The noise of a full rollout is the reference's own.** A second seed
  differs from the reference by rms 0.012 in a loss, and agrees on the best
  candidate 83 times in 109. That is what `G = 1296` buys in full
  rollouts: half the decisions have a second-best loss under 0.013, and the
  rollout resolves the best at 2 standard errors in only 53 of 109.
- **Variance reduction pays, by about 1.5 times.** It cuts a loss's
  standard error 3.4 times, so its variance 11.6 times, for 17 times the
  CPU. `vr on` stays the default, by a margin small enough to check again
  with each net.
- **Common dice do little:** with them, the losses' errors are close to what
  independent dice would give. They cost nothing, so they stay.
- **Truncation is far cheaper for its noise, and adds a bias.** Every `T`
  makes losses about 0.006 smaller on average than the full rollout's: the
  net at the leaves sees the candidates as closer than play does. Its rms
  difference from the reference, 0.012 to 0.023, is comparable to the
  reference's own noise, 0.012, so at this `G` the reference cannot tell
  how much of it is bias. `T = 17` is as close to the reference as a
  second full rollout is, at two thirds the cost.
- **The comparison needs a better reference.** To measure the truncation
  bias the reference's noise must be well below it: `G = 10368` (8
  blocks) full rollouts of the same decisions, about 3,000 CPU-seconds on
  64 threads a setting, would bring it to rms 0.004.

No default changes yet. The next pilot: the reference at `G = 10368`, and
`T` = 7, 11 and 17 at the `G` each can buy for the reference's cost.

### The second pilot, 2026-11-13

The same net and 109 decisions. The reference is a full rollout at
`G = 10368` (seed 1); against it, a second full rollout at the same `G`
(seed 3), and `T` = 17, 11, 7 and 5 at the `G` each buys for about the same
cost. Each setting was one `c7i.16xlarge` spot job of 45 to 60 minutes.
The results are in `../runs/pilot/p2/res/`.

The second full rollout measures the reference's own noise: rms 0.0029 in
a loss. Taking that out of each setting's difference from the reference
leaves its error against the truth under π:

| setting      | games | CPU-s | bias    | rms error | same best as reference |
| ------------ | ----- | ----- | ------- | --------- | ---------------------- |
| full, seed 3 | 10368 | 3523  | -0.0007 | 0.0029    | 88 / 109               |
| `T = 17`     | 15552 | 2750  | -0.0037 | 0.0093    | 89                     |
| `T = 11`     | 22032 | 2948  | -0.0045 | 0.0117    | 89                     |
| `T = 7`      | 31104 | 2747  | -0.0046 | 0.0140    | 91                     |
| `T = 5`      | 53136 | 3362  | -0.0049 | 0.0155    | 87                     |

What it says, for this net, under dmp:

- **At this budget, full rollouts win clearly.** For the same cost a full
  rollout's error is 0.003, and the best truncation's 0.009, three times as
  large. The error falls steadily as `T` grows, so `truncate off` stays the
  default, and truncation is for quick, rough benchmarks.
- **Truncation's error is mostly bias, not noise.** Its rms error barely
  moves with the games bought, and it is concentrated: at `T = 17`, 19
  decisions of 109 have a loss off by more than 0.02. The mean, -0.004 to
  -0.005, is the smaller part. The net's judgement at the leaves is wrong in
  particular positions, and no number of games averages that away.
- **The best is unresolved only where it does not matter.** Two full
  rollouts at `G = 10368` still disagree on the best in 21 of 109
  decisions, but there the second-best loss is a median 0.0002: the top
  plays are tied, and either choice loses nothing a scorer would notice.
- **Cost.** A full rollout at `G = 10368` took about 34 CPU-minutes a
  decision (5.9 candidates, 64 threads of a Xeon 8488C), and gives losses to
  about 0.003. At `G = 1296` it is about 4 CPU-minutes, to about 0.008.

These are errors against the truth under π, the 0-ply net rolling out
(the player bias is not measured), for one weak dmp net. A stronger net
judges leaves better, so truncation may do better with it; the pilot is
cheap enough to repeat with each benchmark net.

## Build order

Each step is a branch of its own that passes `make test`:

1. **The format.** The `fernbm` reader and writer, with the header's keys,
   the cube field and the hashes; the reader's checks of invariant 6.
2. **The n-ply search** `En`, with cube actions at every node, tested
   against brute force on small positions. `E1` must equal the target
   `trainer_ply` computes.
3. **`sample`,** with the separate play filter and `<out>.games`. Tests:
   identical output at any thread count, and supersets when
   `sample.games`, `sample.candidates`, `sample.delta` or
   `sample.cube-delta` grow.
4. **`rollout`,** with stratification, common dice, variance reduction,
   truncation and resuming, and the tests of invariants 1 to 5.
5. **`merge`** and `tools/sky/rollout.yaml`.
6. **The pilot,** then the first large run.

`README.md`, the `HELP` text and `test/smoke.sh` change with each command,
as AGENTS.md requires.

## Appendix: what each depth evaluates

The counts are net evaluations, rounded, with 21 rolls and about 400
successors a position. Under dmp and cubeless nothing doubles: a play costs
1, 400 and 8,800 evaluations at 0, 1 and 2-ply, and there are no cube
decisions.

- `S(t)` is every successor of `t` over the 21 rolls, each distinct state
  once: about 400 in contact. The cube is as in `t`, seen from the other
  side.
- `S(t^)` is the same checkers with the cube turned, as `turned_states`
  builds them.
- `b` is a roll's best play from `t` by 0-ply, chosen from `S(t)`; `b'` is
  the same from `t^`, chosen from `S(t^)`. The two may differ.

Each table's rows give the cube's location as its label says.

**(a) Double or not,** by the player on roll at `s`, before rolling. The
rows give the cube from the mover's side. `s'` is `s` with the double
declined: the same checkers and cube with no double available.

| cube at `s`    | 0-ply                  | 1-ply                      | 2-ply |
| -------------- | ---------------------- | -------------------------- | ----- |
| centred        | ND = `E0(s')`, DT = `2 E0(s^)`; 2 | ND `S(s)`, DT `S(s^)`; 800 | ND: `S(s)`, then `S(b)` and `S(b^)` per roll. DT: `S(s^)`, then `S(b')` and `S(b'^)` per roll. 34,000 |
| the mover's    | as centred             | as centred; 800            | ND: `S(s)`, then `S(b)` per roll. DT: as centred. 26,000 |
| the opponent's | no decision            | no decision                | no decision |

- **Centred, 2-ply.** After ND the opponent is on roll at each `b` with the
  cube centred, so `E1(b)` decides their double and needs `S(b^)` too.
  After DT the opponent owns the cube at `b'` and may redouble, so `E1(b')`
  needs `S(b'^)`.
- **The mover's, 2-ply.** After ND the cube is still the mover's, so the
  opponent at `b` cannot double and `S(b)` is enough.

**(b) Checker play.** The value of a candidate `x` is `-En(x)`, the
opponent on roll in `x`. The rows give the cube when the roll is played,
after any cube action, from the mover's side. Choosing the candidates costs
one evaluation a legal play.

| cube when played | opponent at `x` | 0-ply   | 1-ply                | 2-ply |
| ---------------- | --------------- | ------- | -------------------- | ----- |
| centred          | may double      | `E0(x)` | `S(x)`, `S(x^)`; 800 | `S(x)`, `S(x^)`, then `S(b)`, `S(b^)`, `S(b')`, `S(b'^)` per roll; 34,000 |
| the mover's      | cannot double   | `E0(x)` | `S(x)`; 400          | `S(x)`, then `S(b)` and `S(b^)` per roll; 17,000 |
| the opponent's   | may redouble    | `E0(x)` | `S(x)`, `S(x^)`; 800 | `S(x)`, `S(x^)`, then `S(b)`, `S(b')` and `S(b'^)` per roll; 26,000 |

- **0-ply.** `E0(x)` already includes the opponent's option to double.
- **2-ply.** Centred: the mover is back on roll at each `b` with the cube
  centred, and at each `b'` owning it, so may double at both. The mover's:
  the mover may double at each `b`. The opponent's: if the opponent holds,
  the mover at `b` still cannot double; if they redouble, the mover owns the
  cube at `b'` and may double.

**(c) Take or drop.** The player on roll at `s` has doubled, and the
opponent decides; taking leads to `s^`. They take when `2 Hn(s^) < 1`. The
rows give the cube before the double, labelled from the doubler's side.

| cube at `s`    | 0-ply       | 1-ply        | 2-ply |
| -------------- | ----------- | ------------ | ----- |
| centred        | `E0(s^)`    | `S(s^)`; 400 | `S(s^)`, then `S(b')` and `S(b'^)` per roll; 17,000 |
| the doubler's  | as centred  | as centred   | as centred |
| the taker's    | no decision | no decision  | no decision |

- **2-ply.** The taker is on roll at each `b'`, owning the cube, so `E1(b')`
  decides their redouble and needs `S(b'^)`.
- **0-ply** is well defined for a take, unlike for a double, because it
  needs only DT. Nothing in this spec uses it: a take is always decided at
  the depth of the double it answers.
