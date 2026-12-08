#!/bin/sh
# One arm of an experiment on a cloud VM: a fern run trained for a budget
# of hours, in phases of backup, kept in s3://fern-runs/<exp>/<run>/ so that
# a spot VM taken away resumes where it was. tools/sky/arm.yaml runs it and
# tools/sky/launch.sh launches that. It runs on a Mac too, for testing.
#
# The environment says what to train:
#
#   EXP, RUN   where the run lives: $BUCKET/$EXP/$RUN
#   SEED       the run's seed: its starting weights and dice
#   PHASES     backup:seconds ..., as "sampled:13500 sextet:27000
#              bellman:13500"; the budget is their sum
#   HIDDEN, ALPHA, THREADS, ENCODING   as fern's settings
#   FROM       optional: a net in the bucket to start from, as
#              reference/tes128-1000000.net
#   FROM_RUN   optional, instead of FROM: another run of the bucket, as
#              grow/p128-s1, waited for until it is done. The run starts from its
#              newest checkpoint and goes on from its training time, so
#              that timeline.tsv counts the hours of both and PHASES is
#              the budget of the two together
#   GROW       optional: fern commands applied to the loaded net before
#              it trains, separated by +, a space in one written =, as
#              widen=256+deepen=1: Net2Net (README.md). After set seed,
#              which widen draws from
#   EVERY      checkpoint-every, in games (default 10000); a GPU run at
#              512,512 plays 100000 in about a minute
#   HALVINGS   how many times the run may halve its alpha after training
#              diverges (default 3)
#   EPISODES   optional: the games the run trains to, rather than to its
#              hours alone; a run with set schedule needs it, since its
#              rates fall over its games. The run ends at whichever of
#              the two comes first, and is done either way
#   TRAINING   optional: fern settings for a new run, separated by +, a
#              space in one written =, as set=optimizer=adam+set=batch=1024:
#              the optimizer, slots and gpu. A GPU VM builds fern with
#              CUDA, so set gpu on or learn works there
#   RULES      optional: dmp, cubeless, cubeful or jacoby; fern's default,
#              cubeless, if empty
#   BEAROFF    optional: a bearoff database in the bucket, as
#              bearoff/dmp-15-6.db, copied to the VM outside the run's
#              directory, which is synced up and must not hold it
#   BEAROFF_TRAINING   off, backup or stop, with BEAROFF (README.md)
#
# The fern run is $RUN/run, with config.json and the checkpoints. Beside it:
#
#   timeline.tsv  each checkpoint's games against the training seconds at
#                 which it was written, and the backup then: what comparing
#                 runs at equal hours needs
#   elapsed       training seconds so far
#   train.log     fern's output; machines, each VM the run was on; commit
#
# A run whose training diverges goes on from its last checkpoint at half
# its alpha, every rate of a list alike, up to HALVINGS times, then stops
# as done, with the alpha it diverged at in diverged; as
# tools/sky/stages.sh does: resuming at the same rate, the run diverges
# again. halvings counts them, and config.json keeps the alpha, so a new
# VM goes on at the rate the last one reached. No diverged update is ever
# saved, since fern stops before its next checkpoint. The time since that
# checkpoint is lost, and not counted.
#
# A VM taken away loses what it trained since its last checkpoint, and that
# time is not counted: a restart takes its training time from the
# timeline's row for the newest checkpoint, not from the elapsed it last
# synced.
set -eu

: "${EXP:?}" "${RUN:?}" "${SEED:?}" "${PHASES:?}"
BUCKET=${BUCKET:-s3://fern-runs}
HIDDEN=${HIDDEN:-256,256}
ALPHA=${ALPHA:-0.003}
THREADS=${THREADS:-4}
ENCODING=${ENCODING:-tesauro}
EVERY=${EVERY:-10000}
RULES=${RULES:-}
BEAROFF=${BEAROFF:-}
BEAROFF_TRAINING=${BEAROFF_TRAINING:-off}
HALVINGS=${HALVINGS:-3}
FROM_RUN=${FROM_RUN:-}
GROW=${GROW:-}
TRAINING=${TRAINING:-}
EPISODES=${EPISODES:-1000000000}
REMOTE=$BUCKET/$EXP/$RUN
D=${WORK:-$HOME/fern-run}/$RUN
R=$D/run
FERN=$PWD/build/fern
CPUS=$(nproc --all 2>/dev/null || sysctl -n hw.ncpu)

stamp() { date -u +%Y-%m-%dT%H:%M:%SZ; }
say() { echo "$(stamp) $RUN: $*"; }

# Resume needs only latest.net's state, which is the newest or, if the VM
# went between <g>.state and latest.net, the one before (fern writes them
# in that order). Each is the size of the net and its moments over again,
# so older ones are deleted here and in the bucket, and the nets kept.
prune_states() {
    ls "$R" 2>/dev/null | sed -n 's/^\([0-9][0-9]*\)\.state$/\1/p' |
        sort -rn | tail -n +3 | while read -r g; do rm -f "$R/$g.state"; done
}

sync_up() {
    prune_states
    aws s3 sync "$D/" "$REMOTE/" --exclude '*.tmp' --only-show-errors ||
        say "sync to $REMOTE failed"
    [ ! -d "$R" ] ||
        aws s3 sync "$R/" "$REMOTE/run/" --delete --exclude '*' \
            --include '*.state' --only-show-errors ||
        say "pruning states in $REMOTE failed"
}

# The backup of the phase at elapsed seconds and the second it ends, or
# "done" past the last.
phase_at() {
    end=0
    for p in $PHASES; do
        end=$((end + ${p#*:}))
        if [ "$1" -lt "$end" ]; then
            echo "${p%%:*} $end"
            return
        fi
    done
    echo "done $end"
}

newest() {
    ls "$R" 2>/dev/null | sed -n 's/^\([0-9][0-9]*\)\.net$/\1/p' | sort -n |
        tail -n 1
}

# Appends the newest checkpoint to the timeline if it is not there yet.
note() {
    g=$(newest)
    [ -n "$g" ] || return 0
    last=$(tail -n 1 "$D/timeline.tsv" | cut -f 2)
    [ "$g" = "$last" ] ||
        printf '%s\t%s\t%s\n' "$1" "$g" "$2" >> "$D/timeline.tsv"
}

set_elapsed() {
    echo "$1" > "$D/elapsed.tmp" && mv "$D/elapsed.tmp" "$D/elapsed"
}

# While fern trains: the training time and the timeline every 30 seconds,
# and a sync every 5 minutes.
ticker() {
    n=0
    while sleep 30; do
        e=$(($1 + $(date +%s) - $2))
        set_elapsed "$e"
        note "$e" "$3"
        n=$((n + 1))
        [ $((n % 10)) -ne 0 ] || sync_up
    done
}

# config.json with the backup of this phase. fern writes "backup" only when
# it is not bellman, and resume takes it from the file.
set_backup() {
    awk -v b="$1" '
        /"backup":/ { next }
        { line[n++] = $0 }
        END {
            for (i = 0; i < n - 1; i++) {
                l = line[i]
                if (i == n - 2) {
                    sub(/,$/, "", l)
                    if (b != "bellman")
                        l = l ","
                }
                print l
            }
            if (b != "bellman")
                printf "  \"backup\": \"%s\"\n", b
            print line[n - 1]
        }' "$R/config.json" > "$R/config.tmp"
    mv "$R/config.tmp" "$R/config.json"
}

# AVX-512 when the CPU has it: twice the lanes, and 1.1 to 1.5 times the
# plies of a big net. Checkpoints do not depend on the lanes.
lanes=8
grep -q avx512f /proc/cpuinfo 2>/dev/null && lanes=16
cuda=
command -v nvidia-smi > /dev/null 2>&1 && cuda=1
PATH=/usr/local/cuda/bin:$PATH make -j"$CPUS" build/fern CUDA="$cuda" CFLAGS="-std=c11 -O2 -g -march=native -pthread -Wall -Wextra -Wpedantic -DNET_LANES=$lanes" > /dev/null
"$FERN" --exec moves 4HPwATDgc/ABMA 3 1 | grep -q '^8/5 6/5$' ||
    { say "fern does not work here"; exit 1; }

mkdir -p "$D"
aws s3 sync "$REMOTE/" "$D/" --only-show-errors
# The database at the same path on every VM, since config.json names it
# and resume loads it from there. Fetched before training, so its minutes
# are not counted as training time.
DB=
if [ -n "$BEAROFF" ]; then
    DB=${WORK:-$HOME}/fern-bearoff/$(basename "$BEAROFF")
    mkdir -p "$(dirname "$DB")"
    [ -f "$DB" ] || aws s3 cp "$BUCKET/$BEAROFF" "$DB" --only-show-errors
fi
if [ -f "$D/done" ]; then
    say "already done"
    exit 0
fi
# A run that goes on from another starts at its newest checkpoint and the
# training seconds it had then.
START=0
if [ -n "$FROM_RUN" ]; then
    # Launched beside the run it goes on from, it waits for it: the wait
    # is not training time.
    while ! aws s3 ls "$BUCKET/$FROM_RUN/done" > /dev/null 2>&1; do
        say "waiting for $FROM_RUN"
        sleep 300
    done
    aws s3 cp "$BUCKET/$FROM_RUN/timeline.tsv" "$D/from-timeline.tmp" \
        --only-show-errors
    set -- $(tail -n 1 "$D/from-timeline.tmp")
    START=$1
    FROM=$FROM_RUN/run/$2.net
    say "from $FROM at $START s"
fi
[ -f "$D/commit" ] || echo "${COMMIT:-unknown}" > "$D/commit"
[ -f "$D/timeline.tsv" ] || printf 'elapsed\tgames\tbackup\n' > "$D/timeline.tsv"
echo "$(stamp) $(uname -m), $CPUS cpus, $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2)${cuda:+, $(nvidia-smi --query-gpu=name --format=csv,noheader | head -n 1)}" >> "$D/machines"

# A run with no config.json never wrote its first checkpoint: start over.
# config.json with every rate of its alpha halved, a number or a list.
halve_alpha() {
    awk '
        /"alpha":/ {
            n = split($0, parts, /[][ ,:]+/)
            out = ""
            for (i = 1; i <= n; i++)
                if (parts[i] ~ /^[0-9.e+-]+$/ && parts[i] ~ /[0-9]/)
                    out = out (out == "" ? "" : ", ") sprintf("%g", parts[i] / 2)
            list = index($0, "[") > 0
            printf "  \"alpha\": %s%s%s,\n", list ? "[" : "", out, list ? "]" : ""
            next
        }
        { print }' "$R/config.json" > "$R/config.tmp"
    mv "$R/config.tmp" "$R/config.json"
}
alpha_now() {
    sed -n 's/.*"alpha": \(.*\),$/\1/p' "$R/config.json"
}

[ -f "$D/halvings" ] || echo 0 > "$D/halvings"
if [ ! -f "$R/config.json" ]; then
    rm -rf "$R"
    set_elapsed "$START"
else
    # The newest checkpoint may be younger than the timeline's last row,
    # written in the seconds before the VM went: it is then counted at that
    # row's time, a little short, which favours no arm.
    g=$(newest)
    e=$(awk -F '\t' -v g="$g" -v s="$START" '
        NR > 1 && $2 + 0 <= g + 0 { e = $1 }
        END { print (e + 0 > s + 0 ? e + 0 : s + 0) }' "$D/timeline.tsv")
    set_elapsed "$e"
fi
say "from $(cat "$D/elapsed") s of $PHASES"

while :; do
    e=$(cat "$D/elapsed")
    set -- $(phase_at "$e")
    backup=$1
    end=$2
    [ "$backup" != done ] || break
    left=$((end - e))

    if [ -f "$R/config.json" ]; then
        set_backup "$backup"
        printf 'set threads %s\nresume %s\n' "$THREADS" "$R" > "$D/next.tmp"
    else
        {
            if [ -n "${FROM:-}" ]; then
                aws s3 cp "$BUCKET/$FROM" "$D/from.tmp" --only-show-errors
                echo "load weights $D/from.tmp"
            else
                echo "set hidden $HIDDEN"
                echo "set activation relu"
                echo "set encoding $ENCODING"
            fi
            case $RULES in
            '') ;;
            dmp) echo "set cube use off"; echo "set gammons off"; echo "set jacoby off" ;;
            cubeless) echo "set cube use off"; echo "set gammons on"; echo "set jacoby off" ;;
            cubeful) echo "set cube use on"; echo "set gammons on"; echo "set jacoby off" ;;
            jacoby) echo "set cube use on"; echo "set gammons on"; echo "set jacoby on" ;;
            *) say "RULES is dmp, cubeless, cubeful or jacoby"; exit 2 ;;
            esac
            if [ -n "$DB" ]; then
                echo "load bearoff $DB"
                echo "set bearoff training $BEAROFF_TRAINING"
            fi
            echo "set seed $SEED"
            [ -z "$GROW" ] || echo "$GROW" | tr '+=' '\n '
            echo "set alpha $ALPHA"
            [ -z "$TRAINING" ] || echo "$TRAINING" | tr '+=' '\n '
            echo "set backup $backup"
            echo "set episodes $EPISODES"
            echo "set checkpoint-every $EVERY"
            echo "set threads $THREADS"
            echo "set checkpoints $R"
            echo "train"
        } > "$D/next.tmp"
    fi
    say "$backup for $left s"

    # The run's name says its shape (tools/sky/launch.sh): refuse a net of
    # another, as one loaded by FROM of other widths than HIDDEN, once fern
    # has written its config.json.
    check_shape() {
        [ -f "$R/config.json" ] || return 0
        have=$(sed -n 's/.*"hidden": \[\(.*\)\],.*/\1/p' "$R/config.json" | tr -d ' ')
        [ "$have" = "$HIDDEN" ] && return 0
        say "the net is $have, not $HIDDEN as the run's name says; stopping"
        exit 1
    }
    check_shape

    # fern checkpoints and stops on SIGTERM, which timeout sends at the end
    # of the phase: status 124.
    start=$(date +%s)
    ticker "$e" "$start" "$backup" &
    tick=$!
    status=0
    timeout -s TERM -k 600 "$left" "$FERN" "$D/next.tmp" >> "$D/train.log" 2>&1 ||
        status=$?
    kill "$tick" 2>/dev/null || :
    wait "$tick" 2>/dev/null || :
    check_shape
    e=$((e + $(date +%s) - start))
    set_elapsed "$e"
    note "$e" "$backup"
    sync_up

    # Diverged: fern aborted before its next checkpoint, so the run's
    # newest is sound. Go on from it at half the alpha.
    if [ "$status" -ne 0 ] && [ "$status" -ne 124 ] &&
        tail -n 5 "$D/train.log" | grep -q 'training diverged'; then
        h=$(cat "$D/halvings")
        if [ "$h" -ge "$HALVINGS" ]; then
            # Done, not failed: a job that fails is restarted, and would
            # only diverge again. diverged says so, for whoever scores it.
            say "diverged at alpha $(alpha_now) after $h halvings; giving up"
            echo "$(alpha_now)" > "$D/diverged"
            stamp > "$D/done"
            sync_up
            exit 0
        fi
        # The time since the checkpoint was not trained into it.
        e=$(awk -F '\t' -v g="$(newest)" 'NR > 1 && $2 + 0 <= g + 0 { e = $1 }
                                         END { print e + 0 }' "$D/timeline.tsv")
        set_elapsed "$e"
        was=$(alpha_now)
        g=$(newest)
        halve_alpha
        echo $((h + 1)) > "$D/halvings"
        say "diverged at alpha $was; going on from ${g:-the start}${g:+ games} at $(alpha_now)"
        sync_up
        continue
    fi
    case $status in
    0 | 124) ;;
    *)
        tail -n 3 "$D/train.log"
        say "fern stopped with status $status"
        exit 1
        ;;
    esac
    # Trained to its episodes before its hours ran out: done.
    [ "$(newest)" != "$EPISODES" ] || break
done
stamp > "$D/done"
sync_up
say "done: $(newest) games in $(cat "$D/elapsed") s"
