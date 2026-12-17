#!/bin/sh
# Launches a sample of hard decisions (docs/rollouts.md) as a SkyPilot
# managed job, with its inputs, which the job puts in the bucket:
#
#   tools/sky/sample-launch.sh <run> <net> <settings>
#
# run names s3://fern-runs/samples/<run>. net is the checkpoint to sample,
# and settings a fern script of set lines: set seed and set sample, as
# set sample ply and set sample decisions. SkyPilot sends them to the VM,
# and tools/sky/inputs.sh copies them up there only if the run has none
# yet, and stops the job if it has others, so launching again is safe, and
# needs no AWS credentials. With some that read the bucket, others are
# refused here already. A sample already done is skipped by sample.sh
# itself.
#
# When it is done, copy it down and roll it out:
#
#   aws s3 sync s3://fern-runs/samples/<run>/ <dir>/
#   tools/sky/rollout-launch.sh <run> <net> <dir>/sample.bm <settings> <k>
#
# INSTANCE names another instance type than sample.yaml's c7i.16xlarge,
# and GAMES the most games it plays (sample.sh's default 100000).
#
# Runs from the worktree's top level, with the worktree clean: SkyPilot
# uploads it, and the run records the commit it ran.
set -eu
[ $# -eq 3 ] || {
    echo "usage: tools/sky/sample-launch.sh <run> <net> <settings>" >&2
    exit 2
}
run=$1 net=$2 settings=$3
for f in "$net" "$settings"; do
    [ -f "$f" ] || { echo "$f: no such file" >&2; exit 1; }
done
grep -v '^ *\(#\|$\)' "$settings" | grep -qv '^set \(seed\|sample\|jacoby\|cube use\|gammons\) ' &&
    { echo "$settings: only set seed, sample, and the rules (jacoby, cube use, gammons) for a PureTD net" >&2; exit 1; }

command -v sky > /dev/null || { echo "sky is not on PATH" >&2; exit 1; }
[ -z "$(git status --porcelain)" ] ||
    { echo "commit first: the run records the commit it ran" >&2; exit 1; }
COMMIT=$(git rev-parse --short HEAD)
. tools/sky/api.sh
sky_api_home

remote=s3://fern-runs/samples/$run
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cp "$net" "$tmp/net.net"
cp "$settings" "$tmp/settings"
echo "$COMMIT" > "$tmp/commit"
if aws s3 ls s3://fern-runs/ > /dev/null 2>&1; then
    CHECK=1 sh tools/sky/inputs.sh "$tmp" "$remote"
else
    echo "the bucket cannot be read from here: the job checks the inputs"
fi

echo "launching sample $run"
sky jobs launch -y -d -n "fern-sample-$run" tools/sky/sample.yaml \
    ${INSTANCE:+--instance-type "$INSTANCE"} \
    --config jobs.bucket=s3://fern-runs/sky-tmp \
    --env INPUTS="$tmp" --env RUN="$run" --env GAMES="${GAMES:-}" < /dev/null
