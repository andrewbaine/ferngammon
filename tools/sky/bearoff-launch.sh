#!/bin/sh
# Launches bearoff database builds as SkyPilot managed jobs, one per rules:
#
#   tools/sky/bearoff-launch.sh <C> <P> [rules ...]
#
# rules are dmp, cubeless, cubeful and jacoby, all four by default. Each
# database lands in s3://fern-runs/bearoff/<rules>-<C>-<P>.db with its log;
# one already done is skipped, so launching again is safe. Copy one down
# with
#
#   aws s3 cp s3://fern-runs/bearoff/<rules>-<C>-<P>.db ../runs/bearoff/
#
# INSTANCE names another instance type than bearoff.yaml's r7i.12xlarge.
# Runs from the worktree's top level, with the worktree clean: SkyPilot
# uploads it, and each database records the commit it was built at.
set -eu
[ $# -ge 2 ] || {
    echo "usage: tools/sky/bearoff-launch.sh <C> <P> [rules ...]" >&2
    exit 2
}
c=$1 p=$2
shift 2
[ $# -gt 0 ] || set -- dmp cubeless cubeful jacoby
for r in "$@"; do
    case $r in dmp | cubeless | cubeful | jacoby) ;;
    *) echo "$r: rules are dmp, cubeless, cubeful or jacoby" >&2; exit 2 ;;
    esac
done

PATH=$HOME/.skypilot_env/bin:$PATH
command -v sky > /dev/null || { echo "sky is not installed" >&2; exit 1; }
[ -z "$(git status --porcelain)" ] ||
    { echo "commit first: each database records the commit it was built at" >&2; exit 1; }
COMMIT=$(git rev-parse --short HEAD)

for r in "$@"; do
    echo "launching $r-$c-$p"
    sky jobs launch -y -d -n "fern-bearoff-$r-$c-$p" tools/sky/bearoff.yaml \
        ${INSTANCE:+--instance-type "$INSTANCE"} \
        --config jobs.bucket=s3://fern-runs/sky-tmp \
        --env RULES="$r" --env C="$c" --env P="$p" --env COMMIT="$COMMIT" \
        < /dev/null
done
