#!/bin/sh
# Benchmark PureTD's wide money and prob5 nets. Run from the worktree root.
# After the sample finishes, time one shard before launching the other seven:
#   sh jobs/sky/puretd-5lw-bench.sh sample jacoby
#   sh jobs/sky/puretd-5lw-bench.sh rollout jacoby 0
#   sh jobs/sky/puretd-5lw-bench.sh rollout jacoby 1 2 3 4 5 6 7
# Repeat with cubeless. The pilot shard is part of the final benchmark.
set -eu
usage() {
    echo 'usage: puretd-5lw-bench.sh sample|rollout jacoby|cubeless [shard ...]' >&2
    exit 2
}
[ "$#" -ge 2 ] || usage
stage=$1 rules=$2
shift 2
case $stage in
sample) [ "$#" -eq 0 ] || usage ;;
rollout) for shard do case $shard in [0-7]) ;; *) usage ;; esac; done ;;
*) usage ;;
esac
case $rules in
jacoby) net=cubeful-5lw seed=3810 ;;
cubeless) net=prob5-5lw seed=3830 ;;
*) usage ;;
esac
run=puretd-5lw-$rules
net=../runs/puretd/$net.bin
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
case $rules in
jacoby) printf 'set cube use on\nset jacoby on\n' ;;
cubeless) printf 'set cube use off\nset gammons on\n' ;;
esac > "$tmp/settings"
if [ "$stage" = sample ]; then
    printf 'set seed %s\nset sample ply 2\nset sample decisions 2000\n' \
        "$seed" >> "$tmp/settings"
    sh tools/sky/sample-launch.sh "$run" "$net" "$tmp/settings"
else
    for file in sample.bm sample.bm.games; do
        aws s3 cp "s3://fern-runs/samples/$run/$file" "$tmp/$file" --only-show-errors
    done
    printf 'set seed %s\nset rollout games 1296\nset rollout truncate off\nset rollout vr on\n' \
        "$((seed + 1))" >> "$tmp/settings"
    sh tools/sky/rollout-launch.sh "$run" "$net" "$tmp/sample.bm" "$tmp/settings" 8 "$@"
fi
