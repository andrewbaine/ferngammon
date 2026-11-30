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
#   STAGES     name:rules:phases ..., as "cubeful:cubeful:1000000
#              money:jacoby:sampled/250000,sextet/500000,bellman/250000";
#              rules is dmp, cubeless, cubeful or jacoby, each a stage of
#              fern's curriculum, so each stage's rules must be at least as
#              rich as the one before's. phases is backup/games,... : the
#              games each backup trains in turn, multiples of EVERY; a bare
#              number is bellman alone. A fourth field, name:rules:phases:
#              alpha, gives the stage its own alpha
#   SEED       the first stage's seed; stage i's is SEED + i
#   ALPHA, THREADS, EVERY   fern's alpha, threads and checkpoint-every;
#              ALPHA is for stages that give none
#   HALVINGS   how many times a stage may halve its alpha (default 3)
#
# Stage <name> is the fern run $RUN/<name>, with config.json and the
# checkpoints. A phase is done when the checkpoint at its end is there, and
# the stage with its last phase; a phase after the first resumes the run
# with config.json's backup and episodes changed. Beside the stages:
# train.log, fern's output; machines, each VM the run was on; commit; and
# done, when every stage is.
#
# A VM taken away loses what it trained since its stage's last checkpoint
# that was copied up: the run is copied up every 5 minutes, and fern
# checkpoints every EVERY games.
#
# A stage whose training diverges resumes from its last checkpoint at half
# its alpha, up to HALVINGS times. Its alpha is kept in <stage>.alpha, so a
# new VM goes on at the alpha the last one reached, and every phase's
# resume writes it into config.json.
set -eu

: "${EXP:?}" "${RUN:?}" "${STAGES:?}" "${SEED:?}"
FROM=${FROM:-}
HIDDEN=${HIDDEN:-128}
ACTIVATION=${ACTIVATION:-relu}
ENCODING=${ENCODING:-tesauro}
BUCKET=${BUCKET:-s3://fern-runs}
ALPHA=${ALPHA:-0.003}
HALVINGS=${HALVINGS:-3}
THREADS=${THREADS:-4}
EVERY=${EVERY:-50000}
REMOTE=$BUCKET/$EXP/$RUN
D=${WORK:-$HOME/fern-stages}/$RUN
FERN=${FERN:-$PWD/build/fern}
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

# A stage's phases as "backup end" lines, end the cumulative games at the
# phase's end. Fails on a bad spec.
phases() {
    end=0
    for p in $(echo "$1" | tr , ' '); do
        case $p in
        */*) b=${p%%/*} g=${p#*/} ;;
        *) b=bellman g=$p ;;
        esac
        case $b in bellman | sextet | sampled) ;; *) return 1 ;; esac
        case $g in '' | *[!0-9]* | 0) return 1 ;; esac
        [ $((g % EVERY)) -eq 0 ] || return 1
        end=$((end + g))
        echo "$b $end"
    done
}

# config.json with this phase's backup, episodes and alpha. fern writes
# "backup" only when it is not bellman, last, and resume takes all three
# from the file.
set_phase() {
    awk -v b="$2" -v e="$3" -v a="$4" '
        /"backup":/ { next }
        { sub(/"episodes": [0-9]+,/, "\"episodes\": " e ",")
          sub(/"alpha": .*,$/, "\"alpha\": " a ",")
          line[n++] = $0 }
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
        }' "$1/config.json" > "$1/config.tmp"
    mv "$1/config.tmp" "$1/config.json"
}

# Check the stages before anything runs.
for s in $STAGES; do
    IFS=: read -r name rules spec salpha <<EOF
$s
EOF
    case ${salpha:-$ALPHA} in '' | *[!0-9.]* | *.*.*) say "bad alpha in $s"; exit 2 ;; esac
    case $name in '' | *[!a-z0-9-]*) say "bad stage name in $s"; exit 2 ;; esac
    rules_settings "$rules" > /dev/null || { say "bad rules in $s"; exit 2; }
    phases "$spec" > /dev/null ||
        { say "bad phases in $s: backup/games, the games multiples of $EVERY"; exit 2; }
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
    IFS=: read -r name rules spec salpha <<EOF
$s
EOF
    R=$D/$name
    [ -f "$D/$name.alpha" ] || echo "${salpha:-$ALPHA}" > "$D/$name.alpha"
    [ -f "$D/$name.halvings" ] || echo 0 > "$D/$name.halvings"
    phases "$spec" > "$D/phases.tmp"
    while read -r backup games; do
        if [ -f "$R/$games.net" ]; then
            say "$name: $backup to $games games: done"
            continue
        fi
        while :; do
        alpha=$(cat "$D/$name.alpha")
        if [ -f "$R/config.json" ]; then
            say "$name: $backup to $games games at alpha $alpha: resuming"
            set_phase "$R" "$backup" "$games" "$alpha"
            printf 'set threads %s\nresume %s\n' "$THREADS" "$R" > "$D/next.tmp"
        else
            # A stage with no config.json never started: start it afresh.
            rm -rf "$R"
            say "$name: $rules, $backup to $games games at alpha $alpha"
            {
                if [ -n "$from" ]; then
                    echo "load weights $from"
                else
                    echo "set hidden $HIDDEN"
                    echo "set activation $ACTIVATION"
                    echo "set encoding $ENCODING"
                fi
                rules_settings "$rules"
                echo "set alpha $alpha"
                echo "set backup $backup"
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
        "$FERN" "$D/next.tmp" >> "$D/train.log" 2>&1 < /dev/null || status=$?
        kill "$ticker" 2>/dev/null || :
        wait "$ticker" 2>/dev/null || :
        # Diverged: back to the last checkpoint, which train wrote before
        # the first game too, at half the alpha.
        if [ "$status" -ne 0 ] && tail -n 5 "$D/train.log" | grep -q 'training diverged'; then
            h=$(cat "$D/$name.halvings")
            if [ "$h" -ge "$HALVINGS" ]; then
                sync_up
                say "$name: diverged at alpha $alpha after $h halvings; giving up"
                exit 1
            fi
            awk -v a="$alpha" 'BEGIN { printf "%g\n", a / 2 }' > "$D/$name.alpha"
            echo $((h + 1)) > "$D/$name.halvings"
            say "$name: diverged at alpha $alpha; going on from the last checkpoint at $(cat "$D/$name.alpha")"
            sync_up
            continue
        fi
        break
        done
        sync_up
        # A run already at its games says so and writes nothing: the
        # phase's last checkpoint was lost, but latest.net holds it. Keep it
        # under its name, so the next phase or stage can go on from it.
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
        say "$name: $backup to $games games: done"
    done < "$D/phases.tmp"
    # The loop ran in a subshell of the redirect in some shells, so the
    # stage's end is read again from its phases.
    from=$R/$(tail -n 1 "$D/phases.tmp" | cut -d' ' -f2).net
    i=$((i + 1))
done
stamp > "$D/done"
sync_up
say "done"
