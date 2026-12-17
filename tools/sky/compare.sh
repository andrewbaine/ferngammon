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
# The verdict. The question is whether arm a's schedule beats arm b's, so
# the unit is the seed: each seed gives one paired difference, a's net
# against b's, and seed-to-seed variation is noise more games cannot
# remove. With two or more seeds the verdict is the mean difference and
# its 95% interval by Student's t on seeds - 1 degrees of freedom:
#
#   a better   the interval is above 0
#   b better   the interval is below 0
#   wash       it contains 0
#
# and, separately, whether the difference is meaningful: the interval
# wholly above 0.02 ppg in size, wholly below it, or neither. With one seed
# there is no spread to measure, so nothing is said about the schedules:
# the line reports those two nets against each other, by the match's own
# interval.
#
# Amended 2026-11-15, after schedule256's interim readings at 2, 11.25 and
# 12 hours and before its final one, from a rule of t >= 2 with every seed
# the same sign. A fixed 2 ignores the seeds: at 3 seeds 95% needs 4.30,
# so the old rule was weaker than it read, and at 1 seed it could only
# say wash. Requiring every seed to agree grows stricter with more seeds,
# where a test needs no such crutch. And the head-to-head matches shared
# one dice seed, so luck common to all of them stayed in their mean
# without showing in their spread: each seed's match now has its own.
#
# The trajectory's matches share one dice seed on purpose, so the cells
# of a column differ by the nets and not by luck. -n games (default 16000)
# sets the length of every match. -r names another reference net, a key in
# the bucket, for an experiment under other rules than cubeless. -b names a
# bearoff database, a local file, which every match loads, so both sides
# play its races exactly, as they would in use: a net that needs one
# cannot play without it. -a plays every match without a database and
# with set bearoff requirement off, so a net trained to need one plays
# alone: what it loses so.
set -eu

games=16000
step=1.5
refkey=reference/tes128-1000000.net
db=
alone=
while getopts n:s:r:b:a opt; do
    case $opt in
    n) games=$OPTARG ;;
    s) step=$OPTARG ;;
    r) refkey=$OPTARG ;;
    b) db=$OPTARG ;;
    a) alone=1 ;;
    *) exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -eq 3 ] || { echo "usage: tools/sky/compare.sh [-n games] [-s step] [-r reference] [-b bearoff | -a] <exp> <a> <b>" >&2; exit 2; }
[ -z "$alone" ] || [ -z "$db" ] || { echo "-a and -b exclude each other" >&2; exit 2; }
[ -z "$db" ] || [ -f "$db" ] || { echo "$db: no such file" >&2; exit 1; }
exp=$1
a=$2
b=$3
FERN=${FERN:-./build/fern}
local=../runs/$exp
ref=../runs/$refkey
threads=$(sysctl -n hw.physicalcpu 2>/dev/null || nproc)
SEED=${SEED:-2027}

[ -x "$FERN" ] || { echo "$FERN: not built" >&2; exit 1; }
mkdir -p "$local" ../runs/reference
# --exact-timestamps: without it a file the same size as the local copy,
# as elapsed and config.json often are, is not fetched again.
aws s3 sync "s3://fern-runs/$exp/" "$local/" --exact-timestamps --only-show-errors
# The tesauro+derived reference was retired with its encoding. Until a
# tesauro one is trained (jobs/tes128.fern) and uploaded, say so plainly.
mkdir -p "$(dirname "$ref")"
[ -f "$ref" ] || aws s3 cp "s3://fern-runs/$refkey" "$ref" --only-show-errors || {
    echo "no reference net: train jobs/tes128.fern and upload its 1000000.net" \
        "to s3://fern-runs/$refkey" >&2
    exit 1
}

runs=$(cd "$local" && ls -d "$a"-s* "$b"-s* 2>/dev/null | sort)
seeds=$(echo "$runs" | sed -n "s/^$a-s//p" | sort -n)
[ -n "$seeds" ] || { echo "no runs $a-s* in $local" >&2; exit 1; }

# A run's training seconds at its newest checkpoint: the hours it can be
# compared at.
trained() {
    tail -n 1 "$local/$1/timeline.tsv" | cut -f 1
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

# The checkpoint of a run trained for at most <seconds>, and its time:
# "games seconds", or nothing before the first.
at() {
    awk -F '\t' -v t="$2" 'NR > 1 && $1 + 0 <= t + 0 { g = $2; e = $1 }
                           END { if (g != "") print g, e }' \
        "$local/$1/timeline.tsv"
}

# ppg and se of a against b over the match, on the dice of seed $3, or of
# SEED when not given. Called in an assignment, a match fern cannot play
# stops the script.
play() {
    m=$({ [ -z "$db" ] || echo "load bearoff $db"
      [ -z "$alone" ] || echo "set bearoff requirement off"
      printf 'set seed %s\nset threads %s\nmatch %s %s %s\n' \
        "${3:-$SEED}" "$threads" "$1" "$2" "$games"; } | "$FERN" |
        sed -n 's/.* ppg \([-+0-9.]*\)  se \([0-9.]*\) .*/\1 \2/p' | tail -n 1)
    [ -n "$m" ] || { echo "$1: no match against $2" >&2; return 1; }
    echo "$m"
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
    h=$(calc "$e / 3600")
    printf '%-10s %4s %7.2f %10s  %s\n' "$r" "$vms" "$h" "$g" "$speeds"
done

# The last hour every run has reached, on the step grid.
last=$(for r in $runs; do trained "$r"; done | sort -n | head -n 1)
marks=$(awk -v l="$last" -v s="$step" 'BEGIN { for (h = s; h * 3600 <= l + 1e-9; h += s) printf "%g ", h }')
[ -n "$marks" ] || { echo "no run has trained $step hours yet"; exit 0; }

se=$(awk -v n="$games" 'BEGIN { printf "%.20f\n", 1.2 / sqrt(n) }' | cut -c1-6)
echo
echo "== trajectory: ppg against $(basename "$ref"), $games games, se about $se"
printf '%-6s' hours
for r in $runs; do printf ' %10s' "$r"; done
echo
for h in $marks; do
    printf '%-6s' "$h"
    for r in $runs; do
        s=$(calc "$h * 3600")
        set -- $(at "$r" "$s")
        if [ $# -eq 0 ]; then
            printf ' %10s' -
            continue
        fi
        m=$(play "$local/$r/run/$1.net" "$ref")
        set -- $m
        printf ' %+10.4f' "$1"
    done
    echo
done

h=$(echo "$marks" | awk '{ print $NF }')
echo
echo "== verdict at $h training hours: $a against $b, paired by seed, $games games each"
results=
for k in $seeds; do
    s=$(calc "$h * 3600")
    set -- $(at "$a-s$k" "$s")
    ga=$1
    set -- $(at "$b-s$k" "$s")
    gb=$1
    # Each seed's match on dice of its own, so the differences are
    # independent and their spread measures all their noise.
    m=$(play "$local/$a-s$k/run/$ga.net" "$local/$b-s$k/run/$gb.net" \
        $((SEED + 1000 * k)))
    set -- $m
    printf 'seed %s: %s at %s games vs %s at %s games: %+.4f se %.4f\n' \
        "$k" "$a" "$ga" "$b" "$gb" "$1" "$2"
    results="$results $1 $2"
done
echo "$results" | awk -v a="$a" -v b="$b" '
# The two-sided 95% point of Student t, and of the normal past 30.
function tq(df) {
    split("12.706 4.303 3.182 2.776 2.571 2.447 2.365 2.306 2.262 2.228 " \
          "2.201 2.179 2.160 2.145 2.131 2.120 2.110 2.101 2.093 2.086 " \
          "2.080 2.074 2.069 2.064 2.060 2.056 2.052 2.048 2.045 2.042", q, " ")
    return df <= 30 ? q[df] : 1.96
}
function size(lo, hi) {
    if (lo >= 0.02 || hi <= -0.02) return "meaningful: wholly beyond 0.02 ppg"
    if (lo > -0.02 && hi < 0.02) return "not meaningful: wholly within 0.02 ppg"
    return "may or may not be meaningful: the interval crosses 0.02 ppg"
}
{
    n = NF / 2
    for (i = 1; i <= n; i++) { d[i] = $(2 * i - 1); e[i] = $(2 * i) }
}
END {
    if (n == 1) {
        lo = d[1] - 1.96 * e[1]; hi = d[1] + 1.96 * e[1]
        printf "one seed: %+.4f, 95%% interval [%+.4f, %+.4f], by the match alone\n", d[1], lo, hi
        if (lo > 0) r = a " net stronger"
        else if (hi < 0) r = b " net stronger"
        else r = "neither net shown stronger"
        print "verdict: none on the schedules, which one seed cannot measure;"
        print "  of these two nets: " r
        exit
    }
    for (i = 1; i <= n; i++) { m += d[i]; noise += e[i] ^ 2 }
    m /= n; noise /= n
    for (i = 1; i <= n; i++) v += (d[i] - m) ^ 2
    v /= n - 1
    se = sqrt(v / n); w = tq(n - 1) * se
    lo = m - w; hi = m + w
    t = se > 0 ? m / se : 0
    printf "mean %+.4f  se %.4f over %d seeds  95%% interval [%+.4f, %+.4f]  (t %.2f, needs %.2f)\n", m, se, n, lo, hi, t, tq(n - 1)
    printf "spread of the differences %.4f, of which the matches account for %.4f;\n", sqrt(v), sqrt(noise)
    between = v > noise ? sqrt(v - noise) : 0
    printf "  seed-to-seed %.4f\n", between
    if (lo > 0) r = a " better"
    else if (hi < 0) r = b " better"
    else r = "wash: no detectable difference"
    print "verdict: " r
    print "size: " size(lo, hi)
}'
