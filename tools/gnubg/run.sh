#!/bin/sh
# gnubg's choices on a fern benchmark, at one depth, by shards run side by
# side, for tools/gnubg/score.py to score.
#
#   tools/gnubg/run.sh [-j shards] [-i image | -g gnubg] <bench> <plies> <out>
#   tools/gnubg/run.sh ../runs/bench-ref/cubeful.bm 0 ../runs/bench-ref/gnubg-0.txt
#
# Shards default to the machine's processors. The kept scores are all of
# gnubg 1.08.003: another version has other nets and makes other choices. So
# the gnubg on the PATH is run only if it is that version. -g names another
# program, and -i a docker image with gnubg in /usr/games; these may be of
# any version, which is told on stderr. A whole benchmark takes about 3 s at
# 0 and 1-ply and 30 to 80 s at 2-ply on 16 shards of an x86 sandbox. A
# shard that fails stops it, with the shard's log on stderr.
set -eu

standard=1.08.003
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
if [ -n "$image" ]; then
    command -v docker > /dev/null || { echo "run.sh: no docker" >&2; exit 1; }
    version=$(docker run --rm --entrypoint /usr/games/gnubg "$image" \
        --version < /dev/null | head -n 1)
else
    command -v "${gnubg:-gnubg}" > /dev/null ||
        { echo "run.sh: no program ${gnubg:-gnubg}" >&2; exit 1; }
    version=$("${gnubg:-gnubg}" --version < /dev/null | head -n 1)
fi
echo "run.sh: $version" >&2
case "$version " in
*" $standard "*) ;;
*)
    echo "run.sh: the kept scores are gnubg $standard's, and this one's" \
        "compare only with its own version's" >&2
    [ -n "$image$gnubg" ] || exit 1
    ;;
esac
gnubg=${gnubg:-gnubg}

here=$(cd "$(dirname "$0")" && pwd)
benchdir=$(cd "$(dirname "$bench")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# One shard, in the image or by the local program.
choose() {
    if [ -z "$image" ]; then
        BENCH="$benchdir/$(basename "$bench")" OUT="$tmp/$1.txt" \
            PLIES="$plies" SHARD=$1 NSHARDS="$shards" \
            "$gnubg" -t -q -r -p "$here/choose.py" < /dev/null
    else
        docker run --rm \
            -v "$benchdir:/bench:ro" -v "$here:/tools:ro" -v "$tmp:/out" \
            -e BENCH="/bench/$(basename "$bench")" -e OUT="/out/$1.txt" \
            -e PLIES="$plies" -e SHARD="$1" -e NSHARDS="$shards" \
            --entrypoint /usr/games/gnubg "$image" \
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
