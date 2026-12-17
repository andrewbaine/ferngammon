#!/bin/sh
# Charts an experiment's runs as they train: each checkpoint's loss at
# score ply 0 against the run's training hours, a panel a benchmark, a
# line a run, one colour an arm, seed 1 solid and later seeds dashed. The
# experiment's starting net (FROM) is scored at hour 0. A table of the
# same losses every <step> hours (default 2) follows on stdout, with each
# arm's mean over its seeds.
#
#   tools/sky/chart.sh [-s step] <experiment file> <bench> [bench ...]
#   tools/sky/chart.sh jobs/sky/deep3.sh ../runs/bench-gadam/cubeful.bm \
#       ../runs/bench-ref/cubeful.bm
#
# Writes ../runs/<exp>/chart.svg and chart.png. Runs are synced from
# s3://fern-runs/<exp>, without their .state files; scores are kept in
# ../runs/<exp>/scores.tsv (run, games, bench, loss), so a second chart
# scores only new checkpoints. It may be run while the runs train.
#
# Arms are named by ARM_LABEL in the experiment file ("arm:words ...",
# with = for space), else by their arm name. An arm with an id (ARM_ID)
# is found by its id in the run's name.
set -eu

step=2
while getopts s: opt; do
    case $opt in
    s) step=$OPTARG ;;
    *) exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -ge 2 ] || {
    echo "usage: tools/sky/chart.sh [-s step] <experiment file> <bench> [bench ...]" >&2
    exit 2
}
exp_file=$1
shift
FERN=${FERN:-./build/fern}
[ -x "$FERN" ] || { echo "$FERN: not built" >&2; exit 1; }
command -v gnuplot > /dev/null || { echo "gnuplot is not installed" >&2; exit 1; }
for b in "$@"; do [ -f "$b" ] || { echo "$b: no such file" >&2; exit 1; }; done

ARM_ID= ARM_LABEL= FROM=
. "./$exp_file"
: "${EXP:?the experiment sets EXP}" "${RUNS:?the experiment sets RUNS}"
local=../runs/$EXP
mkdir -p "$local"
aws s3 sync "s3://fern-runs/$EXP/" "$local/" --exclude '*.state' \
    --exclude '*.tmp' --exact-timestamps --only-show-errors
# The timelines say which checkpoints there are; fetch them outright, as
# score-hours.sh does, so that none is stale.
for r in $(cd "$local" && ls -d *-s* 2> /dev/null); do
    aws s3 cp "s3://fern-runs/$EXP/$r/timeline.tsv" "$local/$r/timeline.tsv" \
        --only-show-errors 2> /dev/null || :
done

# The value for an arm in an "arm:value ..." list, or nothing: called in
# an assignment, an arm the list leaves out must not stop the script.
by_arm() {
    for x in $1; do
        [ "${x%%:*}" = "$2" ] && { echo "${x#*:}" | tr '=' ' '; return; }
    done
    return 0
}
# The arm of a run: by the id in its name, else its name less seed and shape.
arm_of() {
    for x in $ARM_ID; do
        case $1 in *-"${x#*:}"-*) echo "${x%%:*}"; return ;; esac
    done
    a=${1%-s*}
    for n in $(echo "$RUNS" | awk '{ print $1 }'); do
        [ "${n%-s*}" = "$a" ] || [ "${n%-s*}-${a##*-}" = "$a" ] &&
            { echo "${n%-s*}"; return; }
    done
    echo "$a"
}
arms=$(echo "$RUNS" | awk 'NF { sub(/-s[0-9]+$/, "", $1); print $1 }' |
    awk '!seen[$0]++')
runs=$(cd "$local" && for r in *-s*; do
    [ -f "$r/timeline.tsv" ] && [ "$(wc -l < "$r/timeline.tsv")" -gt 1 ] &&
        echo "$r"
done || :)
[ -n "$runs" ] || { echo "no runs with checkpoints in $local yet" >&2; exit 1; }

scores=$local/scores.tsv
touch "$scores"
# The loss of a net on a benchmark at score ply 0, scored once.
loss() { # run games net bench
    l=$(awk -F '\t' -v r="$1" -v g="$2" -v b="$4" \
        '$1 == r && $2 == g && $3 == b { print $4 }' "$scores" | tail -n 1)
    if [ -z "$l" ]; then
        l=$(printf 'load weights %s\nscore %s\n' "$3" "$4" | "$FERN" 2>&1 |
            sed -n 's/.*ply 0: all .* loss \([0-9.]*\) .*/\1/p' | head -n 1)
        [ -n "$l" ] || { echo "$3: no score on $4" >&2; exit 1; }
        printf '%s\t%s\t%s\t%s\n' "$1" "$2" "$4" "$l" >> "$scores"
    fi
    echo "$l"
}

# Arithmetic is awk's, as bc is not on every machine (the agents' sandbox
# has none): calc <sum> [printf format, default %.20f]. Only numbers and
# + - * / ( ) are let through, and a malformed sum, such as one with a
# blank operand, or one that is not finite fails: called in an assignment,
# x=$(calc ...), it stops the script rather than print a blank.
calc() {
    case $1 in
    *[!-0-9.+*/\(\)\ ]* | '') echo "calc: not arithmetic: '$1'" >&2; return 1 ;;
    esac
    awk -v f="${2:-%.20f}" "BEGIN { x = $1
        if (sprintf(\"%f\", x) !~ /^-?[0-9]/) {
            print \"calc: not finite: $1\" > \"/dev/stderr\"; exit 1 }
        printf f \"\\n\", x }"
}

from_net=
if [ -n "$FROM" ]; then
    from_net=../runs/$FROM
    [ -f "$from_net" ] || {
        mkdir -p "$(dirname "$from_net")"
        aws s3 cp "s3://fern-runs/$FROM" "$from_net" --only-show-errors
    }
fi

data=$(mktemp -d)
trap 'rm -rf "$data"' EXIT
nb=0
for b in "$@"; do
    nb=$((nb + 1))
    start=
    [ -z "$from_net" ] || start=$(loss from 0 "$from_net" "$b")
    for r in $runs; do
        {
            [ -z "$start" ] || printf '0\t%s\n' "$start"
            awk -F '\t' 'NR > 1 { print $1, $2 }' "$local/$r/timeline.tsv" |
            while read -r e g; do
                [ -f "$local/$r/run/$g.net" ] || continue
                h=$(calc "$e / 3600")
                h=$(echo "$h" | cut -c1-6)
                l=$(loss "$r" "$g" "$local/$r/run/$g.net" "$b")
                printf '%s\t%s\n' "$h" "$l"
            done
        } > "$data/$nb.$r"
    done
done

# The chart: a panel a benchmark, stacked.
colours="#1f77b4 #d62728 #2ca02c #ff7f0e #9467bd #8c564b #e377c2 #17becf"
{
    echo "set terminal svg size 1100,$((420 * nb + 60)) dynamic font 'Helvetica,13'"
    echo "set output '$local/chart.svg'"
    echo "set multiplot layout $nb,1 title '$EXP: loss at score ply 0 by training hours'"
    echo "set xtics 1; set mxtics 2; set grid xtics ytics"
    echo "set xlabel 'training hours'; set ylabel 'loss'"
    echo "set key outside right top"
    i=0
    for b in "$@"; do
        i=$((i + 1))
        name=$(basename "$(dirname "$b")")
        echo "set title '$name'"
        plot=
        for r in $runs; do
            a=$(arm_of "$r")
            k=$(echo "$arms" | awk -v a="$a" '$0 == a { print NR; exit }')
            c=$(echo "$colours" | tr ' ' '\n' | sed -n "$(( (${k:-1} - 1) % 8 + 1 ))p")
            seed=${r##*-s}
            dt=1; [ "$seed" = 1 ] || dt=2
            label=$(by_arm "$ARM_LABEL" "$a"); label=${label:-$a}
            plot="$plot${plot:+, }'$data/$i.$r' using 1:2 with linespoints pt 7 ps 0.4 lw 1.6 lc rgb '$c' dt $dt title '$label s$seed'"
        done
        echo "plot $plot"
    done
    echo "unset multiplot"
} > "$data/plot.gp"
gnuplot "$data/plot.gp"
sed -e "s/terminal svg size \([0-9]*\),\([0-9]*\) dynamic/terminal pngcairo size \1,\2/" \
    -e "s/chart.svg/chart.png/" "$data/plot.gp" > "$data/png.gp"
gnuplot "$data/png.gp"
echo "chart: $local/chart.svg and $local/chart.png"

# The table: at every <step> hours, each run's newest checkpoint at or
# before then, and each arm's mean over the seeds that reached it.
longest=$(cat "$data"/1.* | awk -F '\t' '$1 > m { m = $1 } END { print m + 0 }')
i=0
for b in "$@"; do
    i=$((i + 1))
    echo
    echo "== $(basename "$(dirname "$b")"): loss at score ply 0, newest checkpoint at each hour; arm mean over seeds"
    printf '%-6s' hours
    for a in $arms; do printf ' %-22s' "$a"; done
    echo
    for h in $(awk -v l="$longest" -v s="$step" \
        'BEGIN { printf "0 "; for (h = s; h <= l + 1e-9; h += s) printf "%g ", h }'); do
        printf '%-6s' "$h"
        for a in $arms; do
            cell=$(for r in $runs; do
                [ "$(arm_of "$r")" = "$a" ] || continue
                awk -F '\t' -v h="$h" '$1 <= h + 0.02 { l = $2; t = $1 }
                    END { if (l != "" && t >= h - 0.25) print l }' "$data/$i.$r"
            done | awk '{ s += $1; n++; v = v (n > 1 ? " " : "") $1 }
                END { if (n) printf "%.4f (%s)", s / n, v; else printf "-" }')
            printf ' %-22s' "$cell"
        done
        echo
    done
done
