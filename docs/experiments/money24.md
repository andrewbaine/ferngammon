# money24: fern's money best trained on for 24 hours

**Question and design — 2026-12-19.** Is fern's money gap to PureTD's
4-layer net the games fern has not trained? Trained on for 24 hours under
one schedule, about 110M more games by fern's recipe unchanged, does
fern's money best close it?

fern's money best, `deep4/jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net`
(512,512,256,256, about 141M games all told, nearly all sextet), is
-0.0099 +/- 0.0018 a game in play against PureTD's ~250M-episode money net
(6afda0f8) and -0.0205 +/- 0.0018 against its current one (3aad8855,
6afda0f8 trained on by 500M exact-Bellman episodes). On the benchmarks the
gap splits the same way, about half each. PureTD's own retraining curve
stood where fern stands at 110M to 130M episodes, so neither recipe is
much ahead for its games ([results](../results.md), "What PureTD's
4-layer lead is made of"). Two things say fern's curve is still rising:
deep4's 4-hour finishing legs were level with their parent on every
money benchmark but +0.0021 and +0.0023 +/- 0.0013 a game ahead of it in
play, and one 16-hour schedule beat deep256's 8 hours on every benchmark
of both rules it was tried on (`jobs/sky/long256.sh`), where an annealed
net continued for 8 more hours gained less (`jobs/sky/cont256.sh`).

**Recipe, [money24.sh](../../jobs/sky/money24.sh).** One arm, two seeds:

| arm | rules | parent | id | seeds |
|---|---|---|---|---|
| jac | jacoby | deep4 jac `s1`, 105340000 | `qenqkm` | 2201, 2202 |

deep4's recipe unchanged: 512,512,256,256, sextet, adam, alpha 5e-5, a new
cosine to 0.1 of alpha with fresh moments and no warmup (the
[restart decision](deep3-restart.md)), batch 1024, 4096 slots,
`set gpu learn`, train ply 0, on one spot g6.4xlarge (an L4) a run, for
24 hours. The schedule ends at 90% of the hours, 21.6 h, at 5.09M games
an hour, the mean of deep4's four jacoby 512,512,256,256 sextet runs from
their `timeline.tsv` (5.01M to 5.14M): 215,280,000 games, 109.94M past
the parent. At the slowest and fastest of those rates the schedule ends
between 21.4 and 21.9 hours, inside the 24. A checkpoint every 250,000
games, about 20 an hour, keeps each run near 1 GB.

The parent is the net listed as money's best rather than its 4-hour
sextet finish (`jac-gkebuk-wgntlxs1-c9988-x-s1/run/123840000.net`, +0.0021
+/- 0.0013 in play over it). Every gap figure above was measured from it,
so the gains are paired with what is known; and gkebuk's 18.5M games, at
1e-5 falling to 1e-6, are what a new schedule at 5e-5 undoes first, as
deep3 found such a restart costs 1-3 hours.

There is no control arm. The question is whether volume pays, not which
schedule pays best, and the comparisons that answer it are the run
against its parent and against PureTD's two nets. The checkpoints at 8 and
16 hours are mid-schedule, at about 73% and 24% of the peak rate, not
annealed nets, so they understate what a schedule of that length would
reach: they show the curve's shape, and the final is the verdict.

**Judging.** At score ply 0, paired with the parent, on `bench-mgadam`,
`bench-money`, `bench-mc0` and `puretd-jacoby`, at every 2 training hours
(`tools/sky/score-hours.sh -s 2 money24 <bench>` for the trajectory, and
`score <bench> <net> <parent>` for the pairs), with the
behind-with-2+-back class (the mover 11 or more pips behind with two or
more checkers back), as `../runs/deep4-stage2/score.py` splits it. The
first 1-3 hours are the restart's cost.

In play, luck-adjusted, 10,000 games each, 0-ply, seed 21, reference
PureTD's `cubeful-4l` (3aad8855), as `../runs/gap4l/go.sh` plays them: each
seed's checkpoint at 8 hours, at 16 hours and its final, against the
parent, against 6afda0f8 (`../runs/puretd/cubeful-4l-6afda0f8.bin`) and
against 3aad8855 (`../runs/puretd/cubeful-4l.bin`). A gain of 0.0001 a
decision, the benchmarks' resolution, is 2 to 2.5 mEq a game, so the
matches carry the verdict where the benchmarks cannot resolve it.

**Decision rule.** On the mean of the two seeds' finals:

- **Volume is the lever** if the final gains +0.008 a game or more against
  3aad8855 (about 6afda0f8's level), and 0.0002 to 0.0004 a decision on
  `puretd-jacoby`, `bench-mgadam` and `bench-mc0`. The next step is then how
  many more hours it takes to pass 3aad8855, which is a cost for the user:
  PureTD spent 500M exact episodes, about 300 L4 hours at fern's Bellman
  rate, on its last 10 mEq.
- **fern's recipe has stalled at 4L** if it gains less than +0.003. The next
  suspects are PureTD's Adam step per 256 positions (fern's is per 1024
  plies) and its rate floor (about 3e-7 at batch 256, fern's 5e-6 at 1024).
- Between the two, the curve over 8, 16 and 24 hours says whether more hours
  are worth buying.

**Budget.** Two runs of 24 hours on spot L4 at about $0.57 an hour, plus
startup: about $28 (about $64 on demand, which would need the user's
go-ahead). The spot quota is 8 at once and is shared, so the two may not
start together; spot recoveries resume from the last checkpoint and its
state, and only training hours count against the 24.

**Runs.**

| Arm | Run name | Managed job id | S3 prefix | Accelerator | Launched UTC | Est. cost | Ended UTC | Outcome | Games | Training h | Cost | 0-ply loss (benchmark, checkpoint) |
|---|---|---|---|---|---|---|---|---|---:|---:|---:|---:|
| jac-s1 | `jac-qenqkm-wgntlxs1-c9988-x-s1` | 2045 | `s3://fern-runs/money24/jac-qenqkm-wgntlxs1-c9988-x-s1/` | L4 (g6.4xlarge, spot) | 2026-12-19 00:23 | ~$14 | | | | | | |
| jac-s2 | `jac-qenqkm-wgntlxs1-c9988-x-s2` | 2046 | `s3://fern-runs/money24/jac-qenqkm-wgntlxs1-c9988-x-s2/` | L4 (g6.4xlarge, spot) | 2026-12-19 00:24 | ~$14 | | | | | | |
