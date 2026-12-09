#!/bin/sh
# One shard of a rollout benchmark on a cloud VM (docs/rollouts.md): fern's
# rollout of shard SHARD of a sample, kept in s3://fern-runs/rollouts/<run>/
# so that a spot VM taken away resumes where it was. tools/sky/rollout.yaml
# runs it and tools/sky/rollout-launch.sh launches that. It runs on a Mac
# too, for testing.
#
# The environment says what to roll out:
#
#   RUN       the run: $BUCKET/rollouts/$RUN, which holds net.net,
#             sample.bm and settings, a fern script of set lines
#   SHARD     i/k: this job rolls out every k-th record from the i-th
#   THREADS   fern's threads, by default every CPU
#
# The shard is shard-<i>-of-<k>.bm beside them, with its log and the VMs it
# ran on. It is copied up every 5 minutes and at the end; fern appends a
# record as each is done, so a VM taken away loses at most the records of
# its last 5 minutes, and the next VM continues the file.
set -eu

: "${RUN:?}" "${SHARD:?}"
BUCKET=${BUCKET:-s3://fern-runs}
REMOTE=$BUCKET/rollouts/$RUN
I=${SHARD%/*}
K=${SHARD#*/}
NAME=shard-$I-of-$K
D=${WORK:-$HOME/fern-rollout}/$RUN
FERN=$PWD/build/fern
CPUS=$(nproc --all 2>/dev/null || sysctl -n hw.ncpu)
THREADS=${THREADS:-$CPUS}

stamp() { date -u +%Y-%m-%dT%H:%M:%SZ; }
say() { echo "$(stamp) $RUN $NAME: $*"; }

up() {
    for f in "$NAME.bm" "$NAME.log" "$NAME.machines"; do
        [ ! -f "$D/$f" ] || aws s3 cp "$D/$f" "$REMOTE/$f" --only-show-errors ||
            say "copy of $f to $REMOTE failed"
    done
}

# AVX-512 when the CPU has it: the benchmark's build keys record it.
lanes=8
grep -q avx512f /proc/cpuinfo 2>/dev/null && lanes=16
make -j"$CPUS" build/fern CFLAGS="-std=c11 -O2 -g -march=native -pthread -Wall -Wextra -Wpedantic -DNET_LANES=$lanes" > /dev/null
"$FERN" --exec moves 4HPwATDgc/ABMA 3 1 | grep -q '^8/5 6/5$' ||
    { say "fern does not work here"; exit 1; }

mkdir -p "$D"
if [ -f "$D/$NAME.done" ] || aws s3 ls "$REMOTE/$NAME.done" > /dev/null 2>&1; then
    say "already done"
    exit 0
fi
for f in net.net sample.bm settings; do
    aws s3 cp "$REMOTE/$f" "$D/$f" --only-show-errors
done
aws s3 cp "$REMOTE/$NAME.bm" "$D/$NAME.bm" --only-show-errors 2> /dev/null ||
    rm -f "$D/$NAME.bm"
echo "$(stamp) $(uname -m), $CPUS cpus, lanes $lanes, $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2)" >> "$D/$NAME.machines"

{
    # A PureTD export (BGNN or BGNV) loads as puretd:, under the rules
    # its first line of settings may set before it: set jacoby off and
    # set cube use on for a cubeful net played without jacoby.
    case $(head -c 3 "$D/net.net") in
    BGN)
        grep '^set \(jacoby\|cube use\|gammons\) ' "$D/settings" || :
        echo "load weights puretd:$D/net.net" ;;
    *) echo "load weights $D/net.net" ;;
    esac
    cat "$D/settings"
    echo "set threads $THREADS"
    echo "rollout $D/sample.bm $D/$NAME.bm $SHARD"
} > "$D/$NAME.fern"
say "rolling out on $THREADS threads"

# While fern works, a copy up every 5 minutes.
# Its output goes to the log, so that its sleep, which outlives a kill of
# the loop, does not hold this script's output open.
( while sleep 300; do up; done ) >> "$D/$NAME.log" 2>&1 &
ticker=$!
status=0
"$FERN" "$D/$NAME.fern" >> "$D/$NAME.log" 2>&1 || status=$?
kill "$ticker" 2>/dev/null || :
wait "$ticker" 2>/dev/null || :
up
if [ "$status" -ne 0 ]; then
    tail -n 3 "$D/$NAME.log"
    say "fern stopped with status $status"
    exit 1
fi
stamp > "$D/$NAME.done"
aws s3 cp "$D/$NAME.done" "$REMOTE/$NAME.done" --only-show-errors
say "done: $(tail -n 1 "$D/$NAME.log")"
