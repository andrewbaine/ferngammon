#!/bin/sh
# Launches a rollout benchmark's shards as SkyPilot managed jobs, one per
# shard (docs/rollouts.md), with the inputs, which the jobs put in the
# bucket:
#
#   tools/sky/rollout-launch.sh <run> <net> <sample> <settings> <k> [i ...]
#
# run names s3://fern-runs/rollouts/<run>. net is the checkpoint the sample
# was made with, sample the sample file, or s3://fern-runs/samples/<run>
# for the one a finished sample-launch.sh run left there, which the jobs
# fetch, and settings a fern script of set lines: set seed, set rollout
# games, set rollout truncate, set rollout vr.
# k is the number of shards; naming shards launches only those. SkyPilot
# sends the inputs to the VMs, and tools/sky/inputs.sh copies them up there
# only if the run has none yet, and stops the job if it has others, so
# launching again, to restart a shard, is safe, and needs no AWS
# credentials. A shard already done is skipped by rollout.sh itself.
#
# When every shard is done, copy them down and merge them:
#
#   aws s3 sync s3://fern-runs/rollouts/<run>/ <dir>/
#   fern --exec merge <dir>/bench.bm <dir>/sample.bm <dir>/shard-%d-of-<k>.bm <k>
#
# INSTANCE names another instance type than rollout.yaml's c7i.48xlarge,
# for small runs; every shard of a run must use the same one.
#
# Runs from the worktree's top level, with the worktree clean: SkyPilot
# uploads it and builds fern from it on the VM. Every launch leaves a line
# in the run, "<time> <commit> <shards>", as launch-<time>-<commit>. A shard
# built from other sources than the run's other shards will not merge with
# them, so inputs.sh also stops a job if src/, the Makefile or
# tools/fingerprint.c, the sources of the build id, differ from those of
# any earlier launch. Relaunch from that commit instead (git switch
# --detach <commit>), or set ANY_BUILD=1 when no shard of this launch will
# be merged with the others.
#
# With AWS credentials that read the bucket, the same checks are made here
# first, and refuse the launch. Without, look at the jobs' logs once they
# have started: a refused job fails.
set -eu
[ $# -ge 5 ] || {
    echo "usage: tools/sky/rollout-launch.sh <run> <net> <sample> <settings> <k> [i ...]" >&2
    exit 2
}
run=$1 net=$2 sample=$3 settings=$4 k=$5
shift 5
from=
case $sample in
s3://*)
    from=${sample%/}
    name=${from#s3://fern-runs/samples/}
    case $name in
    '' | */*)
        echo "$sample: a sample in the bucket is s3://fern-runs/samples/<run>" >&2
        exit 2 ;;
    esac ;;
esac
for f in "$net" "$settings"; do
    [ -f "$f" ] || { echo "$f: no such file" >&2; exit 1; }
done
[ -n "$from" ] || [ -f "$sample" ] ||
    { echo "$sample: no such file" >&2; exit 1; }
case $k in '' | *[!0-9]* | 0) echo "k is a positive number" >&2; exit 2 ;; esac
grep -v '^ *\(#\|$\)' "$settings" | grep -qv '^set \(seed\|rollout\|jacoby\|cube use\|gammons\) ' &&
    { echo "$settings: only set seed, rollout, and the rules (jacoby, cube use, gammons) for a PureTD net" >&2; exit 1; }

command -v sky > /dev/null || { echo "sky is not on PATH" >&2; exit 1; }
[ -z "$(git status --porcelain)" ] ||
    { echo "commit first: the shards record the commit they ran" >&2; exit 1; }
COMMIT=$(git rev-parse --short HEAD)
. tools/sky/api.sh
sky_api_home

remote=s3://fern-runs/rollouts/$run
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cp "$net" "$tmp/net.net"
if [ -n "$from" ]; then
    echo "$from" > "$tmp/sample-from"
else
    cp "$sample" "$tmp/sample.bm"
    [ ! -f "$sample.games" ] || cp "$sample.games" "$tmp/sample.bm.games"
fi
cp "$settings" "$tmp/settings"
echo "$COMMIT" > "$tmp/commit"
[ "${ANY_BUILD:-}" != 1 ] || : > "$tmp/any-build"
# The build's sources in every commit here, for inputs.sh to compare: "-"
# for one a commit lacks.
git rev-list --all HEAD > "$tmp/commits"
awk '{ print $1 ":src"; print $1 ":Makefile"; print $1 ":tools/fingerprint.c" }' \
    "$tmp/commits" | git cat-file --batch-check='%(objectname)' |
    sed 's/.* missing$/-/' | paste -d ' ' - - - |
    paste -d ' ' "$tmp/commits" - > "$tmp/builds"
rm "$tmp/commits"

# want i [shards ...]: whether shard i is to be launched.
want() {
    [ $# -gt 1 ] || return 0
    w=$1
    shift
    for s in "$@"; do [ "$s" = "$w" ] && return 0; done
    return 1
}
shards=
i=0
while [ "$i" -lt "$k" ]; do
    want "$i" "$@" && shards="$shards $i/$k"
    i=$((i + 1))
done
echo "$(date -u +%Y-%m-%dT%H:%M:%SZ) $COMMIT$shards" > "$tmp/launch"
if aws s3 ls s3://fern-runs/ > /dev/null 2>&1; then
    CHECK=1 sh tools/sky/inputs.sh "$tmp" "$remote"
else
    echo "the bucket cannot be read from here: the jobs check the inputs and build"
fi

i=0
while [ "$i" -lt "$k" ]; do
    if want "$i" "$@"; then
        echo "launching $run shard $i/$k"
        sky jobs launch -y -d -n "fern-rollout-$run-$i" tools/sky/rollout.yaml \
            ${INSTANCE:+--instance-type "$INSTANCE"} \
            --config jobs.bucket=s3://fern-runs/sky-tmp \
            --env INPUTS="$tmp" --env RUN="$run" --env SHARD="$i/$k" < /dev/null
    fi
    i=$((i + 1))
done
