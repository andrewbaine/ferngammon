#!/bin/sh
# Launches a sample of hard decisions (docs/rollouts.md) as a SkyPilot
# managed job, after putting its inputs in the bucket:
#
#   tools/sky/sample-launch.sh <run> <net> <settings>
#
# run names s3://fern-runs/samples/<run>. net is the checkpoint to sample,
# and settings a fern script of set lines: set seed and set sample, as
# set sample ply and set sample decisions. The inputs are copied up only
# if the run has none yet, and refused if it has others, so launching
# again is safe. A sample already done is skipped by sample.sh itself.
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

PATH=$HOME/.skypilot_env/bin:$PATH
command -v sky > /dev/null || { echo "sky is not installed" >&2; exit 1; }
[ -z "$(git status --porcelain)" ] ||
    { echo "commit first: the run records the commit it ran" >&2; exit 1; }
COMMIT=$(git rev-parse --short HEAD)

remote=s3://fern-runs/samples/$run
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
if aws s3 cp "$remote/net.net" "$tmp/net.net" --only-show-errors 2> /dev/null; then
    aws s3 cp "$remote/settings" "$tmp/settings" --only-show-errors
    cmp -s "$net" "$tmp/net.net" && cmp -s "$settings" "$tmp/settings" ||
        { echo "$remote has another net or settings; choose another run name" >&2; exit 1; }
else
    aws s3 cp "$net" "$remote/net.net" --only-show-errors
    aws s3 cp "$settings" "$remote/settings" --only-show-errors
    echo "$COMMIT" | aws s3 cp - "$remote/commit" --only-show-errors
fi

echo "launching sample $run"
sky jobs launch -y -d -n "fern-sample-$run" tools/sky/sample.yaml \
    ${INSTANCE:+--instance-type "$INSTANCE"} \
    --config jobs.bucket=s3://fern-runs/sky-tmp \
    --env RUN="$run" --env GAMES="${GAMES:-}" < /dev/null
