#!/bin/sh
# Compares two arms of a SkyPilot experiment, paired by seed, at equal
# training hours: the rule for schedule256 (bellman against sampled ->
# sextet -> bellman), written down before its runs finished.
#
#   tools/sky/compare.sh [-n games] [-s step] <exp> <arm a> <arm b>
#   tools/sky/compare.sh schedule256 sxb bell
#
# Runs are <arm>-s<k>: the same k is the same seed, so the same starting
# weights. The runs are synced from s3://fern-runs/<exp> into ../runs/<exp>
# first. Hours are TRAINING hours, from each run's timeline.tsv, which a
# spot preemption does not advance (tools/sky/arm.sh), so equal hours are
# equal compute whatever happened to the VMs.
#
# Three tables:
#
#   runs        per run: VMs it ran on, training hours, games, and plies/s
#               by backup, to see a slow VM or a lost one
#   trajectory  every <step> hours, each run's checkpoint nearest below that
#               time, matched against the reference net
#   verdict     at the last hour every run reached: a against b for each
#               seed, the mean difference and its t over seeds
#
# The verdict, fixed before the results: a wins if the mean difference is
# positive with t >= 2 and every seed has the same sign, b wins likewise
# the other way, and anything else is a wash. A difference under 0.02 ppg
# is reported as no meaningful difference even when it clears t >= 2.
#
# Every match is duplicate games on one seed, so the luck of the dice is
# shared across all of them; -n games (default 16000) sets their length.
set -eu

games=16000
step=1.5
while getopts n:s: opt; do
    case $opt in
    n) games=$OPTARG ;;
    s) step=$OPTARG ;;
    *) exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -eq 3 ] || { echo "usage: tools/sky/compare.sh [-n games] [-s step] <exp> <a> <b>" >&2; exit 2; }
exp=$1
a=$2
b=$3
FERN=${FERN:-./build/fern}
local=../runs/$exp
ref=../runs/reference/tpd128-1000000.net
threads=$(sysctl -n hw.physicalcpu 2>/dev/null || nproc)
SEED=${SEED:-2027}

[ -x "$FERN" ] || { echo "$FERN: not built" >&2; exit 1; }
mkdir -p "$local" ../runs/reference
# --exact-timestamps: without it a file the same size as the local copy,
# as elapsed and config.json often are, is not fetched again.
aws s3 sync "s3://fern-runs/$exp/" "$local/" --exact-timestamps --only-show-errors
[ -f "$ref" ] || aws s3 cp s3://fern-runs/reference/tpd128-1000000.net "$ref" --only-show-errors

runs=$(cd "$local" && ls -d "$a"-s* "$b"-s* 2>/dev/null | sort)
seeds=$(echo "$runs" | sed -n "s/^$a-s//p" | sort -n)
[ -n "$seeds" ] || { echo "no runs $a-s* in $local" >&2; exit 1; }

# A run's training seconds at its newest checkpoint: the hours it can be
# compared at.
trained() {
    tail -n 1 "$local/$1/timeline.tsv" | cut -f 1
}

# The checkpoint of a run trained for at most <seconds>, and its time:
# "games seconds", or nothing before the first.
at() {
    awk -F '\t' -v t="$2" 'NR > 1 && $1 + 0 <= t + 0 { g = $2; e = $1 }
                           END { if (g != "") print g, e }' \
        "$local/$1/timeline.tsv"
}

# ppg and se of a against b over the match.
play() {
    printf 'set seed %s\nset threads %s\nmatch %s %s %s\n' \
        "$SEED" "$threads" "$1" "$2" "$games" | "$FERN" |
        sed -n 's/.* ppg \([-+0-9.]*\)  se \([0-9.]*\) .*/\1 \2/p'
}

echo "== runs"
printf '%-10s %4s %7s %10s  %s\n' run vms hours games "plies/s by backup"
# hours and games are at the newest checkpoint.
for r in $runs; do
    vms=$(wc -l < "$local/$r/machines" | tr -d ' ')
    e=$(trained "$r")
    g=$(tail -n 1 "$local/$r/timeline.tsv" | cut -f 2)
    speeds=$(awk '
        /training to/ { for (i = 1; i <= NF; i++) if ($i == "backup") b = $(i + 1); sub(/,$/, "", b) }
        /plies\/s/ { for (i = 1; i <= NF; i++) if ($i == "plies/s") { s[b] += $(i + 1); n[b]++ } }
        END { for (k in n) printf "%s %d  ", k, s[k] / n[k] }' "$local/$r/train.log")
    printf '%-10s %4s %7.2f %10s  %s\n' "$r" "$vms" "$(echo "$e / 3600" | bc -l)" "$g" "$speeds"
done

# The last hour every run has reached, on the step grid.
last=$(for r in $runs; do trained "$r"; done | sort -n | head -n 1)
marks=$(awk -v l="$last" -v s="$step" 'BEGIN { for (h = s; h * 3600 <= l + 1e-9; h += s) printf "%g ", h }')
[ -n "$marks" ] || { echo "no run has trained $step hours yet"; exit 0; }

echo
echo "== trajectory: ppg against $(basename "$ref"), $games games, se about $(echo "1.2 / sqrt($games)" | bc -l | cut -c1-6)"
printf '%-6s' hours
for r in $runs; do printf ' %10s' "$r"; done
echo
for h in $marks; do
    printf '%-6s' "$h"
    for r in $runs; do
        set -- $(at "$r" "$(echo "$h * 3600" | bc -l)")
        if [ $# -eq 0 ]; then
            printf ' %10s' -
            continue
        fi
        set -- $(play "$local/$r/run/$1.net" "$ref")
        printf ' %+10.4f' "$1"
    done
    echo
done

h=$(echo "$marks" | awk '{ print $NF }')
echo
echo "== verdict at $h training hours: $a against $b, paired by seed, $games games each"
diffs=
for k in $seeds; do
    set -- $(at "$a-s$k" "$(echo "$h * 3600" | bc -l)")
    ga=$1
    set -- $(at "$b-s$k" "$(echo "$h * 3600" | bc -l)")
    gb=$1
    set -- $(play "$local/$a-s$k/run/$ga.net" "$local/$b-s$k/run/$gb.net")
    printf 'seed %s: %s at %s games vs %s at %s games: %+.4f se %.4f\n' \
        "$k" "$a" "$ga" "$b" "$gb" "$1" "$2"
    diffs="$diffs $1"
done
echo "$diffs" | awk '{
    n = NF
    for (i = 1; i <= n; i++) { s += $i; pos += $i > 0; neg += $i < 0 }
    m = s / n
    for (i = 1; i <= n; i++) v += ($i - m) ^ 2
    se = n > 1 ? sqrt(v / (n - 1) / n) : 0
    t = se > 0 ? m / se : 0
    printf "mean %+.4f  se over seeds %.4f  t %+.2f  signs %d+ %d-\n", m, se, t, pos, neg
    if (m > 0 && t >= 2 && neg == 0) w = "'"$a"' wins"
    else if (m < 0 && t <= -2 && pos == 0) w = "'"$b"' wins"
    else w = "wash: no detectable difference"
    if (w !~ /wash/ && (m < 0 ? -m : m) < 0.02) w = w ", but under 0.02 ppg: no meaningful difference"
    print "verdict: " w
}'
