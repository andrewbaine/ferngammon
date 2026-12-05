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
# those. BEAROFF_TRAINING is by arm, the name without its -s<k>: a list of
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
# Runs from the worktree's top level, with the worktree clean and its
# commit recorded in each run, so that what trained can be found again.
# SkyPilot uploads the worktree through fern-runs/sky-tmp rather than
# making a bucket per job.
set -eu
[ $# -ge 1 ] || { echo "usage: tools/sky/launch.sh <experiment> [run ...]" >&2; exit 2; }
exp_file=$1
shift
[ -f "$exp_file" ] || { echo "$exp_file: no such file" >&2; exit 1; }

PATH=$HOME/.skypilot_env/bin:$PATH
command -v sky > /dev/null || { echo "sky is not installed" >&2; exit 1; }
[ -z "$(git status --porcelain)" ] ||
    { echo "commit first: the runs record the commit they trained" >&2; exit 1; }
COMMIT=$(git rev-parse --short HEAD)

HIDDEN=256,256 ALPHA=0.003 THREADS=4 ENCODING=tesauro FROM= RULES= BEAROFF=
BEAROFF_TRAINING= SPOT=yes ARM_HIDDEN= ARM_FROM= ARM_GROW= ARM_ALPHA= EVERY=10000
ARM_TRAINING= ARM_YAML= ARM_EPISODES= EPISODES=1000000000 ARM_HALVINGS= ARM_THREADS= ARM_EVERY= ARM_RULES= ARM_FROM_NET=
. "./$exp_file"
: "${EXP:?the experiment sets EXP}" "${RUNS:?the experiment sets RUNS}"

echo "$RUNS" | while read -r name seed phases; do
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
    from_run=${from_arm:+$EXP/$from_arm-s${name##*-s}}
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
    echo "launching $EXP/$name: seed $seed, $phases, $hidden at alpha $alpha${from_run:+ from $from_run}${grow:+ by $grow}${training:+, $training}, on $yaml${BEAROFF:+, bearoff $how}"
    spot=--use-spot
    [ "$SPOT" != no ] || spot=--no-use-spot
    sky jobs launch -y -d -n "fern-$EXP-$name" "$yaml" $spot \
        --config jobs.bucket=s3://fern-runs/sky-tmp \
        --env EXP="$EXP" --env RUN="$name" --env SEED="$seed" \
        --env PHASES="$phases" --env HIDDEN="$hidden" --env ALPHA="$alpha" \
        --env THREADS="$threads" --env ENCODING="$ENCODING" \
        --env FROM="$from_net" --env RULES="$rules" \
        --env FROM_RUN="$from_run" --env GROW="$grow" --env EVERY="$every" \
        --env HALVINGS="$halvings" \
        --env TRAINING="$training" --env EPISODES="$episodes" \
        --env BEAROFF="$([ "$how" = off ] || echo "$BEAROFF")" \
        --env BEAROFF_TRAINING="$how" \
        --env COMMIT="$COMMIT" < /dev/null
done
