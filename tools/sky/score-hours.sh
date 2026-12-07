#!/bin/sh
# Scores an experiment's runs on a benchmark at equal training hours: the
# rule for comparing runs (AGENTS.md), by the loss at score ply 0.
#
#   tools/sky/score-hours.sh [-s step] [-b control] [-k n] <exp> <bench> [arm ...]
#   tools/sky/score-hours.sh -b s256x2 grow256 ../runs/bench-ref/cubeful.bm
#
# The runs are synced from s3://fern-runs/<exp> into ../runs/<exp> first.
# Hours are training hours from each run's timeline.tsv, which counts a run
# that went on from another (tools/sky/arm.sh, FROM_RUN) from the start of
# that one. Runs are <arm>-s<k>; naming arms scores only those. An arm with
# an id (tools/sky/names.sh) may be named by its id alone.
#
# Two tables:
#
#   trajectory  every <step> hours (default 1), each run's checkpoint
#               nearest below that time: its loss on the whole benchmark
#   verdict     with -b, at the last hour every run reached: each arm's
#               newest net there less the control's of the same seed, by
#               the paired score (negative is better than the control),
#               then each arm's mean difference over seeds. With -k n,
#               each seed's difference is the mean over the n newest
#               checkpoints there, paired newest with newest: one
#               checkpoint's score moves by as much as the arms differ
set -eu

step=1
control=
k=1
while getopts s:b:k: opt; do
    case $opt in
    s) step=$OPTARG ;;
    b) control=$OPTARG ;;
    k) k=$OPTARG ;;
    *) exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -ge 2 ] || { echo "usage: tools/sky/score-hours.sh [-s step] [-b control] <exp> <bench> [arm ...]" >&2; exit 2; }
exp=$1
bench=$2
shift 2
FERN=${FERN:-./build/fern}
local=../runs/$exp
[ -x "$FERN" ] || { echo "$FERN: not built" >&2; exit 1; }
[ -f "$bench" ] || { echo "$bench: no such file" >&2; exit 1; }
mkdir -p "$local"
aws s3 sync "s3://fern-runs/$exp/" "$local/" --exact-timestamps --only-show-errors
# The sync once left timelines hours old while the bucket had new ones,
# and scored stale nets as current. The timelines say which hours are
# scored, so fetch them outright, and refuse any checkpoint they name that
# did not arrive. A run whose local timeline still ends elsewhere than the
# bucket's stops the script: a stale run must never be scored.
for r in $(cd "$local" && ls -d *-s* 2>/dev/null); do
    aws s3 ls "s3://fern-runs/$exp/$r/timeline.tsv" > /dev/null 2>&1 || continue
    aws s3 cp "s3://fern-runs/$exp/$r/timeline.tsv" "$local/$r/timeline.tsv" \
        --only-show-errors ||
        { echo "$r: cannot fetch its timeline" >&2; exit 1; }
    want=$(aws s3 cp "s3://fern-runs/$exp/$r/timeline.tsv" - | tail -n 1)
    [ "$(tail -n 1 "$local/$r/timeline.tsv")" = "$want" ] ||
        { echo "$r: local timeline is stale against the bucket" >&2; exit 1; }
    for g in $(awk -F '\t' 'NR > 1 { print $2 }' "$local/$r/timeline.tsv"); do
        [ -f "$local/$r/run/$g.net" ] && continue
        aws s3 cp "s3://fern-runs/$exp/$r/run/$g.net" "$local/$r/run/$g.net" \
            --only-show-errors ||
            { echo "$r: checkpoint $g.net is in its timeline but not the bucket" >&2; exit 1; }
    done
done

# The id of a run named as tools/sky/names.sh says, or nothing.
arm_id() {
    echo "$1" | sed -n 's/^\(dmp\|cbl\|cbf\|jac\)-\([a-z]\{6\}\)-.*/\2/p'
}
runs=$(cd "$local" && for r in *-s*; do
    [ -f "$r/timeline.tsv" ] && [ "$(wc -l < "$r/timeline.tsv")" -gt 1 ] || continue
    if [ $# -gt 0 ]; then
        for a in "$@" $control; do
            [ "${r%-s*}" = "$a" ] || [ "$(arm_id "$r")" = "$a" ] && echo "$r"
        done
    else
        echo "$r"
    fi
done | sort -u)
[ -n "$runs" ] || { echo "no runs with checkpoints in $local" >&2; exit 1; }
# A control named by its id is the stem of its runs.
if [ -n "$control" ]; then
    for r in $runs; do
        [ "$(arm_id "$r")" = "$control" ] && { control=${r%-s*}; break; }
    done
fi

trained() { tail -n 1 "$local/$1/timeline.tsv" | cut -f 1; }
# A run that is done and trained to its episodes before its hours ran out
# (tools/sky/arm.sh, EPISODES) holds its last net from then on: it is
# scored at every hour after, as the net it finished with.
finished() {
    [ -f "$local/$1/done" ] || return 1
    want=$(sed -n 's/.*"episodes": \([0-9]*\),.*/\1/p' "$local/$1/run/config.json")
    [ "$(tail -n 1 "$local/$1/timeline.tsv" | cut -f 2)" = "$want" ]
}
# The checkpoint of a run trained for at most <seconds>: its games.
at() {
    awk -F '\t' -v t="$2" 'NR > 1 && $1 + 0 <= t + 0 { g = $2 }
                           END { if (g != "") print g }' "$local/$1/timeline.tsv"
}
# The n newest checkpoints of a run trained for at most <seconds>, newest
# first.
newest_at() {
    awk -F '\t' -v t="$2" 'NR > 1 && $1 + 0 <= t + 0 { print $2 }' \
        "$local/$1/timeline.tsv" | tail -n "$3" | sort -rn
}
# The loss of a net on the whole benchmark at score ply 0.
loss() {
    printf 'load weights %s\nscore %s\n' "$1" "$bench" | "$FERN" 2>&1 |
        sed -n 's/.*ply 0: all .* loss \([0-9.]*\) .*/\1/p' | head -n 1
}

echo "== runs"
for r in $runs; do
    printf '%-14s %6.2f h %10s games\n' "$r" "$(echo "$(trained "$r") / 3600" | bc -l)" \
        "$(tail -n 1 "$local/$r/timeline.tsv" | cut -f 2)"
done

longest=$(for r in $runs; do trained "$r"; done | sort -n | tail -n 1)
marks=$(awk -v l="$longest" -v s="$step" 'BEGIN { for (h = s; h * 3600 <= l + 1e-9; h += s) printf "%g ", h }')
echo
echo "== trajectory: loss at score ply 0 on $bench, all decisions"
printf '%-6s' hours
for r in $runs; do printf ' %9s' "$r" | cut -c1-10 | tr -d '\n'; done
echo
for h in $marks; do
    printf '%-6s' "$h"
    for r in $runs; do
        g=$(at "$r" "$(echo "$h * 3600" | bc -l)")
        # A run that has not yet reached this hour, or has none there.
        if [ -z "$g" ] || { [ "$(trained "$r")" -lt "$(echo "$h * 3600 / 1" | bc)" ] &&
            ! finished "$r"; }; then
            printf ' %9s' -
            continue
        fi
        printf ' %9s' "$(loss "$local/$r/run/$g.net")"
    done
    echo
done

[ -n "$control" ] || exit 0
# The verdict compares 256,256 arms only at an hour every one reached; a
# parent stops short, so only runs that reached the control's hours count.
ctl_runs=$(echo "$runs" | grep "^$control-s" || :)
[ -n "$ctl_runs" ] || { echo "no runs of $control"; exit 0; }
full=$(for r in $ctl_runs; do trained "$r"; done | sort -n | head -n 1)
arms=$(for r in $runs; do
    [ "$(trained "$r")" -ge "$((full * 9 / 10))" ] && echo "${r%-s*}"
done | sort -u | grep -v "^$control$" || :)
last=$full
for a in $arms; do
    for r in $(echo "$runs" | grep "^$a-s"); do
        t=$(trained "$r"); [ "$t" -lt "$last" ] && last=$t
    done
done
echo
echo "== verdict at $(echo "$last / 3600" | bc -l | cut -c1-5) training hours: each arm less $control, paired by seed (negative is better)"
for a in $arms; do
    diffs=
    for r in $(echo "$runs" | grep "^$a-s"); do
        k_seed=${r##*-s}
        [ -d "$local/$control-s$k_seed" ] || continue
        set -- $(newest_at "$r" "$last" "$k")
        gas=$*
        set -- $(newest_at "$control-s$k_seed" "$last" "$k")
        gbs=$*
        sum=0 n=0 out=
        for ga in $gas; do
            gb=${1:-}
            [ -n "$gb" ] || break
            shift
            line=$(printf 'score %s %s %s\n' "$bench" "$local/$r/run/$ga.net" \
                "$local/$control-s$k_seed/run/$gb.net" | "$FERN" 2>&1 | grep 'ply 0: all')
            d=$(echo "$line" | sed -n 's/.*a-b \([-+0-9.]*\) +\/- \([0-9.]*\).*/\1 \2/p')
            [ -n "$out" ] || out="$ga $gb $(echo "$line" | sed -n 's/.* a \([0-9.]*\)  b \([0-9.]*\) .*/\1 \2/p') $d"
            # bc takes no leading +.
            dd=${d% *}
            sum=$(echo "$sum + ${dd#+}" | bc -l)
            n=$((n + 1))
        done
        set -- $out
        mean=$(echo "$sum / $n" | bc -l)
        printf '%-8s seed %s: %s at %s games %s, %s at %s games %s: %+.4f +/- %s' \
            "$a" "$k_seed" "$a" "$1" "$3" "$control" "$2" "$4" "$5" "$6"
        [ "$n" -eq 1 ] || printf ', mean of %d checkpoints %+.4f' "$n" "$mean"
        echo
        diffs="$diffs $mean"
    done
    echo "$diffs" | awk -v a="$a" '{ for (i = 1; i <= NF; i++) m += $i
        if (NF) printf "%-8s mean over %d seeds: %+.4f\n", a, NF, m / NF }'
done
