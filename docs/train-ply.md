# Training at n-ply: a spec

Status: implemented (`src/lookahead.*`, `lockstep_set_ply`). Where the
code departs from the plan below, "As built" says how.

Self-play decides each turn at 0-ply. `set train ply 2` decides each turn
as `sample` does at `set sample ply 2`, the cube included. That play is
stronger, so the games stay closer to perfect play, at about a hundred
times the cost a ply. The search that decides a turn has already made a
full-width backup of every position the next turn can start from. Those
backups are the next turn's targets, so the extra depth improves the
targets as well as the games, and the targets cost nothing more.

## Terms

The terms are those of `docs/rollouts.md` and `src/search.h`. `E0` is
the net. `Hn(t)` is the mean over the 21 rolls of `-E(n-1)(b)`, where
`b` is that roll's best play by 0-ply. `En(t)` is `Hn(t)` with the cube
decided at `t` by `cube_action`, if a double is available there: with
`ND = Hn(t)` and `DT = 2 Hn(t^)`, where `t^` is `state_double(t)`.

## What a ply is

The question is whether a ply is a player's whole turn, cube and checkers,
or a single decision. The documentation answers it, and the answer
decides how deep each decision in a `train ply` turn is searched.

**A ply is one turn.** `docs/rollouts.md` ("Plies") defines it: "A ply is
one turn: the cube action, if there is one, then the roll and the play. A
ply ends when the turn passes or the game ends." A double and drop is a
ply; a roll with no legal play is a ply. Double, take, 8/5 6/5 is one ply,
not two or three.

**Depth counts rolls, not decisions.** "An n-ply search looks n plies
past the decision: 0-ply is the bare net, 1-ply averages one roll, 2-ply
two" (`docs/rollouts.md`, "Counting"). Its table "What n means" gives the
same n to every kind of decision, each averaging n rolls after it:

| decision      | the first of the n rolls is |
| ------------- | --------------------------- |
| checker play  | the opponent's              |
| double or not | the mover's                 |
| take or drop  | the doubler's               |

So a turn's cube decision and its checker play are both n-ply when the
turn is. Measured from before the roll, the checker play looks one roll
further, because its own roll is known; gnubg counts the same way.

**The code counts the same way.** `search.h` defines `En(t)` as the cube
decided at `t` with the same n as the roll that follows: the cube
decision uses no depth of its own. Every interior node of the tree decides
its own cube with the depth it has left. The trainer and the lockstep
count a cube decision and the play after it as one ply, and a drop as one
ply. `sample` at `sample ply n` decides both the cube and the move of each
turn at n-ply.

**What follows for training.** A turn at `train ply n` is decided at
n-ply as a whole:

- **The cube is decided at n-ply.** Splitting the turn, with its cube at
  0-ply and its move at n-ply, would make it neither, and it is what the
  retired 1-ply cube did in reverse. The earlier draft of this spec did
  exactly that, and claimed it played the sampler's games, which was
  false: the sampler decides the cube at n-ply.
- **Interior nodes decide their cubes at the depth they have left**,
  as `search.h` defines and `sample` and `score` use. No new definition
  of the search.
- **0-ply is untouched.** `train ply 0` is today's training: every
  decision at 0-ply by `net_cube_0ply` and the net's values, as AGENTS.md
  requires. The n-ply cube exists only where the whole turn is n-ply, as
  in `sample` and `score`. This is not a second way of deciding the cube
  at 0-ply. It is the n-ply decision those two already make. AGENTS.md,
  the README and `docs/rollouts.md` now state the rule this way: a turn
  is decided at one depth, and training at n-ply decides the cube at
  n-ply.

## The proposal

`set train ply <n>`, with n from 0 to 2 and 0 the default. At 0, nothing
changes. For n >= 1, a turn at `s`, after its game's opening, does this:

1. **The cube.** If a double is available at `s`, decide it by
   `cube_action(ND, DT)` with `ND = Hn(s)` and `DT = 2 Hn(s^)`. Train
   `V(s)` toward the value of the action, `En(s)` (at n = 2, its mean
   with `E1(s)`: "Which backup", below). A drop ends the game.
   Otherwise the turn goes on from `s'`, which is `s` held (no double
   available) or `s^`.
2. **The target.** Train `V(s')` toward `Hn(s')`: `Hn(s)` if held, since
   holding does not change the successors, or `Hn(s^)` if taken; at
   n = 2, the mean of that and the same at 1-ply.
3. **The move.** Rank the thrown roll's plays by 0-ply, using fresh
   values. Keep the best, plus up to N - 1 more within delta of it
   (`search_filter`). Play the candidate with the highest `-En(x)`, the
   first of any that tie (`search_best`). At equal weights, this is
   exactly the sampler's game.
4. **The free backups.** Searching a candidate `x` for `En(x)` computes
   `Hn(x)`, and if the opponent may double at `x`, `Hn(x^)` as well. Both
   are full-width over the opponent's 21 rolls. They are everything the
   next turn needs: its cube decision (1) and both of its targets (1 and
   2). So the next turn evaluates nothing before its own search. The
   chosen play is searched even when the filter keeps only it or the move
   is forced, so that its backups exist. That costs one candidate, which
   the sampler skips.

**The opening** is neither evaluated nor trained, as at ply 0 (already on
main): it has no cube, no update and no `Hn`. Its turn only searches its
candidates and plays. Every later turn was reached by a searched move, so
every update at n >= 1 uses backups that are already computed.

### Which backup: one that damps a common error

Each update trains toward a backup the search has already made:

- At n = 1, `V(s')` is trained toward `H1(s')`.
- At n = 2, `V(s')` is trained toward `(H1(s') + H2(s')) / 2`. The search
  computes `H1(s')` on the way to `H2(s')`, so both are free, and both
  are exact expectations over every roll, with no dice noise.
- `V(s)`'s cube update is trained toward `En(s)` at n = 1 and
  `(E1(s) + E2(s)) / 2` at n = 2, from the same backups.
- The decisions, cube and play, are made at n-ply either way.
- Where a bearoff database covers a position, under `bearoff training
  backup` or `stop`, its exact values take the place of the search's, as
  they do in `search.c`. That is the lowest variance of all.
- At n >= 1, `set backup` must be `bellman`. Sextet and sampled trade
  variance for cost, and here the full backup costs nothing, so `train`
  refuses the combination: `train ply 2 needs backup bellman`.

`H2` alone, which this spec first chose as resting on the net one ply
further off, does not work. Say every value the net gives is off by the
same `c`. `H1` is the opponent's values one ply on, negated, so it is
off by `-c`; `H2` is two negations on, off by `+c`. Training toward `H1`
pulls `c` back by about `2 alpha c` an update; training toward `H2`
leaves it where it is, so only the game's ends, which are exact, hold
it. The mean is off by 0, so training toward it pulls `c` back as plain
regression does.

Nothing holding `c` would only let it wander, but the play pushes it
down. The move is chosen by `-En` of each candidate, and the next turn
trains the opponent's value of the one chosen toward that same `Hn`.
Wherever the backup errs by what the net cannot fit, the candidate
chosen is likeliest to be one whose backup erred low for the opponent,
who is the one trained there, so on the positions training visits the
target sits below `V`: a push down on every update, whoever is on turn,
which is the same for every value and so moves `c`. 0-ply training's
choice does the reverse: it keeps the play of lowest `V` for the
opponent, so there `V` is what erred low, and the target sits above it.
At fixed weights, on a 64,32 DMP net with almost no offset, `H2 - V` on
2-ply self-play's trained positions is -0.014 a position: -0.011 from
the choice and -0.003 from `H2` on the filter's candidates on average.
On 0-ply's choice of the same turns it is +0.004. At 512,512,256 it is
-0.0013, three quarters of it the choice's. In ply256 every 2-ply run
drifted down (`docs/experiments/ply256.md`, "Why 2-ply training
diverges" and "What pushes the offset down"). At `c < 0` the mover's
value of a play that does not end the game, `-V`, is too high by `|c|`,
while one that ends it is exact, so the net put off ending its games.
Fewer games ended, the anchor weakened, and four of eight runs ran away
within four hours. The damped targets turn the push into a small fixed
offset: training toward the mean pulls `c` back by about `alpha c` an
update and toward `H1` by `2 alpha c`, so `c` settles where that pull
equals the push, at about -0.001 under the mean at 512,512,256.

`set train target mean|h1|h2` chooses among them at n = 2, for both
updates; the decisions stay at 2-ply whichever it is. `mean`, the
default, is the above. `h1` trains toward `H1(s')` alone, and the cube
toward `E1(s)`: `H1` is exactly the backup 0-ply training's `bellman`
makes, each of the 21 rolls' best reply by 0-ply, so this is 0-ply's
target with 2-ply's play, and it pulls `c` back as 0-ply training does,
by about `2 alpha c`. Beside 0-ply training it measures what 2-ply play
alone is worth; beside `mean`, what the deeper target adds. `h2` is the
target that drifted, kept to study why.

### Off-trajectory positions

They are not trained. The tree also holds a full 1-ply backup `H1(b)`
for every opponent reply `b`. Only the positions the game passes through
are trained: `s` (its cube) and `s'`.

### When the targets were computed

Targets come from the search of the turn before, on the weights as they
were then: a step behind, in the lockstep (below). With S slots, the
updates of the S - 1 other slots come in between. The lockstep's targets
are already made before the updates that come ahead of them in a step,
and with the GPU learning, up to S / B - 1 steps behind, so this is the
same kind of staleness, a step longer. One trained turn at `s` updates `V(s)` and then `V(s')`, both
toward targets made before either update. Everything is deterministic,
and nothing depends on the thread count.

### Depths

- **n = 1** decides each turn at 1-ply and trains `V(s')` toward
  `H1(s')`: today's target, made from the search rather than an
  expansion of `s'`. It costs about N times today's ply. It is a cheap
  control for n = 2, and may show gnubg's odd-ply effect.
- **n = 2** is the goal: targets one ply deeper than today's.
- **n >= 3** is refused. Each extra ply costs about 21 x 350 times more.

## Settings and runs

- `set train ply <n>` (0..2), `set train play-candidates <N>` (at least
  1, default 8) and `set train play-delta <d>` (at least 0, default
  0.16), the sampler's defaults, separate from the sampler's settings;
  and `set train target mean|h1|h2` (default `mean`), which only n = 2
  uses. Each has a `line N: ...` error for bad input.
- `config.json` gains `"train ply"`, `"train play-candidates"` and
  `"train play-delta"`, written only when the ply is not 0, so old runs
  resume unchanged, and `"train target"`, written only at 2; a run at 2
  without it trains toward the mean. A run changes its ply by editing `config.json` and
  resuming, as with backup. `train`'s start-up line names the ply.
- `README.md` (Training), `HELP` and `config.json` are kept consistent.

## Implementation

`train` runs through the lockstep (`src/lockstep.*`), S slots of games a
ply at a time, on the CPU pool or the GPU. `trainer_ply` is no longer
what `train` calls. So `train ply` belongs in the lockstep. Its batches
fit the search well: every slot's candidates in one batch per tree level.

A new module, `src/lookahead.{c,h}`, computes `search.c`'s values for
many roots at once, a tree level at a time, with evaluation through a
callback (the pool or the GPU):

1. **Level 0.** Expand every candidate of every slot. Where a candidate
   may double, add its successors with the cube turned (`turn_cube`).
   Evaluate everything in one batch, then apply `bearoff_values` on one
   thread. Terminal and covered candidates take their exact values, as in
   `value_at`.
2. **Level 1** (n = 2). For each candidate, each roll and each half (held
   or turned), take the 0-ply best play `b`. Expand each distinct `b`
   once, with its turned successors if `b` may double. Evaluate them all
   in one batch: about 7,000 to 15,000 states a candidate. Their states
   and roll ranges go into growing arrays, as the lockstep's slots do
   now. No worst-case `Expansion` is kept per `b`.
3. **Reduce** in `search.c`'s exact order: `mean_of_rolls`, then
   `cube_action`. The results equal `search_value` and `search_hold` to
   the bit.

The lockstep's step at n >= 1: (1) each slot's cube and its update, from
its carried backups; (2) each slot's `V(s')` update; (3) rank and filter
each slot's thrown roll, from one batch; (4) the lookahead of every
slot's candidates; (5) each slot's play, keeping the chosen candidate's
`Hn(x)` and `Hn(x^)` for its next turn, and `H1(x)` and `H1(x^)`. The
slot state, saved by `lockstep_save`, gains those values. Expansion is shared among the
threads by slot, as now. `net_values` gives every position the same bits
in any batch, so the results do not depend on the thread count. The step
at ply 0 is not touched. `trainer_ply` stays at ply 0, and the
lockstep's check that one slot trains as `trainer_ply` does applies
there.

### Cost

Each candidate costs about `350 + 21 x 350 ~ 7,700` evaluations, up to
twice that where doubles are available. A turn has 1 to 8 candidates.

Measured by `bench` on this laptop (Intel i9-9880H, 8 threads), 128,64:

| rules    | train ply | plies/s | positions a ply |
| -------- | --------- | ------- | --------------- |
| cubeless | 0         | 12,800  | 390             |
| cubeless | 1         | 1,200   | 6,100           |
| cubeless | 2         | 97      | 89,000          |
| cubeful  | 2         | 31      | 330,000         |

At 2-ply that is 130 times slower than 0-ply without the cube and about
400 times slower with it. Under the cube, every candidate and every best
reply where a double is available searches its turned half too. Slots
change little on a CPU: a step's batches are already large.

A smoke run at 2-ply (`../runs/ply2-smoke/`) trained a fresh 128,64
cubeful net for 30 games at about 90 plies/s, which then beat the random
mover 76% of the time. It also trained `bench-ref/ref.net` (cubeful,
256,256) for 20 games at about 30 plies/s with 16 slots, td about 0.1,
and resumed it from its state. Doubles were turned and dropped, and the
net still won every probe game against random.

Possible later work, not in this pass: dedupe the `b` positions across
candidates and slots, which gives the same values with fewer
evaluations.

### As built

- **Where the backups live.** Each slot carries `Hn` and `Hn(^)` of its
  position, `H1` and `H1(^)` beside them, and the depth they were made
  at. The training state saves
  them, so a resumed run goes on to the bit. If they are not carried, as
  after a resume at another ply or a game set up by hand
  (`lockstep_set_game`), the step searches them first. That costs one
  root per slot.
- **Expansion.** At n >= 1 the lockstep expands only the thrown roll; the
  candidates' successors are expanded inside the lookahead, shared by
  node among the pool's threads, and gathered in node order.
- **Batching.** Each level is evaluated in chunks of up to 512 nodes, so
  that a batch stays near a million positions however many slots there
  are.
- **Not done:** removing duplicate `b` positions across candidates and
  slots.

## Tests

- `build/test`: at random positions under all four rules, with and
  without a bearoff database, lookahead's `En(x)`, `Hn(x)` and `Hn(x^)`
  equal `search_value`, `search_hold` and `search_cube` to the bit, for
  n = 1 and 2, and its `H1(x)` and `H1(x^)` theirs at 1.
- `build/test`: from fixed weights with the rates at 0, a lockstep slot
  at `train ply 2` plays the sampler's game move for move and cube for
  cube, and each update's target equals the mean of `search_hold` or
  `search_value` of its position at 2 and 1.
- `build/test`: at `train ply 2`, the same weights at 1, 2 and 5 threads
  and any slot count's games game by game; a saved and loaded lockstep
  goes on to the bit.
- `build/test`: the opening makes no update at `train ply 2`.
- `test/smoke.sh`: a tiny `train` at `set train ply 2`, checking the
  `config.json` keys and a resume, plus the error lines for a bad ply,
  candidate count or delta, and for a backup other than bellman.
- `make tsan` and `make asan`, since the pool gets new batch shapes and
  the lockstep new state.

## Decided

1. Train toward a free backup that damps an error common to every value:
   `H1` at n = 1, the mean of `H1` and `H2` at n = 2, or the database's
   exact value. `H2` alone was tried and drifts.
2. A ply is one turn. At n >= 1 the whole turn, cube included, is
   decided at n-ply. Interior nodes decide their cubes at the depth they
   have left. Approved; AGENTS.md and the README state the rule.
3. No training off the trajectory.
4. The filter is configurable, with defaults of 8 and 0.16.
