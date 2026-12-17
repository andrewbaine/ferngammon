#!/bin/sh
# Puts a sample's or a rollout's inputs in the bucket, from the job:
#
#   tools/sky/inputs.sh <dir> <s3://bucket/path/of/the/run>
#
# sample-launch.sh and rollout-launch.sh gather the inputs in a directory,
# which SkyPilot copies to the VM, and sample.yaml and rollout.yaml run
# this before the work. So a launch needs no AWS credentials of its own:
# the job's role writes the bucket. The directory holds
#
#   net.net, settings, sample.bm   the inputs. One the run has already must
#                                  be the same, or the job is refused
#   sample.bm.games, commit        kept with them, if the run has none
#   launch     a rollout's launch, "<time> <commit> <shards>"
#   builds     a line for each commit of the repository: its id, and those
#              of src, Makefile and tools/fingerprint.c in it, the sources
#              of the build id. The VM has no git to ask
#   any-build  there if a launch from another build is to be let through
#
# A shard built from other sources than the run's others will not merge
# with them, so a rollout is refused if its build differs from that of any
# earlier launch. Each launch is an object of its own in the run,
# launch-<time>-<commit>, since its shards start together and would lose
# each other's lines in one file. Runs from before 2026-12-17 have one
# file, launches, and older ones only commit, which counts once the run
# has a shard. A launch that is recorded has passed, and is not checked
# again: a later one let through by ANY_BUILD=1 must not stop its shards
# when they are preempted.
#
# CHECK=1 only checks, and writes nothing: the launch scripts do so first
# when they can read the bucket, to refuse before there is a VM to pay.
set -eu
[ $# -eq 2 ] || { echo "usage: tools/sky/inputs.sh <dir> <remote>" >&2; exit 2; }
in=$1 remote=$2
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# ls exits 1 when the run has nothing yet, and otherwise on an error, which
# must not pass for an empty run.
aws s3 ls "$remote/" > "$tmp/ls" || [ $? -eq 1 ] ||
    { echo "cannot list $remote" >&2; exit 1; }
has() { awk -v f="$1" '$NF == f { y = 1 } END { exit !y }' "$tmp/ls"; }
get() { aws s3 cp "$remote/$1" "$tmp/$1" --only-show-errors; }
put() { aws s3 cp "$in/$1" "$remote/${2:-$1}" --only-show-errors; }

for f in net.net sample.bm settings; do
    if [ -f "$in/$f" ] && has "$f"; then
        get "$f"
        cmp -s "$in/$f" "$tmp/$f" ||
            { echo "$remote has another $f; choose another run name" >&2; exit 1; }
    fi
done

# The ids in builds of a commit, which may be given by its first digits.
build() { awk -v c="$1" 'index($1, c) == 1 { print $2, $3, $4; exit }' "$in/builds"; }

launch= fresh=false
if [ -f "$in/launch" ]; then
    launch=$(awk '{ gsub(":", "", $1); print "launch-" $1 "-" $2 }' "$in/launch")
    sed -n 's/.* launch-.*-\([0-9a-f]*\)$/\1/p' "$tmp/ls" > "$tmp/built"
    if has launches; then
        get launches
        awk '{ print $2 }' "$tmp/launches" >> "$tmp/built"
    fi
    if [ ! -s "$tmp/built" ]; then
        if grep -q ' shard-.*\.bm$' "$tmp/ls"; then
            get commit
            cat "$tmp/commit" > "$tmp/built"
        else
            # No shard yet, so no build to agree with: commit is this one's.
            fresh=true
        fi
    fi
    ! has "$launch" || : > "$tmp/built"
    commit=$(awk '{ print $2 }' "$in/launch")
    mine=$(build "$commit")
    [ -n "$mine" ] || { echo "$commit is not in $in/builds" >&2; exit 1; }
    for c in $(sort -u "$tmp/built"); do
        theirs=$(build "$c")
        [ "$theirs" != "$mine" ] || continue
        if [ -z "$theirs" ]; then
            why="$remote was launched from $c, which is not here: git fetch"
        else
            why="$remote was launched from $c, whose build differs from $commit's in
$(echo "$theirs $mine" | awk '{
    if ($1 != $4) print "    src"
    if ($2 != $5) print "    Makefile"
    if ($3 != $6) print "    tools/fingerprint.c" }')
its shards would not merge with these: git switch --detach $c"
        fi
        if [ -f "$in/any-build" ]; then
            echo "warning: $why" >&2
            echo "warning: ANY_BUILD=1, launching anyway" >&2
        else
            echo "$why" >&2
            exit 1
        fi
    done
fi
[ "${CHECK:-}" != 1 ] || exit 0

for f in net.net sample.bm sample.bm.games settings commit; do
    [ -f "$in/$f" ] || continue
    if ! has "$f" || { [ "$f" = commit ] && $fresh; }; then put "$f"; fi
done
[ -z "$launch" ] || has "$launch" || put launch "$launch"
