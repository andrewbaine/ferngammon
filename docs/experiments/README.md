# Experiment records

Use one `<name>.md` per experiment. Date each section as its facts land.
A draft may link pending or in-progress beads. Replace those links with
outcomes or artifact paths as work closes. Before publishing the verdict,
remove any remaining bead references, even if follow-up work is open.

## Template

**Question and design.** What does the comparison test? Link the fleet
script and arm registry; name the parent, control, rules, seeds, budget
and benchmarks.

**Runs.** Launch adds one row per job. Collect fills the outcome, end time,
games, hours and cost; for a failure, note the cause if known. Measure adds
scores by benchmark and checkpoint. Leave
unknown cells empty; use `sky jobs queue` for live status.

| Arm | Run name | Managed job id | S3 prefix | Accelerator | Launched UTC | Est. cost | Ended UTC | Outcome | Games | Training h | Cost | 0-ply loss (benchmark, checkpoint) |
|---|---|---|---|---|---|---|---|---|---:|---:|---:|---:|

**Results.** One subsection per measurement: 0-ply loss first, paired
differences and errors, seeds, checkpoints, commands and artifact paths.

**Verdict.** Answer the question and link the [score catalogue](../results.md).

## Worked example: deep3 (abridged)

**Design — 2026-12-07.** Does a third layer beat more training at
512,512? From the same cubeful checkpoint, four [arms](../../jobs/runs.tsv)
added a 512-unit layer; the control kept two. Each had two seeds and eight
L4 hours per seed ([recipe](../../jobs/sky/deep3.sh)).

**Launch — 2026-12-07.** Jobs 1800–1809 launched around 17:40 UTC;
estimated fleet cost $105.

**Runs — 2026-12-08.** All ten finished: deep arms at 67.6M games
in 6.7–6.9 training hours, controls at 89.2M in 7.0–7.2 hours.

**Results and verdict — 2026-12-08.** On `bench-ref`, final
0-ply loss was 0.0064 for `dlo` and 0.0071 for the control on both seeds.
Depth helped despite fewer games: paired difference −0.0007 (95% interval
−0.0009 to −0.0005).
