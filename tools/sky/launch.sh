#!/bin/sh
# Launches an experiment's runs as SkyPilot managed jobs, one per run: each
# run of the experiment file, with the file's shared settings.
#
#   tools/sky/launch.sh jobs/sky/schedule256.sh [run ...]
#
# The file is sh that sets EXP, the shared settings (HIDDEN, ALPHA, THREADS,
# ENCODING, FROM, RULES, BEAROFF), and RUNS, one "name seed phases" per
# line. SPOT=no runs them on on-demand VMs, for when spot capacity is too
# scarce to make progress; the default is spot. CUBE_PLY is by arm, as BEAROFF_TRAINING is: a list of "arm:ply", as
# "cube0:0", and an arm not in it takes fern's default. Naming runs launches only those. BEAROFF_TRAINING is by arm, the
# name without its -s<k>: a list of "arm:how", as "off:off stop:stop", and
# an arm not in it trains off, without the database, exactly as before. A run already done in the bucket is skipped by
# arm.sh itself, so launching again is safe.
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
BEAROFF_TRAINING= CUBE_PLY= SPOT=yes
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
    ply=
    for t in $CUBE_PLY; do
        if [ "${t%%:*}" = "$arm" ]; then ply=${t#*:}; fi
    done
    echo "launching $EXP/$name: seed $seed, $phases${BEAROFF:+, bearoff $how}${ply:+, cube ply $ply}"
    spot=--use-spot
    [ "$SPOT" != no ] || spot=--no-use-spot
    sky jobs launch -y -d -n "fern-$EXP-$name" tools/sky/arm.yaml $spot \
        --config jobs.bucket=s3://fern-runs/sky-tmp \
        --env EXP="$EXP" --env RUN="$name" --env SEED="$seed" \
        --env PHASES="$phases" --env HIDDEN="$HIDDEN" --env ALPHA="$ALPHA" \
        --env THREADS="$THREADS" --env ENCODING="$ENCODING" \
        --env FROM="$FROM" --env RULES="$RULES" \
        --env BEAROFF="$([ "$how" = off ] || echo "$BEAROFF")" \
        --env BEAROFF_TRAINING="$how" --env CUBE_PLY="$ply" \
        --env COMMIT="$COMMIT" < /dev/null
done
