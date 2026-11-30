#!/bin/sh
# Launches a curriculum of fern runs as a SkyPilot managed job:
#
#   tools/sky/stages-launch.sh jobs/sky/money128.sh
#
# The file is sh that sets EXP, RUN, STAGES and SEED, and may set FROM,
# HIDDEN, ACTIVATION, ENCODING, ALPHA, THREADS, EVERY and INSTANCE, an
# instance type other than stages.yaml's;
# tools/sky/stages.sh says what they mean. FROM, if set, must be in
# s3://fern-runs already. A curriculum already done in the
# bucket is skipped by stages.sh itself, so launching again is safe.
#
# Runs from the worktree's top level, with the worktree clean and its
# commit recorded in the run, so that what trained can be found again.
set -eu
[ $# -eq 1 ] || { echo "usage: tools/sky/stages-launch.sh <experiment>" >&2; exit 2; }
exp_file=$1
[ -f "$exp_file" ] || { echo "$exp_file: no such file" >&2; exit 1; }

PATH=$HOME/.skypilot_env/bin:$PATH
command -v sky > /dev/null || { echo "sky is not installed" >&2; exit 1; }
[ -z "$(git status --porcelain)" ] ||
    { echo "commit first: the run records the commit it trained" >&2; exit 1; }
COMMIT=$(git rev-parse --short HEAD)

ALPHA=0.003 THREADS=4 EVERY=50000 FROM= INSTANCE=
HIDDEN=128 ACTIVATION=relu ENCODING=tesauro
. "./$exp_file"
: "${EXP:?the experiment sets EXP}" "${RUN:?the experiment sets RUN}"
: "${STAGES:?the experiment sets STAGES}" "${SEED:?the experiment sets SEED}"
if [ -n "$FROM" ]; then
    aws s3 ls "s3://fern-runs/$FROM" > /dev/null ||
        { echo "s3://fern-runs/$FROM: not in the bucket" >&2; exit 1; }
fi

echo "launching $EXP/$RUN: from ${FROM:-a new net $HIDDEN $ACTIVATION $ENCODING}, $STAGES"
sky jobs launch -y -d -n "fern-$EXP-$RUN" tools/sky/stages.yaml \
    ${INSTANCE:+--instance-type "$INSTANCE"} \
    --config jobs.bucket=s3://fern-runs/sky-tmp \
    --env EXP="$EXP" --env RUN="$RUN" --env FROM="$FROM" \
    --env HIDDEN="$HIDDEN" --env ACTIVATION="$ACTIVATION" \
    --env ENCODING="$ENCODING" \
    --env STAGES="$STAGES" --env SEED="$SEED" --env ALPHA="$ALPHA" \
    --env THREADS="$THREADS" --env EVERY="$EVERY" --env COMMIT="$COMMIT" \
    --env HALVINGS="${HALVINGS:-3}" \
    < /dev/null
