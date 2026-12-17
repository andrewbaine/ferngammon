#!/bin/sh
# The analysis scripts, tools/sky/score-hours.sh, contrast.sh, compare.sh
# and chart.sh, on a small experiment made up in a scratch directory: a
# worktree beside ../runs, a directory for the bucket, and stand-ins for
# aws, gnuplot and fern. The stand-in fern reads a net's loss from the net
# file itself ("loss 0.0400") and prints score and match lines in fern's
# formats, so every number in the tables can be worked out by hand. It
# checks the tables, and that a net with no score, or one missing from the
# bucket, stops a script with an error instead of a blank in its table.
set -eu
top=$PWD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail=0
no() { echo "analysis: $*"; fail=1; }
# has <name> <file> <line>: the file holds the line, whole.
has() {
    grep -qxF -- "$3" "$2" || { no "$1: no line '$3' in:"; cat "$2"; }
}

mkdir -p "$tmp/bin" "$tmp/s3/fern-runs" "$tmp/wt/build" "$tmp/runs"
cat > "$tmp/bin/aws" <<'X'
#!/bin/sh
# aws s3 sync, cp (to - for stdout) and ls, on $S3 for s3://.
set -eu
s3_path() { case $1 in s3://*) echo "$S3/${1#s3://}" ;; *) echo "$1" ;; esac; }
case $2 in
sync)
    from=$(s3_path "$3") to=$(s3_path "$4")
    [ -d "$from" ] || exit 0
    mkdir -p "$to"
    cp -R "$from/." "$to/" ;;
cp)
    from=$(s3_path "$3")
    [ -f "$from" ] || { echo "fatal error: $3: not found" >&2; exit 1; }
    if [ "$4" = - ]; then cat "$from"; else
        to=$(s3_path "$4"); mkdir -p "$(dirname "$to")"; cp "$from" "$to"
    fi ;;
ls)
    [ -e "$(s3_path "$3")" ] || exit 1
    echo "2026-12-17 00:00:00 1 $(basename "$3")" ;;
*) exit 2 ;;
esac
X
printf '#!/bin/sh\nexit 0\n' > "$tmp/bin/gnuplot"
cat > "$tmp/wt/build/fern" <<'X'
#!/bin/sh
# fern's load weights, set, score (one net or a pair) and match, for nets
# that are a line "loss <x>". A pair's match is worth 10 times b's loss
# less a's to a.
set -eu
ts=2026-12-17T00:00:00+0000
n=0 net=
loss() {
    l=$(sed -n 's/^loss \([0-9.]*\)$/\1/p' "$1" 2> /dev/null)
    [ -n "$l" ] || { echo "$ts line $n: cannot load $1" >&2; exit 1; }
    echo "$l"
}
while read -r cmd a b c d; do
    n=$((n + 1))
    [ -z "${FERNLOG:-}" ] || echo "$cmd $a $b $c" >> "$FERNLOG"
    case $cmd in
    set) ;;
    load) net=$b; loss "$net" > /dev/null ;;
    score)
        if [ -z "$b" ]; then
            l=$(loss "$net")
            echo "$ts score $a: cubeful, ply 0: move     90 decisions  loss 0.9999 +/- 0.0010  best 50.0%  missed 0  (10 games)"
            echo "$ts score $a: cubeful, ply 0: all     100 decisions  loss $l +/- 0.0010  best 50.0%  missed 0  (10 games)"
        else
            la=$(loss "$b")
            lb=$(loss "$c")
            awk -v ts=$ts -v f="$a" -v a=$la -v b=$lb 'BEGIN {
                printf "%s score %s: cubeful, ply 0: move     90 decisions  a 0.9999  b 0.9999  a-b +0.0000 +/- 0.0010  differ 1  missed 0 0  (10 games)\n", ts, f
                printf "%s score %s: cubeful, ply 0: all     100 decisions  a %.4f  b %.4f  a-b %+.4f +/- 0.0020  differ 3  missed 0 0  (10 games)\n", ts, f, a, b, a - b }'
        fi ;;
    match)
        la=$(loss "$a")
        lb=$(loss "$b")
        awk -v ts=$ts -v a="$a" -v b="$b" -v x=$la -v y=$lb -v g="$c" 'BEGIN {
            printf "%s match %s vs %s: cubeful, seed 1, games %s  ppg %+.4f  se 0.0100  wins 50.00%%  1.0s\n", ts, a, b, g, 10 * (y - x) }' ;;
    *) echo "$ts line $n: unknown command $cmd" >&2; exit 1 ;;
    esac
done
X
chmod +x "$tmp/bin/aws" "$tmp/bin/gnuplot" "$tmp/wt/build/fern"
PATH=$tmp/bin:$PATH S3=$tmp/s3
export PATH S3

# The experiment, in the bucket: a control and an arm, two seeds each,
# and a parent that stopped at an hour, done at its episodes. Each run is
# "elapsed games loss" a checkpoint.
bucket=$tmp/s3/fern-runs/fake
run() { # name episodes, then the checkpoints on stdin
    mkdir -p "$bucket/$1/run"
    printf 'elapsed\tgames\tbackup\n' > "$bucket/$1/timeline.tsv"
    while read -r e g l; do
        printf '%s\t%s\tsextet\n' "$e" "$g" >> "$bucket/$1/timeline.tsv"
        echo "loss $l" > "$bucket/$1/run/$g.net"
    done
    printf '{\n  "episodes": %s,\n  "rules": "cubeful"\n}\n' "$2" \
        > "$bucket/$1/run/config.json"
    echo "2026-12-17T00:00:00Z x86_64, 16 cpus" > "$bucket/$1/machines"
    printf '%s\n' \
        "2026-12-17T00:00:00+0000 cubeful: training to $2 games from 0, alpha 0.0001, backup sextet, adam" \
        "2026-12-17T00:00:00+0000 games 1000  plies/s  80000  drops  50.0%" \
        "2026-12-17T00:00:00+0000 games 2000  plies/s  90000  drops  50.0%" \
        > "$bucket/$1/train.log"
}
run ctl-s1 9000 <<X
1800 1000 0.0600
3600 2000 0.0500
5400 3000 0.0450
7200 4000 0.0400
X
run ctl-s2 9000 <<X
1800 1000 0.0610
3600 2000 0.0510
5400 3000 0.0460
7200 4000 0.0420
X
run cbf-qwerty-d9-x-s1 9000 <<X
1800 1000 0.0580
3600 2000 0.0480
5400 3000 0.0430
7000 3900 0.0380
7500 4100 0.0370
X
run cbf-qwerty-d9-x-s2 9000 <<X
1800 1000 0.0590
3600 2000 0.0490
5400 3000 0.0445
7000 3900 0.0410
7500 4100 0.0390
X
run par-s1 2000 <<X
1800 1000 0.0700
3600 2000 0.0650
X
touch "$bucket/par-s1/done"
echo "loss 0.0800" > "$tmp/s3/fern-runs/start.net"
mkdir -p "$tmp/s3/fern-runs/reference"
echo "loss 0.0900" > "$tmp/s3/fern-runs/reference/tes128-1000000.net"
mkdir -p "$tmp/runs/bench-fake"
echo bench > "$tmp/runs/bench-fake/cubeful.bm"
bench=../runs/bench-fake/cubeful.bm
cp -R "$tmp/s3/fern-runs/fake" "$tmp/s3/fern-runs/bad"
cat > "$tmp/wt/exp.sh" <<'X'
EXP=fake
FROM=start.net
ARM_ID="arm:qwerty"
ARM_LABEL="ctl:control arm:the=arm"
RUNS="
ctl-s1 1
arm-s1 1
ctl-s2 2
arm-s2 2
"
X

cd "$tmp/wt"
sky=$top/tools/sky
out=$tmp/out

# score-hours: the runs, the trajectory every hour, and the verdict at
# the control's hours, the parent left out of it and the arm named by id.
sh "$sky/score-hours.sh" -b ctl fake "$bench" > "$out" 2> "$out.err" ||
    { no "score-hours failed:"; cat "$out.err"; }
has score-hours "$out" 'cbf-qwerty-d9-x-s1   2.08 h       4100 games'
has score-hours "$out" 'par-s1           1.00 h       2000 games'
has score-hours "$out" 'hours  cbf-qwert cbf-qwert    ctl-s1    ctl-s2    par-s1'
has score-hours "$out" '1         0.0480    0.0490    0.0500    0.0510    0.0650'
has score-hours "$out" '2         0.0380    0.0410    0.0400    0.0420    0.0650'
has score-hours "$out" '== verdict at 2.000 training hours: each arm less ctl, paired by seed (negative is better)'
has score-hours "$out" 'cbf-qwerty-d9-x seed 1: cbf-qwerty-d9-x at 3900 games 0.0380, ctl at 4000 games 0.0400: -0.0020 +/- 0.0020'
has score-hours "$out" 'cbf-qwerty-d9-x seed 2: cbf-qwerty-d9-x at 3900 games 0.0410, ctl at 4000 games 0.0420: -0.0010 +/- 0.0020'
has score-hours "$out" 'cbf-qwerty-d9-x mean over 2 seeds: -0.0015'
! grep -q '^par.* seed ' "$out" || no "score-hours: the parent is in the verdict"
[ ! -s "$out.err" ] || { no "score-hours wrote to stderr:"; cat "$out.err"; }

# -k 2, the arm named by its id: the two newest checkpoints at 2 hours,
# paired newest with newest, and only the arm and the control scored.
sh "$sky/score-hours.sh" -k 2 -s 2 -b ctl fake "$bench" qwerty > "$out" 2> "$out.err" ||
    { no "score-hours -k 2 failed:"; cat "$out.err"; }
has "score-hours -k 2" "$out" 'hours  cbf-qwert cbf-qwert    ctl-s1    ctl-s2'
has "score-hours -k 2" "$out" '2         0.0380    0.0410    0.0400    0.0420'
has "score-hours -k 2" "$out" 'cbf-qwerty-d9-x seed 1: cbf-qwerty-d9-x at 3900 games 0.0380, ctl at 4000 games 0.0400: -0.0020 +/- 0.0020, mean of 2 checkpoints -0.0020'
has "score-hours -k 2" "$out" 'cbf-qwerty-d9-x seed 2: cbf-qwerty-d9-x at 3900 games 0.0410, ctl at 4000 games 0.0420: -0.0010 +/- 0.0020, mean of 2 checkpoints -0.0013'
has "score-hours -k 2" "$out" 'cbf-qwerty-d9-x mean over 2 seeds: -0.0016'
! grep -q '^par' "$out" || no "score-hours -k 2: the parent was scored"

# A net fern cannot score stops the script with an error, whether in the
# verdict (3000 games is the second newest at 2 hours) or the trajectory
# (the newest at 1.5 hours).
echo garbage > "$tmp/s3/fern-runs/bad/cbf-qwerty-d9-x-s1/run/3000.net"
expect_error() { # name file message
    if [ "$rc" -eq 0 ]; then no "$1: exited 0"; cat "$2"; fi
    grep -qF -- "$3" "$2.err" || { no "$1: no error '$3' in:"; cat "$2.err"; }
}
rc=0; sh "$sky/score-hours.sh" -k 2 -s 2 -b ctl bad "$bench" > "$out" 2> "$out.err" || rc=$?
expect_error "score-hours, unscored pair" "$out" "cbf-qwerty-d9-x-s1: no paired score of 3000.net against 3000.net"
rc=0; sh "$sky/score-hours.sh" -s 1.5 bad "$bench" > "$out" 2> "$out.err" || rc=$?
expect_error "score-hours, unscored net" "$out" "cbf-qwerty-d9-x-s1/run/3000.net: no score on ../runs/bench-fake/cubeful.bm"
# A checkpoint in a timeline but in neither the bucket nor ../runs.
cp -R "$tmp/s3/fern-runs/fake" "$tmp/s3/fern-runs/lost"
rm "$tmp/s3/fern-runs/lost/ctl-s2/run/3000.net"
rc=0; sh "$sky/score-hours.sh" lost "$bench" > "$out" 2> "$out.err" || rc=$?
expect_error "score-hours, lost net" "$out" "ctl-s2: checkpoint 3000.net is in its timeline but not the bucket"

# contrast: each seed's three newest checkpoints, paired newest with
# newest, then the mean over seeds and its interval.
SEEDS="1 2" sh "$sky/contrast.sh" fake "$bench" qwerty ctl > "$out" 2> "$out.err" ||
    { no "contrast failed:"; cat "$out.err"; }
has contrast "$out" 'cbf-qwerty-d9-x less ctl       seeds -0.0057 -0.0048   mean -0.0052  95% [-0.0105, +0.0000]'
[ ! -s "$out.err" ] || { no "contrast wrote to stderr:"; cat "$out.err"; }
rc=0; SEEDS="1 2" sh "$sky/contrast.sh" bad "$bench" qwerty ctl > "$out" 2> "$out.err" || rc=$?
expect_error "contrast, unscored pair" "$out" "cbf-qwerty-d9-x-s1: no paired score of 3000.net against ctl-s1's 2000.net"
# FERN names the fern to score with, as for the other three.
rc=0; FERN=$tmp/nofern SEEDS="1 2" sh "$sky/contrast.sh" fake "$bench" qwerty ctl > "$out" 2> "$out.err" || rc=$?
expect_error "contrast, FERN not built" "$out" "$tmp/nofern: not built"

# compare: the runs with their plies/s, the trajectory against the
# reference every 1.5 hours, and the verdict at the last of those, each
# seed's match its own.
sh "$sky/compare.sh" -n 100 fake cbf-qwerty-d9-x ctl > "$out" 2> "$out.err" ||
    { no "compare failed:"; cat "$out.err"; }
has compare "$out" 'cbf-qwerty-d9-x-s1    1    2.08       4100  sextet 85000  '
has compare "$out" 'ctl-s2        1    2.00       4000  sextet 85000  '
has compare "$out" '== trajectory: ppg against tes128-1000000.net, 100 games, se about 0.1199'
has compare "$out" '1.5       +0.4700    +0.4550    +0.4500    +0.4400'
has compare "$out" 'seed 1: cbf-qwerty-d9-x at 3000 games vs ctl at 3000 games: +0.0200 se 0.0100'
has compare "$out" 'seed 2: cbf-qwerty-d9-x at 3000 games vs ctl at 3000 games: +0.0150 se 0.0100'
has compare "$out" 'mean +0.0175  se 0.0025 over 2 seeds  95% interval [-0.0143, +0.0493]  (t 7.00, needs 12.71)'
has compare "$out" 'verdict: wash: no detectable difference'
[ ! -s "$out.err" ] || { no "compare wrote to stderr:"; cat "$out.err"; }
rc=0; sh "$sky/compare.sh" -n 100 bad cbf-qwerty-d9-x ctl > "$out" 2> "$out.err" || rc=$?
expect_error "compare, unplayable match" "$out" "cbf-qwerty-d9-x-s1/run/3000.net: no match against ../runs/reference/tes128-1000000.net"

# chart: the starting net at hour 0 and each arm's mean over its seeds
# every 2 hours, the arm with an id found by it; then again, scoring no
# net a second time.
FERNLOG=$tmp/fernlog sh "$sky/chart.sh" exp.sh "$bench" > "$out" 2> "$out.err" ||
    { no "chart failed:"; cat "$out.err"; }
has chart "$out" 'chart: ../runs/fake/chart.svg and ../runs/fake/chart.png'
has chart "$out" '== bench-fake: loss at score ply 0, newest checkpoint at each hour; arm mean over seeds'
has chart "$out" 'hours  ctl                    arm                   '
has chart "$out" '0      0.0800 (0.0800 0.0800) 0.0800 (0.0800 0.0800)'
has chart "$out" '2      0.0410 (0.0400 0.0420) 0.0395 (0.0380 0.0410)'
[ ! -s "$out.err" ] || { no "chart wrote to stderr:"; cat "$out.err"; }
has chart ../runs/fake/scores.tsv "$(printf 'ctl-s2\t3000\t%s\t0.0460' "$bench")"
cp "$out" "$out.1"
: > "$tmp/fernlog"
FERNLOG=$tmp/fernlog sh "$sky/chart.sh" -s 1 exp.sh "$bench" > "$out" 2> "$out.err" ||
    { no "chart again failed:"; cat "$out.err"; }
! grep -q '^score' "$tmp/fernlog" || { no "chart scored again:"; cat "$tmp/fernlog"; }
has "chart again" "$out" '1      0.0505 (0.0500 0.0510) 0.0485 (0.0480 0.0490)'
sed 's/^EXP=fake$/EXP=bad/' exp.sh > bad.sh
rc=0; sh "$sky/chart.sh" bad.sh "$bench" > "$out" 2> "$out.err" || rc=$?
expect_error "chart, unscored net" "$out" "../runs/bad/cbf-qwerty-d9-x-s1/run/3000.net: no score on ../runs/bench-fake/cubeful.bm"

[ "$fail" = 0 ] && echo "analysis ok"
exit "$fail"
