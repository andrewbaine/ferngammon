#!/bin/sh
# tools/sky/rollout-launch.sh and sample-launch.sh with the job's
# tools/sky/inputs.sh: the inputs put in the bucket, a sample taken from a
# finished sample run there, other inputs refused,
# the record of launches, and the refusal to add shards built from other
# sources than a run's earlier ones. Each is tried from a session that can
# read the bucket, which refuses before it launches, and from one that
# cannot, whose jobs refuse. In a scratch git repository, with a directory
# for the bucket and stand-ins for aws and sky.
set -eu
top=$PWD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail=0
no() { echo "rollout-launch (NOAWS=${NOAWS:-}): $*"; fail=1; }

mkdir -p "$tmp/bin" "$tmp/home" "$tmp/s3/fern-runs" \
    "$tmp/repo/tools/sky" "$tmp/repo/src"
cat > "$tmp/bin/aws" <<'X'
#!/bin/sh
# aws s3 cp <from> <to> and aws s3 ls <prefix>, on $S3 for s3://, and
# without credentials where $NOAWS is set.
set -eu
[ -z "${NOAWS:-}" ] || { echo "Unable to locate credentials" >&2; exit 253; }
s3_path() { case $1 in s3://*) echo "$S3/${1#s3://}" ;; *) echo "$1" ;; esac; }
case $2 in
cp)
    from=$(s3_path "$3") to=$(s3_path "$4")
    [ -f "$from" ] || exit 1
    mkdir -p "$(dirname "$to")"
    cp "$from" "$to" ;;
ls)
    d=$(s3_path "$3")
    [ -d "$d" ] || exit 1
    ls "$d" | sed 's/^/2026-12-10 00:00:00 1 /' ;;
esac
X
# sky jobs launch runs the job's first step at once, as the .yaml does, on
# a copy of INPUTS and with the cluster's credentials.
cat > "$tmp/bin/sky" <<'X'
#!/bin/sh
set -eu
echo "sky $*" >> "$SKYLOG"
inputs= run=
for a in "$@"; do
    case $a in INPUTS=*) inputs=${a#*=} ;; RUN=*) run=${a#*=} ;; esac
done
case $* in *fern-sample-*) kind=samples ;; *) kind=rollouts ;; esac
rm -rf "$VM"
cp -R "$inputs" "$VM"
NOAWS= sh tools/sky/inputs.sh "$VM" "s3://fern-runs/$kind/$run" \
    >> "$JOBLOG" 2>&1 || echo "job failed" >> "$JOBLOG"
X
# The server's container runs, so tools/sky/api.sh only checks that sky
# is logged in to it.
printf '#!/bin/sh\necho true\n' > "$tmp/bin/docker"
chmod +x "$tmp/bin/aws" "$tmp/bin/sky" "$tmp/bin/docker"

cd "$tmp/repo"
cp "$top/tools/sky/rollout-launch.sh" "$top/tools/sky/sample-launch.sh" \
    "$top/tools/sky/inputs.sh" "$top/tools/sky/api.sh" tools/sky/
echo one > src/a.c
echo all: > Makefile
echo net > net.net
echo other > other
echo sample > sample.bm
echo 'set seed 1' > settings
printf 'net.net\nother\nsample.bm\nsettings\n' > .gitignore
commit() { git -c user.name=t -c user.email=t@t commit -q "$@"; }
git init -q
git add -A
commit -m one
one=$(git rev-parse --short HEAD)
echo doc > notes
git add notes
commit -m notes
notes=$(git rev-parse --short HEAD)
echo two > src/a.c
commit -am two
two=$(git rev-parse --short HEAD)

# try <command>: runs it with the stand-ins. Its status is in $st and its
# output in $out, and the jobs' output in job.log.
try() {
    : > "$tmp/job.log"
    st=0
    out=$(SKYPILOT_API_SERVER_ENDPOINT=http://fern:pw@127.0.0.1:46580 \
        HOME=$tmp/home PATH="$tmp/bin:$PATH" S3=$tmp/s3 VM=$tmp/vm \
        SKYLOG=$tmp/sky.log JOBLOG=$tmp/job.log NOAWS=$NOAWS \
        ANY_BUILD=${ANY_BUILD:-} "$@" 2>&1) || st=$?
}
launch() {
    try sh tools/sky/rollout-launch.sh r net.net sample.bm settings 4 "$@"
}
sample() { try sh tools/sky/sample-launch.sh s "$1" settings; }
# refused <what>: the launch, if it can read the bucket, and else the job
# was refused. Leaves the refusal in $why.
refused() {
    if [ -z "$NOAWS" ]; then
        [ "$st" != 0 ] || no "$1: launched"
        [ ! -s "$tmp/job.log" ] || no "$1: a job ran"
        why=$out
    else
        grep -q '^job failed' "$tmp/job.log" || no "$1: job not refused"
        why=$(cat "$tmp/job.log")
    fi
}
passed() {
    [ "$st" = 0 ] || no "$1: refused: $out"
    if grep -q '^job failed' "$tmp/job.log"; then
        no "$1: job refused: $(cat "$tmp/job.log")"
    fi
}
says() { echo "$why" | grep -q "$2" || no "$1: unexplained: $why"; }
at() { git checkout -q --detach "$1"; }
records() { ls "$remote" | grep -c '^launch-' || :; }

rollouts() {
    remote=$tmp/s3/fern-runs/rollouts/r
    rm -rf "$remote" "$tmp/sky.log"
    at "$one"
    launch
    passed "first launch"
    [ "$(cat "$remote/commit")" = "$one" ] || no "commit is not $one"
    for f in net.net sample.bm settings; do
        cmp -s "$f" "$remote/$f" || no "$f not put in the bucket"
    done
    [ "$(records)" = 1 ] || no "first launch recorded $(records) times"
    grep -q " $one 0/4 1/4 2/4 3/4\$" "$remote"/launch-* ||
        no "first launch misrecorded: $(cat "$remote"/launch-*)"
    [ "$(grep -c fern-rollout-r- "$tmp/sky.log")" = 4 ] ||
        no "not 4 shards launched"

    # Another input is refused and does not replace the run's.
    try sh tools/sky/rollout-launch.sh r other sample.bm settings 4 1
    refused "another net"
    says "another net" 'has another net.net'
    cmp -s net.net "$remote/net.net" || no "another net replaced the run's"

    # One that a job was stopped before putting there is filled in.
    rm "$remote/settings"
    launch 1
    passed "inputs half there"
    cmp -s settings "$remote/settings" || no "missing input not filled in"

    # A change outside the build's sources is no reason to refuse.
    at "$notes"
    launch 2
    passed "relaunch at the same build"
    grep -q " $notes 2/4\$" "$remote"/launch-*"-$notes" ||
        no "relaunch of shard 2 misrecorded"
    rm -rf "$tmp/vm2"
    cp -R "$tmp/vm" "$tmp/vm2"

    # A change to src/ is.
    at "$two"
    n=$(records)
    launch 3
    refused "another build"
    # Either commit launched so far had the first build.
    says "another build" 'launched from [0-9a-f]*, whose build differs'
    says "another build" '^    src$'
    c=$(echo "$why" | sed -n 's/.*git switch --detach //p' | head -n 1)
    git diff --quiet "$c" "$one" -- src || no "way out $c is not the first build"
    [ "$(records)" = "$n" ] || no "refused launch recorded"
    ANY_BUILD=1
    launch 3
    ANY_BUILD=
    passed "ANY_BUILD=1"
    [ "$(records)" = $((n + 1)) ] || no "ANY_BUILD=1 not recorded"
    grep -q '^warning: ANY_BUILD=1' "$tmp/job.log" || no "ANY_BUILD=1 unwarned"

    # An earlier launch's shard, preempted, goes on all the same.
    PATH="$tmp/bin:$PATH" S3=$tmp/s3 NOAWS= sh tools/sky/inputs.sh \
        "$tmp/vm2" s3://fern-runs/rollouts/r > "$tmp/job.log" 2>&1 ||
        no "preempted shard refused: $(cat "$tmp/job.log")"

    # A run with no record of launches: its commit file, once it has a shard.
    rm "$remote"/launch-*
    echo "$one" > "$remote/commit"
    launch 1
    passed "run without shards"
    [ "$(cat "$remote/commit")" = "$two" ] ||
        no "commit of a run without shards not renewed"
    rm "$remote"/launch-*
    echo "$one" > "$remote/commit"
    : > "$remote/shard-0-of-4.bm"
    launch 1
    refused "old run with a shard"
    says "old run with a shard" "launched from $one"

    # A run that kept its launches in one file.
    echo "$two" > "$remote/commit"
    echo "2026-12-10T00:00:00Z $one 0/4" > "$remote/launches"
    launch 1
    refused "launches file"
    says "launches file" "launched from $one"

    # A commit that is not in the repository.
    echo "2026-12-10T00:00:00Z abcdef0 0/4" > "$remote/launches"
    launch 1
    refused "unknown commit"
    says "unknown commit" 'abcdef0, which is not here'
}

samples() {
    remote=$tmp/s3/fern-runs/samples/s
    rm -rf "$remote"
    at "$one"
    sample net.net
    passed "sample"
    cmp -s net.net "$remote/net.net" && cmp -s settings "$remote/settings" ||
        no "sample: inputs not put in the bucket"
    [ "$(cat "$remote/commit")" = "$one" ] || no "sample: commit is not $one"
    at "$two"
    sample net.net
    passed "sample again"
    [ "$(cat "$remote/commit")" = "$one" ] || no "sample again: commit replaced"
    sample other
    refused "sample of another net"
    says "sample of another net" 'has another net.net'
    cmp -s net.net "$remote/net.net" || no "sample: net replaced"
}

# A rollout of a sample that is in the bucket already.
from_bucket() {
    remote=$tmp/s3/fern-runs/rollouts/b
    made=$tmp/s3/fern-runs/samples/made
    rm -rf "$remote" "$made"
    mkdir -p "$made"
    cp sample.bm "$made/sample.bm"
    echo games > "$made/sample.bm.games"
    at "$one"
    bucket() {
        try sh tools/sky/rollout-launch.sh b net.net "$1" settings 4 1
    }

    bucket s3://fern-runs/samples/made
    refused "unfinished sample"
    says "unfinished sample" 'samples/made is not done'
    [ ! -e "$remote" ] || no "unfinished sample: the run was begun"
    bucket s3://fern-runs/samples/none
    refused "no such sample"
    says "no such sample" 'samples/none is not done'

    : > "$made/done"
    bucket s3://fern-runs/samples/made/
    passed "sample from the bucket"
    for f in sample.bm sample.bm.games; do
        cmp -s "$made/$f" "$remote/$f" || no "$f not taken from the sample"
    done
    bucket s3://fern-runs/samples/made
    passed "sample from the bucket again"
    bucket sample.bm
    passed "the same sample, sent"

    echo another > "$made/sample.bm"
    bucket s3://fern-runs/samples/made
    refused "another sample from the bucket"
    says "another sample from the bucket" 'has another sample.bm'
    cmp -s sample.bm "$remote/sample.bm" || no "sample replaced"

    : > "$tmp/sky.log"
    for s in s3://fern-runs/samples/ s3://fern-runs/samples/made/sample.bm \
        s3://fern-runs/rollouts/b s3://elsewhere/samples/made; do
        bucket "$s"
        [ "$st" = 2 ] || no "$s: taken for a sample run"
    done
    bucket missing.bm
    [ "$st" = 1 ] || no "missing.bm: launched"
    [ ! -s "$tmp/sky.log" ] || no "a bad sample launched a job"
}

for NOAWS in "" 1; do
    rollouts
    samples
    from_bucket
done

# An error of aws's is not taken for an empty run.
if PATH="$tmp/bin:$PATH" S3=$tmp/s3 NOAWS=1 sh tools/sky/inputs.sh \
    "$tmp/vm2" s3://fern-runs/rollouts/new > /dev/null 2>&1; then
    no "a run that cannot be listed passed"
fi

[ "$fail" = 0 ] && echo "rollout-launch ok"
exit "$fail"
