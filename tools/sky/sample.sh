#!/bin/sh
# A sample of hard decisions (docs/rollouts.md) on a cloud VM: fern's sample
# of a net, kept in s3://fern-runs/samples/<run>/. tools/sky/sample.yaml
# runs it and tools/sky/sample-launch.sh launches that. It runs on a Mac
# too, for testing.
#
# The environment says what to sample:
#
#   RUN       the run: $BUCKET/samples/$RUN, which holds net.net and
#             settings, a fern script of set seed and set sample lines
#   GAMES     sample's <games>, the most it plays (default 100000); with
#             set sample decisions it stops once that many are kept
#   THREADS   fern's threads, by default every CPU
#
# The sample is sample.bm and sample.bm.games beside them, with its log and
# the VMs it ran on, and done when it is whole. A sample is the same at any
# thread count but is made in one go, so a VM taken away starts it again.
set -eu

: "${RUN:?}"
BUCKET=${BUCKET:-s3://fern-runs}
REMOTE=$BUCKET/samples/$RUN
D=${WORK:-$HOME/fern-sample}/$RUN
FERN=$PWD/build/fern
CPUS=$(nproc --all 2>/dev/null || sysctl -n hw.ncpu)
THREADS=${THREADS:-$CPUS}
GAMES=${GAMES:-100000}

stamp() { date -u +%Y-%m-%dT%H:%M:%SZ; }
say() { echo "$(stamp) $RUN: $*"; }

lanes=8
grep -q avx512f /proc/cpuinfo 2>/dev/null && lanes=16
make -j"$CPUS" build/fern CFLAGS="-std=c11 -O2 -g -march=native -pthread -Wall -Wextra -Wpedantic -DNET_LANES=$lanes" > /dev/null
"$FERN" --exec moves 4HPwATDgc/ABMA 3 1 | grep -q '^8/5 6/5$' ||
    { say "fern does not work here"; exit 1; }

if aws s3 ls "$REMOTE/done" > /dev/null 2>&1; then
    say "already done"
    exit 0
fi
# sample writes only new files, and a sample cut short is no use.
rm -rf "$D"
mkdir -p "$D"
for f in net.net settings; do
    aws s3 cp "$REMOTE/$f" "$D/$f" --only-show-errors
done
aws s3 cp "$REMOTE/machines" "$D/machines" --only-show-errors 2> /dev/null ||
    :
echo "$(stamp) $(uname -m), $CPUS cpus, lanes $lanes, $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2)" >> "$D/machines"
aws s3 cp "$D/machines" "$REMOTE/machines" --only-show-errors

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
    echo "sample $GAMES $D/sample.bm"
} > "$D/sample.fern"
say "sampling on $THREADS threads"
status=0
"$FERN" "$D/sample.fern" > "$D/sample.log" 2>&1 || status=$?
aws s3 cp "$D/sample.log" "$REMOTE/sample.log" --only-show-errors
if [ "$status" -ne 0 ]; then
    tail -n 3 "$D/sample.log"
    say "fern stopped with status $status"
    exit 1
fi
# The provenance first and done last, so that a done sample in the bucket
# is whole.
aws s3 cp "$D/sample.bm.games" "$REMOTE/sample.bm.games" --only-show-errors
aws s3 cp "$D/sample.bm" "$REMOTE/sample.bm" --only-show-errors
stamp | aws s3 cp - "$REMOTE/done" --only-show-errors
say "done: $(tail -n 1 "$D/sample.log")"
