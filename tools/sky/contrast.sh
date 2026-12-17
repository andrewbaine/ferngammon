#!/bin/sh
# Two arms of an experiment compared at the end of their runs, on one
# benchmark at score ply 0, paired by seed:
#
#   tools/sky/contrast.sh <exp> <bench> <a> <b>
#   tools/sky/contrast.sh optsplit2 ../runs/bench-ref/cubeful.bm gadam gsgd
#
# For each seed (SEEDS, default "1 2 3"), the paired score of a's 3 newest checkpoints
# against b's, newest with newest, averaged; then the mean over the seeds
# and its 95% interval by Student's t on seeds less one degrees of freedom. Negative is
# a better. The runs must be in ../runs/<exp> (tools/sky/score-hours.sh
# syncs them). Run from a worktree with build/fern built, or name
# another fern in FERN, such as the build a run was first scored with.
set -eu
[ $# -eq 4 ] || { echo "usage: tools/sky/contrast.sh <exp> <bench> <a> <b>" >&2; exit 2; }
bench=$2 a=$3 b=$4 L=../runs/$1
FERN=${FERN:-./build/fern}
[ -x "$FERN" ] || { echo "$FERN: not built" >&2; exit 1; }
# An arm with an id (tools/sky/names.sh) may be named by its id alone.
stem() {
    for r in "$L"/*-"$1"-*-s1; do
        [ -d "$r" ] && { r=${r##*/}; echo "${r%-s1}"; return; }
    done
    echo "$1"
}
a=$(stem "$a") b=$(stem "$b")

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

diffs=
for k in ${SEEDS:-1 2 3}; do
    ga=$(awk -F'\t' 'NR>1 {print $2}' $L/$a-s$k/timeline.tsv | tail -3 | sort -rn)
    gb=$(awk -F'\t' 'NR>1 {print $2}' $L/$b-s$k/timeline.tsv | tail -3 | sort -rn)
    set -- $gb
    sum=0; n=0
    for x in $ga; do
        y=$1; shift
        d=$(printf 'set threads 8\nscore %s %s %s\n' $bench $L/$a-s$k/run/$x.net $L/$b-s$k/run/$y.net | "$FERN" 2>&1 |
            grep 'ply 0: all' | sed -n 's/.*a-b \([-+0-9.]*\) .*/\1/p')
        [ -n "$d" ] || { echo "$a-s$k: no paired score of $x.net against $b-s$k's $y.net" >&2; exit 1; }
        sum=$(calc "$sum + $d"); n=$((n+1))
    done
    mean=$(calc "$sum / $n")
    diffs="$diffs $mean"
done
# Student's t at 97.5% for 1 to 5 degrees of freedom.
echo "$diffs" | awk -v a=$a -v b=$b 'BEGIN { split("12.706 4.303 3.182 2.776 2.571", t, " ") }
    { for (i=1;i<=NF;i++) m+=$i; m/=NF
      for (i=1;i<=NF;i++) v+=($i-m)^2; s=sqrt(v/(NF-1)); h=t[NF-1]*s/sqrt(NF)
      printf "%-9s less %-9s seeds", a, b
      for (i=1;i<=NF;i++) printf " %+.4f", $i
      printf "   mean %+.4f  95%% [%+.4f, %+.4f]\n", m, m-h, m+h }'
