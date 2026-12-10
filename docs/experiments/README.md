# Experiment records

Keep one `<name>.md` here per experiment. The epic links to it. Each step
lands its facts on its own bead branch; don't copy the whole outline into
an empty file. Add a heading only when there is something to record.

## Template

Head each section `## <section> — <bead id>, <YYYY-MM-DD>`.

- **Question.** Name the epic, the question and the comparison that tests it.
- **Design.** Link the fleet script and `jobs/runs.tsv`. Give arm ids,
  parent checkpoint, control, recipe, seeds, rules and budget. Say which
  benchmarks and training hours make the comparison fair.
- **Launched / Runs.** Start the table below at launch, one row per job.
  Each subsequent bead dates and signs its additions in a line beside the
  table. Collect fills the end time, games, training hours and actual cost
  if known, or records a failed outcome and its bead. Measure fills the
  score columns, naming the benchmark and checkpoint. Keep unknown cells
  empty; don't put a live status in the table (`sky jobs queue` has it).
- **Results.** Give each measurement its own dated subsection: 0-ply loss
  first, paired differences and errors, seeds and checkpoints, commands
  and artifact locations. Link the catalogue in [results.md](../results.md).
- **Verdict.** Answer the question within the limits of the measurements.
  Cite follow-up bead ids if useful; the beads, not this file, describe
  outstanding work.

| Arm | Run name | Managed job id | S3 prefix | Accelerator | Launched UTC | Est. cost | Ended UTC | Outcome | Games | Training h | Cost | 0-ply loss (benchmark, checkpoint) |
|---|---|---|---|---|---|---|---|---|---:|---:|---:|---:|

## Worked example: deep3 (fg-t36)

This abridged example uses the original beads, which predate the template.

**Question and design — fg-t36, 2026-12-07.** Does adding a third layer
beat spending the same hours on the existing cubeful net? From `gadam-s1`
at 35,879,906 games, `ctl` continued at 512,512; four arms added a third
512-unit layer. Each had two seeds and an eight-hour L4 budget. The
[fleet script](../../jobs/sky/deep3.sh) gives the recipe and the
[arm registry](../../jobs/runs.tsv) identifies the arms.

**Launched — fg-t36, 2026-12-07.** Managed jobs 1800–1809 launched around
17:40 UTC; the estimate for all ten jobs together was $105.

**Runs — fg-t36.1, 2026-12-08.** All ten reached their game limits: the
deep arms reached 67,559,906 games in 6.7–6.9 training hours and the
controls 89,159,906 in 7.0–7.2 hours.

**Results and verdict — fg-t36.2, 2026-12-08.** On `bench-ref`, final
0-ply loss for `dlo` (`gcfzth`, peak rate 5e-5) was 0.0064 on each seed,
against 0.0071 on each control. The paired two-seed contrast was −0.0007
(95% interval −0.0009 to −0.0005). Depth helped despite fewer games.
The fleet script preserves the equal-hour comparison commands and all arm
contrasts; [results.md](../results.md) identifies the selected checkpoint.
