#!/bin/sh
# gnubg's choices on a fern benchmark, at one depth, by shards run side by
# side in the gnubg image, for tools/gnubg/score.py to score.
#
#   tools/gnubg/run.sh [-j shards] [-i image] <bench> <plies> <out>
#   tools/gnubg/run.sh ../runs/bench-ref/cubeful.bm 0 ../runs/bench-ref/gnubg-0.txt
#
# Shards default to the machine's processors; the image to
# andrewbaine/gnubg, which needs docker. A whole benchmark takes about 15 s
# at 0-ply and 40 s at 2-ply on 14 shards of an M-series Mac. A shard that
# fails stops it, with the shard's log on stderr.
set -eu

shards=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
image=andrewbaine/gnubg
while getopts j:i: opt; do
    case $opt in
    j) shards=$OPTARG ;;
    i) image=$OPTARG ;;
    *) exit 2 ;;
    esac
done
shift $((OPTIND - 1))
if [ $# -ne 3 ]; then
    echo "usage: run.sh [-j shards] [-i image] <bench> <plies> <out>" >&2
    exit 2
fi
bench=$1 plies=$2 out=$3
[ -f "$bench" ] || { echo "run.sh: no benchmark $bench" >&2; exit 1; }

here=$(cd "$(dirname "$0")" && pwd)
benchdir=$(cd "$(dirname "$bench")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

s=0
pids=
while [ $s -lt "$shards" ]; do
    docker run --rm \
        -v "$benchdir:/bench:ro" -v "$here:/tools:ro" -v "$tmp:/out" \
        -e BENCH="/bench/$(basename "$bench")" -e OUT=/out/$s.txt \
        -e PLIES="$plies" -e SHARD=$s -e NSHARDS="$shards" \
        --entrypoint /usr/games/gnubg "$image" -t -q -r -p /tools/choose.py \
        > "$tmp/$s.log" 2>&1 &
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
