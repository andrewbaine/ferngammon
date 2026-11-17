#!/bin/sh
# tools/sky/compare.sh on a cloud VM, beside the bucket: its matches are
# many and long, and a bearoff database is too big to copy to a laptop
# for them. tools/sky/compare-job.yaml runs it.
#
#   EXP        the experiment, s3://fern-runs/<exp>
#   PAIRS      the comparisons, "a:b ...", each run as compare.sh <exp> a b;
#              "a:b:alone" runs it with -a instead of -b, without the
#              database, so a net trained to need one plays alone
#   REF        compare.sh -r: the reference net, a key in the bucket
#   BEAROFF    compare.sh -b: a database in the bucket, copied here first
#   GAMES, STEP   compare.sh -n and -s
#
# The output is s3://fern-runs/<exp>/compare/<a>-vs-<b>.txt for each pair.
set -eu

: "${EXP:?}" "${PAIRS:?}"
BUCKET=${BUCKET:-s3://fern-runs}
GAMES=${GAMES:-16000}
STEP=${STEP:-1.5}
CPUS=$(nproc --all 2>/dev/null || sysctl -n hw.ncpu)
stamp() { date -u +%Y-%m-%dT%H:%M:%SZ; }

make -j"$CPUS" build/fern > /dev/null
db=
if [ -n "${BEAROFF:-}" ]; then
    db=../runs/bearoff/$(basename "$BEAROFF")
    mkdir -p ../runs/bearoff
    [ -f "$db" ] || aws s3 cp "$BUCKET/$BEAROFF" "$db" --only-show-errors
fi
mkdir -p compare-out
for p in $PAIRS; do
    a=${p%%:*}
    rest=${p#*:}
    b=${rest%%:*}
    how=
    [ "$rest" = "$b" ] || how=${rest#*:}
    name=$a-vs-$b${how:+-$how}
    out=compare-out/$name.txt
    echo "$(stamp) $EXP: $a against $b${how:+, $how}"
    if [ "$how" = alone ]; then
        sh tools/sky/compare.sh -n "$GAMES" -s "$STEP" ${REF:+-r "$REF"} -a \
            "$EXP" "$a" "$b" > "$out" 2>&1 || :
    else
        sh tools/sky/compare.sh -n "$GAMES" -s "$STEP" ${REF:+-r "$REF"} \
            ${db:+-b "$db"} "$EXP" "$a" "$b" > "$out" 2>&1 || :
    fi
    aws s3 cp "$out" "$BUCKET/$EXP/compare/$name.txt" --only-show-errors
    tail -n 4 "$out"
done
