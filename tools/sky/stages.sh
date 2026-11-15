#!/bin/sh
# A curriculum of fern runs on a cloud VM: stages trained one after another,
# each starting from the final net of the one before, kept in
# s3://fern-runs/<exp>/<run>/<stage>/ so that a spot VM taken away resumes
# the stage it was in. tools/sky/stages.yaml runs it and
# tools/sky/stages-launch.sh launches that. It runs on a Mac too, for
# testing.
#
# The environment says what to train:
#
#   EXP, RUN   where the curriculum lives: $BUCKET/$EXP/$RUN
#   FROM       the net in the bucket the first stage starts from, as
#              reference/cubeless128-tes-1000000.net; empty for a new net of
#              HIDDEN, ACTIVATION and ENCODING (fern's settings), whose
#              first stage's seed also sets its starting weights
#   STAGES     name:rules:games ..., as "cubeful:cubeful:1000000
#              money:jacoby:1000000"; rules is dmp, cubeless, cubeful or
#              jacoby, each a stage of fern's curriculum, so each stage's
#              rules must be at least as rich as the one before's
#   SEED       the first stage's seed; stage i's is SEED + i
#   ALPHA, THREADS, EVERY   fern's alpha, threads and checkpoint-every
#
# Stage <name> is the fern run $RUN/<name>, with config.json and the
# checkpoints; it is done when <games>.net is there. Beside the stages:
# train.log, fern's output; machines, each VM the run was on; commit; and
# done, when every stage is.
#
# A VM taken away loses what it trained since its stage's last checkpoint
# that was copied up: the run is copied up every 5 minutes, and fern
# checkpoints every EVERY games.
set -eu

: "${EXP:?}" "${RUN:?}" "${STAGES:?}" "${SEED:?}"
FROM=${FROM:-}
HIDDEN=${HIDDEN:-128}
ACTIVATION=${ACTIVATION:-relu}
ENCODING=${ENCODING:-tesauro}
BUCKET=${BUCKET:-s3://fern-runs}
ALPHA=${ALPHA:-0.003}
THREADS=${THREADS:-4}
EVERY=${EVERY:-50000}
REMOTE=$BUCKET/$EXP/$RUN
D=${WORK:-$HOME/fern-stages}/$RUN
FERN=$PWD/build/fern
CPUS=$(nproc --all 2>/dev/null || sysctl -n hw.ncpu)

stamp() { date -u +%Y-%m-%dT%H:%M:%SZ; }
say() { echo "$(stamp) $EXP/$RUN: $*"; }

sync_up() {
    aws s3 sync "$D/" "$REMOTE/" --exclude '*.tmp' --only-show-errors ||
        say "sync to $REMOTE failed"
}

# fern's settings for a stage's rules.
rules_settings() {
    case $1 in
    dmp) echo "set cube use off"; echo "set gammons off"; echo "set jacoby off" ;;
    cubeless) echo "set cube use off"; echo "set gammons on"; echo "set jacoby off" ;;
    cubeful) echo "set cube use on"; echo "set gammons on"; echo "set jacoby off" ;;
    jacoby) echo "set cube use on"; echo "set gammons on"; echo "set jacoby on" ;;
    *) return 1 ;;
    esac
}

# Check the stages before anything runs.
for s in $STAGES; do
    IFS=: read -r name rules games <<EOF
$s
EOF
    case $name in '' | *[!a-z0-9-]*) say "bad stage name in $s"; exit 2 ;; esac
    rules_settings "$rules" > /dev/null || { say "bad rules in $s"; exit 2; }
    case $games in '' | *[!0-9]*) say "bad games in $s"; exit 2 ;; esac
done

make -j"$CPUS" build/fern > /dev/null
"$FERN" --exec moves 4HPwATDgc/ABMA 3 1 | grep -q '^8/5 6/5$' ||
    { say "fern does not work here"; exit 1; }

mkdir -p "$D"
aws s3 sync "$REMOTE/" "$D/" --only-show-errors
if [ -f "$D/done" ]; then
    say "already done"
    exit 0
fi
[ -f "$D/commit" ] || echo "${COMMIT:-unknown}" > "$D/commit"
echo "$(stamp) $(uname -m), $CPUS cpus, $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2)" >> "$D/machines"

from=
if [ -n "$FROM" ]; then
    from=$D/from.net
    [ -f "$from" ] || aws s3 cp "$BUCKET/$FROM" "$from" --only-show-errors
fi
i=0
for s in $STAGES; do
    IFS=: read -r name rules games <<EOF
$s
EOF
    R=$D/$name
    if [ -f "$R/$games.net" ]; then
        say "$name: done"
    else
        if [ -f "$R/config.json" ]; then
            say "$name: resuming"
            printf 'set threads %s\nresume %s\n' "$THREADS" "$R" > "$D/next.tmp"
        else
            # A stage with no config.json never started: start it afresh.
            rm -rf "$R"
            say "$name: $rules for $games games"
            {
                if [ -n "$from" ]; then
                    echo "load weights $from"
                else
                    echo "set hidden $HIDDEN"
                    echo "set activation $ACTIVATION"
                    echo "set encoding $ENCODING"
                fi
                rules_settings "$rules"
                echo "set alpha $ALPHA"
                echo "set episodes $games"
                echo "set checkpoint-every $EVERY"
                echo "set threads $THREADS"
                echo "set seed $((SEED + i))"
                echo "set checkpoints $R"
                echo "train"
            } > "$D/next.tmp"
        fi
        # Its output goes to the log, so that its sleep, which outlives a
        # kill of the loop, does not hold this script's output open.
        ( while sleep 300; do sync_up; done ) >> "$D/train.log" 2>&1 &
        ticker=$!
        status=0
        "$FERN" "$D/next.tmp" >> "$D/train.log" 2>&1 || status=$?
        kill "$ticker" 2>/dev/null || :
        wait "$ticker" 2>/dev/null || :
        sync_up
        # A run already at its games says so and writes nothing: the final
        # checkpoint was lost, but latest.net holds it. Keep it under its
        # name, so the next stage can start from it.
        if [ "$status" -eq 0 ] && [ ! -f "$R/$games.net" ] &&
            tail -n 1 "$D/train.log" | grep -q "already trained to $games games"; then
            cp "$R/latest.net" "$R/$games.net"
            sync_up
        fi
        if [ "$status" -ne 0 ] || [ ! -f "$R/$games.net" ]; then
            tail -n 3 "$D/train.log"
            say "$name: fern stopped with status $status"
            exit 1
        fi
        say "$name: done"
    fi
    from=$R/$games.net
    i=$((i + 1))
done
stamp > "$D/done"
sync_up
say "done"
