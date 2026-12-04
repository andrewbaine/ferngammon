# Training at 2-ply: a spec

Status: proposal, for review before any code.

Self-play chooses its moves at 0-ply. `set train ply 2` chooses them as
the sampler does at `set sample ply 2`. That play is stronger, so the
games stay closer to perfect play. It costs about a hundred times as much
a ply. The search for the chosen move has already done a full-width
backup of the position it leads to. That backup becomes the target for
the next ply, so the extra depth improves the targets as well as the
games, and the target costs nothing extra.

## Terms

The terms are those of `docs/rollouts.md` and `src/search.h`. `E0` is
the net. `Hn(t)` is the mean over the 21 rolls of `-E(n-1)(b)`, where
`b` is that roll's best play by 0-ply. `En(t)` is `Hn(t)` with the cube
decided at `t`, if a double is available there.

Today a ply at `s` does this:

1. If a double is available, decide the cube at 0-ply (`net_cube_0ply`)
   and train `V(s)` toward the value of the action taken. Call the
   position this leaves `s'`: `s` with no double available, or `s^`.
2. Expand all 21 rolls of `s'`, evaluate them, and train `V(s')` toward
   `H1(s')`, or toward a sextet or sampled estimate of it.
3. Play the thrown roll's best play by 0-ply, using the values from 2.

## The proposal

**At every ply, 0 included, the opening position is neither trained nor
evaluated.** It is only ever met with its roll already thrown, and that
roll is never a double, so `V(start)`, an expectation before the roll
over all 21 rolls, is a value the game never uses. Today's ply 0 trains
it toward `H1(start)`, which counts the six doubles the opening cannot
roll: a wrong target, at the cost of a full expansion. From now on the
opening ply makes no update. It is recognised as the ply whose state is
`state_start(turn)` to the byte, which only `game_new` makes: with the
cube centred, every later position has a double available, and tests
that start `trainer_ply` from a hand-built position still train it. At ply 0 it expands only
the thrown roll (`expand_roll`) and plays its best play by 0-ply. It
draws no sextet faces. This changes ply 0 from today: a run is no longer
the same to the bit as one from before, though it stays deterministic
at any thread count. It is its own change, landed first, before `train
ply` exists.

`set train ply <n>`, with n from 0 to 2 and 0 the default. Apart from
the opening, ply 0 is today's training, unchanged. For n >= 1:

1. **The cube is unchanged.** It is decided at 0-ply and trained toward
   the value of the action, as AGENTS.md requires. No second path for
   the cube.
2. **The target is `Hn(s')`**, taken from the search that chose the move
   into `s'` (below). Nothing is expanded at `s'` for the target.
3. **The move** is chosen as the sampler chooses it. Rank the thrown
   roll's plays by 0-ply, with fresh values (one `expand_roll`, which is
   cheap). Keep the best, plus up to N - 1 more within delta of it
   (`search_filter`). Play the candidate with the highest `-En(x)`, the
   first one if several tie (`search_best`). N and delta are
   `set train play-candidates` (default 8) and `set train play-delta`
   (default 0.16), the sampler's defaults. So at equal weights, training
   at ply 2 plays exactly the sampler's games.
4. **The free backup.** Working out `En(x)` for a candidate computes
   `Hn(x)`, and if the opponent can double at `x`, `Hn(x^)` as well.
   Both are full-width over the opponent's 21 rolls. The next ply starts
   at the chosen `x`, decides its cube at 0-ply, and lands on `x'`,
   which is `x` held or `x^`. Its target is `Hn(x')`, which the search
   has already computed: the free Bellman backup. This holds even when
   the filter keeps one candidate or the move is forced: the chosen
   play is always searched, so the target exists.
5. **The opening**, as at ply 0, has no cube decision, no update and
   no `Hn` of the start position. The opening ply only searches its
   candidates and plays. Every later ply was reached by a searched move, so every
   update at n >= 1 uses a carried target, and none is ever computed
   just for itself. The first update of a game is at the second ply.

### When the target was computed

A ply at n >= 1 after the opening runs in this order: decide and train
the cube, train
`V(s')` toward the carried target, then search the candidates on the
weights as they now are and play. The carried target was computed with
the weights of the search that chose the move into `s'`. Between that
search and its use, the weights move only if the cube decision at `s`
makes a step (always at batch 1 under the cube; at batch > 1, only when
it completes a batch), or a checkpoint flushes a partial batch. Then the
target is one step stale. That is part of the definition, not a cache
that could change results: it is deterministic and does not depend on
the thread count. Without the cube it is never stale.

### Depths

- **n = 1**: moves by `-E1(x)`, and the target is `H1(s')`, the same
  quantity as today's Bellman target. Only the policy changes, and it
  costs about N times today. This is cheap to have and is a useful
  control for n = 2. It may show gnubg's odd-ply effect.
- **n = 2**: the goal. The target is `H2(s')`, one ply deeper than
  today's.
- **n >= 3** is refused, because each extra ply costs about 21 x 350
  times more.

### The cube inside the tree

The search decides the cube at each interior node with the depth it has
left. For example, `H2(s')` contains the opponent's cube decisions at
1-ply. This is the search exactly as `sample` and `score` define it,
and the target is what that search returns. Every decision the game
actually makes is still made at 0-ply, so the inputs of the declined
double still get trained on every turn that reaches them. (See open
question 2.)

## Settings and runs

- `set train ply <n>` (0..2), `set train play-candidates <N>` (at least
  1), `set train play-delta <d>` (at least 0). Each gets a `line N: ...`
  error for bad input. `train ply ... needs backup bellman` is reported
  if `n >= 1` and `set backup` is sextet or sampled: the search's
  backups are full-width, so the other two have no meaning here.
- `config.json` gets `"train ply"`, `"train play-candidates"` and
  `"train play-delta"`, written only when the ply is not 0. Old runs
  then resume unchanged, and the config version stays 3. A run changes
  ply by editing `config.json` and resuming, as it changes backup.
  `resume` reads them back, and `train`'s start-up line names the ply.
- `README.md` (Training), `HELP` and `config.json` are kept consistent.

## Implementation

`Search` runs one position at a time, one thread, and one small batch
per node. Training has a `NetPool` and needs big batches, so a new
module `src/lookahead.{c,h}` computes the same values in batches, one
tree level at a time:

1. **Level 0.** Expand every candidate `x` (one `Expansion` each, reused
   between plies). Under cube rules, where `x` can double, add the
   successors with the cube turned (search.c's `turn_cube`). Evaluate
   them all in one `net_pool_eval`, then apply `bearoff_values` on one
   thread, as `trainer_ply` does. Terminal and covered candidates take
   their exact values, as in `value_at`.
2. **Level 1** (n = 2), one batch per candidate: for each roll and each
   half (held or turned), find the 0-ply best play `b`. Each distinct
   `b` is expanded once, along with its turned successors if `b` can
   double. All of these are evaluated in one pool batch of about
   7,000 to 15,000 states. Successor states and the ranges of their
   rolls are copied into arrays that grow as needed, so a worst-case
   `Expansion` is never kept for every `b`.
3. **Reduce** in search.c's exact order: `mean_of_rolls`, then
   `cube_action`. The results match `search_value` and `search_hold` to
   the bit.

Expansion stays on the caller's thread, since it is fast next to the
net. `net_values` gives every position the same bits in any batch, so
the result does not depend on how the work is split across threads.
`trainer_ply` gets a branch for n >= 1. Apart from the opening, the
ply-0 path is not touched.
The `Trainer` keeps the carried-over target: the state it is for, `Hn`
and `Hn(x^)`. The target is used only if the next ply's `s'` matches
by `memcmp`, and it is dropped when a game starts.

### Cost

Per candidate, about `350 + 21 x 350 ~ 7,700` evaluations, and up to
twice that where doubles are available. With 3 to 8 candidates, that is
roughly 100 to 200 times the evaluations of today's ply. The batches
are far bigger, though, which suits both the pool and `net_values`'
blocking, so the slowdown in wall time should be smaller. `bench` (the
training-speed command) will report plies/s for `train ply`, and the
README will give measured numbers.

Possible later work, not in this pass: dedupe the `b` positions across
candidates, which gives the same values with fewer evaluations.

## Tests

- `build/test`: at random positions under all four rules, with and
  without a bearoff database, lookahead's `En(x)`, `Hn` and `Hn(x^)`
  equal `search_value`, `search_hold` and `search_cube` to the bit, for
  n = 1 and 2.
- `build/test`: training at ply 2 gives identical weights at 1 and 4
  threads (like `test_net_threads`).
- `build/test`: with play-candidates 1, the move played is the 0-ply
  best, and the target is still `H2(s')` (checked against
  `search_hold`).
- `build/test`: at ply 0 and ply 2, under every backup, the opening
  ply makes no update, and the net evaluates no state equal to the
  start position.
- `build/test`: apart from the opening, ply 0 is unchanged. The existing determinism and golden
  checks cover this.
- `test/smoke.sh`: a tiny `train` at `set train ply 2`, which checks the
  `config.json` keys and a resume, plus the error lines for a bad ply, a
  bad candidate count or delta, and a non-bellman backup.
- `make tsan`, since the pool gets new batch shapes.

## Open questions

1. **Which free backup?** This spec trains `V(s')` toward `H2(s')`. The
   search also computes `H1(s')` at level 0, today's target, for free.
   Should n = 2 train toward `H2` (deeper, as proposed) or `H1` (today's
   target, so that only the policy changes)? A setting could offer
   both.
2. **The cube in the tree.** The proposal uses the search as defined,
   with each interior node deciding its cube at the depth it has left.
   The alternative is to decide interior cubes at 0-ply as well, but
   that would mean a new definition that `sample` and `score` do not
   share.
3. **The interior nodes.** The tree also contains full 1-ply backups
   `H1(b)` for every opponent reply `b`. They could be extra training
   pairs, about 21 per candidate, all for free. They are left out: they
   are off the trajectory, they would change the state distribution, and
   they would multiply the updates per ply. Do you want them?
4. **Filter defaults.** Should the defaults be the sampler's 8 and 0.16
   (proposed, so training at ply 2 plays the sampler's games), or
   something tighter for speed?
