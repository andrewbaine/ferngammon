# Runs, S3, SkyPilot and experiments

How training runs are kept, who can read S3 and launch cloud jobs, and
the life of an experiment. AGENTS.md ("Runs and the cloud") holds the
rules; read this before claiming a bead that reads S3, before any cloud
launch, and before working on an experiment's bead.

## Runs

- Training runs go in the shared `ferngammon/runs/`, which is `../runs`
  from a worktree, so a run outlives the worktree that started it.
  `set checkpoints ../runs/<name>`. Never put runs inside a worktree.
- Cloud runs are launched by `tools/sky/launch.sh` and named as README.md
  says ("Run names"). Give every new id a row in `jobs/runs.tsv`, saying
  what the arm is and what tells it from its siblings: launch.sh refuses
  an arm whose row is missing or disagrees.
- Run paths under `../runs` that carry a bead id are cited as they are;
  never rename a run.

## S3

Before claiming a bead whose work reads S3 from your own session, such
as collecting a cloud run, check that your session can:
`aws s3 ls s3://fern-runs/` must list the bucket. Sandboxes of the aoe
profile `ferngammon-s3` have read access, for twelve hours from their
start; those of `ferngammon` have none (`$AOE_PROFILE` says which is
yours). If the check fails, do not claim the bead: take another if you
are free to choose, or else tell the user that it needs a new
`ferngammon-s3` session. That access is read-only: it does not let your
session upload to S3. None of this limits launching cloud jobs (next).
See `tools/aoe/s3-read/README.md`.

## Launching on SkyPilot

Every session may launch SkyPilot jobs, whatever its profile. Never
decline a launch because your session cannot read or write S3: a job
does both with its cluster's own AWS role, not your credentials. The
check for launching is `sky api info`, which must show the server
healthy, not `aws s3 ls`. See `tools/sky/server.md`.

You are free to spend about $30 per agent session, all its jobs
together, without asking. Estimate the cost before launching and put it
in the bead's notes; ask the user first if it would take the session's
total above that.

One launch script needs read access to S3 in your session:
`stages-launch.sh`, if its experiment sets `FROM`. The others need
none. `rollout-launch.sh` and `sample-launch.sh` send their inputs,
local files, through SkyPilot, and a sample already in the bucket is
fetched by the rollout's jobs; without read access they cannot see a
clash with an existing run, and its jobs fail instead, so check `sky
jobs logs` once they start.

Spot capacity comes and goes. A managed job that cannot find a VM stays
`PENDING` and its controller retries every few minutes (`sky jobs logs
--controller <id>` says why); it is not a failure, and launching it
again would train the same run twice.

## Experiments

Beads hold the work; `docs/experiments/<name>.md` holds the facts (see
[template and example](../experiments/README.md)). Give each experiment
an epic labelled `experiment`, with metadata `exp=<name>` and
`doc=<path>`. Record its question, arm ids and budget. Close it when
the verdict is written and acted on.

Chain child beads with `bd dep add <step> <prerequisite>`. Each step
lands its findings before closing. The working document may link open
beads; remove the links as work finishes. A finished report contains no
bead ids.

- **Design:** land `jobs/sky/<name>.sh`, its `jobs/runs.tsv` rows and
  the experiment design.
- **Launch:** one bead per `tools/sky/launch.sh` invocation. Any session
  can launch, without S3 access and within its budget. Record the cost
  estimate before launching, then the launch details (including
  cluster) in its notes and metadata. Close when all jobs are running
  and their rows have landed.
- **Collect:** at launch, create a collect bead blocked by launch and
  defer it to the expected end. Never hold a claim to wait. Give the end
  in hours from now, as `bd defer <collect> --until=+3h`: bd reads
  `+150m` as 150 months, and a clock time such as `"2026-12-19 01:00"`
  as some other hour, with no more than a warning. Then check the date
  it took, in `bd show <collect> --json | grep defer_until`. Collecting
  reads S3: label the collect bead `s3` and `effort:low`, and check your
  access before claiming (above). Put interim checks on the epic or
  collect bead. For each job, confirm `SUCCEEDED` and a `done` marker,
  or link its failure bead. Relaunches need new launch beads; tooling
  bugs need linked bug beads.
- **Measure:** after collection, benchmark and match beads can run in
  parallel. Follow [benchmarking.md](benchmarking.md); catalogue scores
  and new best nets in `docs/results.md`.
- **Verdict:** wait for all measurements, answer the question with
  paired contrasts at equal training hours, and file follow-ups as
  beads. Leave only the evidence and conclusions in the finished report.
