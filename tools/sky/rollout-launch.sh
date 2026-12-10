#!/bin/sh
# Launches a rollout benchmark's shards as SkyPilot managed jobs, one per
# shard (docs/rollouts.md), after putting its inputs in the bucket:
#
#   tools/sky/rollout-launch.sh <run> <net> <sample> <settings> <k> [i ...]
#
# run names s3://fern-runs/rollouts/<run>. net is the checkpoint the sample
# was made with, sample the sample file, and settings a fern script of set
# lines: set seed, set rollout games, set rollout truncate, set rollout vr.
# k is the number of shards; naming shards launches only those. The inputs
# are copied up only if the run has none yet, and refused if it has others,
# so launching again, to restart a shard, is safe. A shard already done is
# skipped by rollout.sh itself.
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
# uploads it and builds fern from it on the VM. Every launch appends a line
# to the run's launches, "<time> <commit> <shards>". A shard built from
# other sources than the run's other shards will not merge with them, so a
# launch is refused if src/, the Makefile or tools/fingerprint.c, the
# sources of the build id, differ from those of any commit in launches.
# Relaunch from that commit instead (git switch --detach <commit>), or set
# ANY_BUILD=1 when no shard of this launch will be merged with the others.
# A run from before launches were kept is checked against its commit file,
# once it has a shard.
set -eu
[ $# -ge 5 ] || {
    echo "usage: tools/sky/rollout-launch.sh <run> <net> <sample> <settings> <k> [i ...]" >&2
    exit 2
}
run=$1 net=$2 sample=$3 settings=$4 k=$5
shift 5
for f in "$net" "$sample" "$settings"; do
    [ -f "$f" ] || { echo "$f: no such file" >&2; exit 1; }
done
case $k in '' | *[!0-9]* | 0) echo "k is a positive number" >&2; exit 2 ;; esac
grep -v '^ *\(#\|$\)' "$settings" | grep -qv '^set \(seed\|rollout\|jacoby\|cube use\|gammons\) ' &&
    { echo "$settings: only set seed, rollout, and the rules (jacoby, cube use, gammons) for a PureTD net" >&2; exit 1; }

PATH=$HOME/.skypilot_env/bin:$PATH
command -v sky > /dev/null || { echo "sky is not installed" >&2; exit 1; }
[ -z "$(git status --porcelain)" ] ||
    { echo "commit first: the shards record the commit they ran" >&2; exit 1; }
COMMIT=$(git rev-parse --short HEAD)
BUILD="src Makefile tools/fingerprint.c"

remote=s3://fern-runs/rollouts/$run
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
if aws s3 cp "$remote/sample.bm" "$tmp/sample.bm" --only-show-errors 2> /dev/null; then
    aws s3 cp "$remote/net.net" "$tmp/net.net" --only-show-errors
    aws s3 cp "$remote/settings" "$tmp/settings" --only-show-errors
    for f in net.net sample.bm settings; do
        case $f in net.net) mine=$net ;; sample.bm) mine=$sample ;; *) mine=$settings ;; esac
        cmp -s "$mine" "$tmp/$f" ||
            { echo "$remote has another $f; choose another run name" >&2; exit 1; }
    done
    if aws s3 cp "$remote/launches" "$tmp/launches" --only-show-errors 2> /dev/null; then
        awk '{ print $2 }' "$tmp/launches" > "$tmp/built"
    else
        : > "$tmp/launches"
        if aws s3 ls "$remote/" | grep -q ' shard-.*\.bm$'; then
            aws s3 cp "$remote/commit" "$tmp/built" --only-show-errors
        else
            : > "$tmp/built"
            echo "$COMMIT" | aws s3 cp - "$remote/commit" --only-show-errors
        fi
    fi
    for c in $(sort -u "$tmp/built"); do
        if ! git rev-parse -q --verify "$c^{commit}" > /dev/null; then
            why="$run was launched from $c, which is not here: git fetch"
        elif ! git diff --quiet "$c" HEAD -- $BUILD; then
            why="$run was launched from $c, whose build differs from this one in
$(git diff --name-only "$c" HEAD -- $BUILD | sed 's/^/    /')
its shards would not merge with these: git switch --detach $c"
        else
            continue
        fi
        if [ "${ANY_BUILD:-}" = 1 ]; then
            echo "warning: $why" >&2
            echo "warning: ANY_BUILD=1, launching anyway" >&2
        else
            echo "$why" >&2
            exit 1
        fi
    done
else
    : > "$tmp/launches"
    aws s3 cp "$net" "$remote/net.net" --only-show-errors
    aws s3 cp "$sample" "$remote/sample.bm" --only-show-errors
    [ ! -f "$sample.games" ] ||
        aws s3 cp "$sample.games" "$remote/sample.bm.games" --only-show-errors
    aws s3 cp "$settings" "$remote/settings" --only-show-errors
    echo "$COMMIT" | aws s3 cp - "$remote/commit" --only-show-errors
fi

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
echo "$(date -u +%Y-%m-%dT%H:%M:%SZ) $COMMIT$shards" >> "$tmp/launches"
aws s3 cp "$tmp/launches" "$remote/launches" --only-show-errors

i=0
while [ "$i" -lt "$k" ]; do
    if want "$i" "$@"; then
        echo "launching $run shard $i/$k"
        sky jobs launch -y -d -n "fern-rollout-$run-$i" tools/sky/rollout.yaml \
            ${INSTANCE:+--instance-type "$INSTANCE"} \
            --config jobs.bucket=s3://fern-runs/sky-tmp \
            --env RUN="$run" --env SHARD="$i/$k" < /dev/null
    fi
    i=$((i + 1))
done
