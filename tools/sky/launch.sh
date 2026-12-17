#!/bin/sh
# Launches an experiment's runs as SkyPilot managed jobs, one per run: each
# run of the experiment file, with the file's shared settings.
#
#   tools/sky/launch.sh jobs/sky/schedule256.sh [run ...]
#
# The file is sh that sets EXP, the shared settings (HIDDEN, ALPHA, THREADS,
# ENCODING, FROM, RULES, BEAROFF), and RUNS, one "name seed phases" per
# line. SPOT=no runs them on on-demand VMs, for when spot capacity is too
# scarce to make progress; the default is spot. Naming runs launches only
# those, and a name that is not in RUNS stops launch.sh before it launches
# any. BEAROFF_TRAINING is by arm, the name without its -s<k>: a list of
# "arm:how", as "off:off stop:stop", and an arm not in it trains off,
# without the database, exactly as before. A run already done in the
# bucket is skipped by arm.sh itself, so launching again is safe.
#
# Growing a net (README.md) takes three more lists by arm, each "arm:value
# ...": ARM_HIDDEN, the arm's widths if not HIDDEN; ARM_FROM, the arm whose
# run of the same seed this one goes on from (arm.sh's FROM_RUN), counting
# its hours; and ARM_GROW, the commands that grow its net first (arm.sh's
# GROW). EVERY sets checkpoint-every. ARM_ALPHA gives an arm its own
# alpha if not ALPHA.
#
# ARM_TRAINING gives an arm fern settings, as arm.sh's TRAINING, such as
# set=gpu=learn+set=optimizer=adam; ARM_YAML gives it another job file,
# as tools/sky/arm-gpu.yaml for a GPU VM; ARM_EPISODES the games it trains
# to, arm.sh's EPISODES, which an arm with a schedule needs; all three
# "arm:value ...". EPISODES sets it for every arm. ARM_HALVINGS gives an
# arm its own HALVINGS: 0 for a pilot of rates, where a rate that
# diverges is the answer, not a run to rescue. ARM_THREADS gives an arm
# its own THREADS, as 16 on a GPU VM beside 8 on a c7i.2xlarge, and
# ARM_EVERY its own EVERY, for arms that play games at different speeds.
# ARM_RULES and ARM_FROM_NET give an arm its own RULES and FROM, a net in
# the bucket, for an experiment whose arms train different rules.
#
# A run's name says the shape it trains: launch.sh names the run of an
# experiment's "<arm>-s<k>" as <arm>-<code>-s<k>, in the bucket and as a
# job, where the code is one hex digit a hidden layer, its width's log 2:
# 77 is 128,128, 99 512,512, 9988 512,512,256,256 and AA 1024,1024. A
# width that is not a power of 2 is written w and the widths by x, as
# w208x176. The shape is the arm's HIDDEN, after any GROW, and arm.sh
# stops a run whose net is not of it, so a name cannot misstate it. Name
# the arm without its code in the experiment, in ARM_ lists and on this
# command line; score-hours.sh and contrast.sh take it with its code, as
# gadam-99. Runs launched before 2026-12-05 have no code. DRY=1 prints
# what would be launched, and launches nothing.
#
# An arm given an id by ARM_ID ("arm:id ...") is named instead for what it
# is: <rules>-<id>-<parent>-<op><shape>-<backup>-s<k>, as
# cbf-dkpbla-qocrihs1-d999-x-s1 (tools/sky/names.sh says each part).
# ARM_PARENT gives its parent, an id and seed or root, and ARM_FROM_NET
# the parent's net; GROW is at most one deepen, after the last hidden
# layer (deepen=2, or deepen=2=256 for a narrower one), or one widen. The id's row in jobs/runs.tsv must be there and
# agree with the name, the rules and the shape, and its parent's too, or
# nothing is launched.
#
# A run whose sky jobs launch fails does not stop the others: the failed
# runs are named at the end, with the command that launches them again,
# and launch.sh exits 1. It does not retry them itself: sky can lose its
# connection after the server has taken the job, and a second job beside a
# live one would train the same run. Look in sky jobs queue first.
#
# Runs from the worktree's top level, with the worktree clean and its
# commit recorded in each run, so that what trained can be found again.
# SkyPilot uploads the worktree through fern-runs/sky-tmp rather than
# making a bucket per job.
set -eu
[ $# -ge 1 ] || { echo "usage: tools/sky/launch.sh <experiment> [run ...]" >&2; exit 2; }
exp_file=$1
shift
[ -f "$exp_file" ] || { echo "$exp_file: no such file" >&2; exit 1; }

command -v sky > /dev/null || { echo "sky is not on PATH" >&2; exit 1; }
[ -n "${DRY:-}" ] || [ -z "$(git status --porcelain)" ] ||
    { echo "commit first: the runs record the commit they trained" >&2; exit 1; }
COMMIT=$(git rev-parse --short HEAD 2> /dev/null || echo none)

. tools/sky/names.sh
REGISTRY=jobs/runs.tsv

# The field (2 exp, 3 stem, 4 rules, 5 hidden, 6 parent) of an id's row.
registry() {
    awk -F '\t' -v id="$1" -v f="$2" '$1 == id { print $f }' "$REGISTRY"
}
dup=$(grep -v '^#' "$REGISTRY" | cut -f1 | sort | uniq -d)
[ -z "$dup" ] || { echo "$REGISTRY: ids used twice: $dup" >&2; exit 1; }

HIDDEN=256,256 ALPHA=0.003 THREADS=4 ENCODING=tesauro FROM= RULES= BEAROFF=
BEAROFF_TRAINING= SPOT=yes ARM_HIDDEN= ARM_FROM= ARM_GROW= ARM_ALPHA= EVERY=10000
ARM_TRAINING= ARM_YAML= ARM_EPISODES= EPISODES=1000000000 ARM_HALVINGS= ARM_THREADS= ARM_EVERY= ARM_RULES= ARM_FROM_NET= ARM_ID= ARM_PARENT=
. "./$exp_file"
: "${EXP:?the experiment sets EXP}" "${RUNS:?the experiment sets RUNS}"
# A name that is not a run of the experiment would otherwise be passed over
# in silence, and the run it was meant for with it.
names=$(echo "$RUNS" | awk 'NF { print $1 }')
unknown=false
for r in "$@"; do
    if ! printf '%s\n' "$names" | grep -Fqx -e "$r"; then
        echo "$exp_file has no run '$r'" >&2
        unknown=true
    fi
done
if $unknown; then
    {
        echo "its runs, named without a shape code or id:"
        printf '%s\n' "$names" | sed 's/^/    /'
        echo "nothing launched"
    } >&2
    exit 1
fi
# Every run is named and checked before any is launched, so that a bad
# row stops them all rather than half of them.
if [ -z "${DRY:-}" ]; then
    DRY=1 sh "$0" "$exp_file" "$@" > /dev/null ||
        { echo "nothing launched" >&2; exit 1; }
    . tools/sky/api.sh
    sky_api_home
fi

failed= again=
echo "$RUNS" | { while read -r name seed phases; do
    [ -n "$name" ] || continue
    if [ $# -gt 0 ]; then
        want=false
        for r in "$@"; do [ "$r" = "$name" ] && want=true; done
        $want || continue
    fi
    arm=${name%-s*}
    how=off
    for t in $BEAROFF_TRAINING; do
        if [ "${t%%:*}" = "$arm" ]; then how=${t#*:}; fi
    done
    # The value of the arm in a list "arm:value ...", or $2.
    by_arm() {
        v=$2
        for t in $1; do
            if [ "${t%%:*}" = "$arm" ]; then v=${t#*:}; fi
        done
        echo "$v"
    }
    hidden=$(by_arm "$ARM_HIDDEN" "$HIDDEN")
    from_arm=$(by_arm "$ARM_FROM" "")
    # The run, and the one it goes on from, by their names with codes.
    run=$arm-$(width_code "$hidden")-s${name##*-s}
    from_run=
    if [ -n "$from_arm" ]; then
        this=$arm
        arm=$from_arm
        from_run=$EXP/$from_arm-$(width_code "$(by_arm "$ARM_HIDDEN" "$HIDDEN")")-s${name##*-s}
        arm=$this
    fi
    grow=$(by_arm "$ARM_GROW" "")
    alpha=$(by_arm "$ARM_ALPHA" "$ALPHA")
    training=$(by_arm "$ARM_TRAINING" "")
    yaml=$(by_arm "$ARM_YAML" tools/sky/arm.yaml)
    episodes=$(by_arm "$ARM_EPISODES" "$EPISODES")
    halvings=$(by_arm "$ARM_HALVINGS" "${HALVINGS:-3}")
    threads=$(by_arm "$ARM_THREADS" "$THREADS")
    every=$(by_arm "$ARM_EVERY" "$EVERY")
    rules=$(by_arm "$ARM_RULES" "$RULES")
    from_net=$(by_arm "$ARM_FROM_NET" "$FROM")
    id=$(by_arm "$ARM_ID" "")
    if [ -n "$id" ]; then
        fail() { echo "$EXP/$name: $*" >&2; exit 1; }
        parent=$(by_arm "$ARM_PARENT" "")
        [ -n "$parent" ] || fail "ARM_PARENT gives no parent"
        [ -z "$from_arm" ] || fail "an arm with an id starts from ARM_FROM_NET"
        rc=$(rules_code "$rules") || fail "no code for rules $rules"
        op=$(op_code "$parent" "$grow") ||
            fail "GROW $grow: one deepen or one widen, and none from root"
        ply=$(echo "$training" | tr '+' '\n' |
              sed -n 's/^set=train=ply=\([0-9]*\)$/\1/p' | tail -n 1)
        bc=$(backup_code "$phases" "${ply:-0}") ||
            fail "no code for phases $phases"
        stem=$rc-$id-$parent-$op$(width_code "$hidden")-$bc
        run=$stem-s${name##*-s}
        [ "$(registry "$id" 3)" = "$stem" ] ||
            fail "$REGISTRY: $id's stem is not $stem"
        [ "$(registry "$id" 2)" = "$EXP" ] || fail "$REGISTRY: $id is not of $EXP"
        [ "$(registry "$id" 4)" = "$rc" ] || fail "$REGISTRY: $id is not $rc"
        [ "$(registry "$id" 5)" = "$hidden" ] || fail "$REGISTRY: $id is not $hidden"
        [ "$(registry "$id" 6)" = "$parent" ] ||
            fail "$REGISTRY: $id's parent is not $parent"
        if [ "$parent" != root ]; then
            pid=${parent%s*}
            ph=$(registry "$pid" 5)
            [ -n "$ph" ] || fail "$REGISTRY: no parent $pid"
            [ -n "$from_net" ] || fail "ARM_FROM_NET gives no net of $parent"
            case $from_net in
            "$(registry "$pid" 2)/$(registry "$pid" 3)-s${parent##*s}/"*) ;;
            *) fail "$from_net is not a net of $parent" ;;
            esac
            nl=$(echo "$ph" | tr ',' ' ' | wc -w | tr -d ' ')
            case $op in
            d) case $grow in
               "deepen=$nl" | "deepen=$nl="[1-9]*) ;;
               *) fail "d deepens after the last hidden layer: deepen=$nl" ;;
               esac ;;
            c) [ "$hidden" = "$ph" ] || fail "c keeps $parent's shape, $ph" ;;
            esac
        fi
    fi
    echo "launching $EXP/$run: seed $seed, $phases, $hidden at alpha $alpha${from_run:+ from $from_run}${grow:+ by $grow}${training:+, $training}, on $yaml${BEAROFF:+, bearoff $how}"
    [ -z "${DRY:-}" ] || continue
    spot=--use-spot
    [ "$SPOT" != no ] || spot=--no-use-spot
    sky jobs launch -y -d -n "fern-$EXP-$run" "$yaml" $spot \
        --config jobs.bucket=s3://fern-runs/sky-tmp \
        --env EXP="$EXP" --env RUN="$run" --env SEED="$seed" \
        --env PHASES="$phases" --env HIDDEN="$hidden" --env ALPHA="$alpha" \
        --env THREADS="$threads" --env ENCODING="$ENCODING" \
        --env FROM="$from_net" --env RULES="$rules" \
        --env FROM_RUN="$from_run" --env GROW="$grow" --env EVERY="$every" \
        --env HALVINGS="$halvings" \
        --env TRAINING="$training" --env EPISODES="$episodes" \
        --env BEAROFF="$([ "$how" = off ] || echo "$BEAROFF")" \
        --env BEAROFF_TRAINING="$how" \
        --env COMMIT="$COMMIT" < /dev/null || {
        # set -e is off in this loop, for the || after it.
        echo "$EXP/$run: sky jobs launch failed" >&2
        failed="$failed $EXP/$run"
        again="$again $name"
    }
done
[ -z "$failed" ] || {
    {
        echo "sky jobs launch failed for:"
        printf '    %s\n' $failed
        echo "launch again those that sky jobs queue does not show:"
        echo "    tools/sky/launch.sh $exp_file$again"
    } >&2
    exit 1
}; } || exit 1
