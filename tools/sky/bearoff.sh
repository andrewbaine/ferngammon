#!/bin/sh
# One bearoff database built on a cloud VM and kept in
# s3://fern-runs/bearoff/: tools/sky/bearoff.yaml runs it, and
# tools/sky/bearoff-launch.sh launches that. It runs on a Mac too, for
# testing.
#
# The environment says what to build:
#
#   RULES     dmp, cubeless, cubeful or jacoby
#   C, P      checkers and points, as bearoff build takes them
#   THREADS   fern's threads, by default every CPU
#
# The database is <rules>-<C>-<P>.db, beside its build log, the machine it
# was built on, its commit, and .done once it is up. A build has no
# checkpoints: a VM taken away starts it again, which costs minutes.
set -eu

: "${RULES:?}" "${C:?}" "${P:?}"
BUCKET=${BUCKET:-s3://fern-runs}
REMOTE=$BUCKET/bearoff
NAME=$RULES-$C-$P
D=${WORK:-$HOME/fern-bearoff}
FERN=$PWD/build/fern
CPUS=$(nproc --all 2>/dev/null || sysctl -n hw.ncpu)
THREADS=${THREADS:-$CPUS}

stamp() { date -u +%Y-%m-%dT%H:%M:%SZ; }
say() { echo "$(stamp) $NAME: $*"; }

case $RULES in
dmp) rules='set gammons off' ;;
cubeless) rules='' ;;
cubeful) rules='set cube use on' ;;
jacoby) rules='set cube use on
set jacoby on' ;;
*) say "RULES is dmp, cubeless, cubeful or jacoby"; exit 2 ;;
esac

if aws s3 ls "$REMOTE/$NAME.done" > /dev/null 2>&1; then
    say "already done"
    exit 0
fi

make -j"$CPUS" build/fern > /dev/null
"$FERN" --exec moves 4HPwATDgc/ABMA 3 1 | grep -q '^8/5 6/5$' ||
    { say "fern does not work here"; exit 1; }

mkdir -p "$D"
echo "$(stamp) $(uname -m), $CPUS cpus, $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2), $(free -g 2>/dev/null | awk '/^Mem:/ {print $2 " GB"}')" >> "$D/$NAME.machines"
{
    [ -z "$rules" ] || echo "$rules"
    echo "set threads $THREADS"
    echo "bearoff build $C $P $D/$NAME.db"
} > "$D/$NAME.fern"
say "building on $THREADS threads"
status=0
"$FERN" "$D/$NAME.fern" >> "$D/$NAME.log" 2>&1 || status=$?
for f in "$NAME.log" "$NAME.machines"; do
    aws s3 cp "$D/$f" "$REMOTE/$f" --only-show-errors || say "copy of $f failed"
done
if [ "$status" -ne 0 ]; then
    tail -n 3 "$D/$NAME.log"
    say "fern stopped with status $status"
    exit 1
fi
aws s3 cp "$D/$NAME.db" "$REMOTE/$NAME.db" --only-show-errors
[ -z "${COMMIT:-}" ] || echo "$COMMIT" | aws s3 cp - "$REMOTE/$NAME.commit" --only-show-errors
stamp | aws s3 cp - "$REMOTE/$NAME.done" --only-show-errors
say "done: $(tail -n 1 "$D/$NAME.log")"
