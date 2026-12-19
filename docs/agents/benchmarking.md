# Benchmarking: how to measure and compare

How to make and report a measurement of speed or strength, and how to
place fern beside other engines. AGENTS.md ("Benchmarking") holds the
rules that define the measurements: the 0-ply loss as the key metric,
one 0-ply for every decision, a turn at one depth, equal training
hours. Read this before measuring, scoring a net or adding a benchmark.

## Measure, and say how

Every claim of speed or strength comes with its error, its conditions
and what makes it again (README "Measuring").

- **Speed:** `bench` at least three times on an idle machine, median
  and spread, before and after in one sitting.
- **Strength:** the paired score, at least two errors, over checkpoints
  and seeds, on every benchmark of the rules, PureTD's included once
  they exist. Score at `set score ply 0` (the default) and report that
  first; a 1-ply or 2-ply score may go beside it as another column.
- Compare runs at equal training hours (`timeline.tsv`), on a benchmark
  of their rules.

## Against other engines

To place a net against other engines, `match` it against `gnubg`
(0-ply first, as for fern), `puretd:<export>` and `pubeval`, at a few
thousand games or more: the standard error is in the log line. These
are sides in a game, not a substitute for the 0-ply benchmark loss.

**Every new benchmark gets gnubg and PureTD scored on it**, in the same
change that adds it to `docs/results.md`:

- gnubg at 0, 1 and 2-ply by `tools/gnubg/run.sh` (gnubg 1.08.003, the
  one standard version, which the agents' sandbox has) and `score.py`,
  its choices kept beside the benchmark as `gnubg-<ply>.txt`;
- every PureTD net of its rules by
  `score <bench> puretd:<export> <fern's best>`.

Their rows go in `docs/results.md`'s "Against gnubg and PureTD" tables,
with the paired difference from fern's best. A benchmark without them
is not done.
