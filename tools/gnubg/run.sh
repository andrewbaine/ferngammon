#!/bin/sh
# gnubg's choices on a fern benchmark, at one depth, by shards run side by
# side, for tools/gnubg/score.py to score.
#
#   tools/gnubg/run.sh [-j shards] [-i image | -g gnubg] <bench> <plies> <out>
#   tools/gnubg/run.sh ../runs/bench-ref/cubeful.bm 0 ../runs/bench-ref/gnubg-0.txt
#
# Shards default to the machine's processors. gnubg runs in a docker image,
# andrewbaine/gnubg unless -i names another, or with -g as the program given,
# for a machine without docker. The kept scores are the image's, gnubg
# 1.07.001; 1.08 has other nets and makes other choices, so a local gnubg is
# used only when asked for, and its version is told on stderr. A whole
# benchmark takes about 15 s at 0-ply and 40 s at 2-ply on 14 shards of an
# M-series Mac. A shard that fails stops it, with the shard's log on stderr.
set -eu

shards=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
image=
gnubg=
while getopts j:i:g: opt; do
    case $opt in
    j) shards=$OPTARG ;;
    i) image=$OPTARG ;;
    g) gnubg=$OPTARG ;;
    *) exit 2 ;;
    esac
done
shift $((OPTIND - 1))
if [ $# -ne 3 ] || { [ -n "$image" ] && [ -n "$gnubg" ]; }; then
    echo "usage: run.sh [-j shards] [-i image | -g gnubg] <bench> <plies> <out>" >&2
    exit 2
fi
bench=$1 plies=$2 out=$3
[ -f "$bench" ] || { echo "run.sh: no benchmark $bench" >&2; exit 1; }
if [ -n "$gnubg" ]; then
    command -v "$gnubg" > /dev/null ||
        { echo "run.sh: no program $gnubg" >&2; exit 1; }
    echo "run.sh: $("$gnubg" --version < /dev/null | head -n 1)" >&2
elif ! command -v docker > /dev/null; then
    echo "run.sh: no docker; -g gnubg runs a local gnubg, whose choices" \
        "compare only with those of its own version" >&2
    exit 1
fi

here=$(cd "$(dirname "$0")" && pwd)
benchdir=$(cd "$(dirname "$bench")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# One shard, in the image or by the local program.
choose() {
    if [ -n "$gnubg" ]; then
        BENCH="$benchdir/$(basename "$bench")" OUT="$tmp/$1.txt" \
            PLIES="$plies" SHARD=$1 NSHARDS="$shards" \
            "$gnubg" -t -q -r -p "$here/choose.py" < /dev/null
    else
        docker run --rm \
            -v "$benchdir:/bench:ro" -v "$here:/tools:ro" -v "$tmp:/out" \
            -e BENCH="/bench/$(basename "$bench")" -e OUT="/out/$1.txt" \
            -e PLIES="$plies" -e SHARD="$1" -e NSHARDS="$shards" \
            --entrypoint /usr/games/gnubg "${image:-andrewbaine/gnubg}" \
            -t -q -r -p /tools/choose.py
    fi
}

s=0
pids=
while [ $s -lt "$shards" ]; do
    choose $s > "$tmp/$s.log" 2>&1 &
    pids="$pids $!"
    s=$((s + 1))
done
failed=0
for p in $pids; do
    wait "$p" || failed=1
done
s=0
while [ $s -lt "$shards" ]; do
    if [ $failed -ne 0 ] || grep -q Traceback "$tmp/$s.log"; then
        echo "run.sh: shard $s failed:" >&2
        cat "$tmp/$s.log" >&2
        exit 1
    fi
    s=$((s + 1))
done
cat "$tmp"/*.txt | sort -n > "$out.tmp"
mv "$out.tmp" "$out"
