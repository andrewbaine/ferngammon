#!/bin/sh
# Population based training of the learning rates (Jaderberg et al., 2017),
# driving fern from outside. A population of runs trains in step, a
# generation at a time. After each generation every member plays a match
# against a fixed reference net. The worst members then take a copy of a
# better member's weights and rates and perturb the rates. What comes out is
# a schedule: the rates along the best final member's line of descent.
#
#   tools/pbt.sh <dir> <conf>   a new population, configured by <conf>
#   tools/pbt.sh <dir>          continue it, or print its schedule if done
#
# <conf> is a shell file of settings; jobs/pbt-tpd128.conf is an example and
# lists them all. setup makes generation 0's nets; training, such as the
# optimizer and batch, applies to every generation, since later ones load
# their parent's net and start a new run from it. An optimizer's moments
# start afresh each generation. It is copied to <dir>/pbt.conf, which is what is read from
# then on: raise generations there to go on. Run from a worktree, with
# build/fern built, and put <dir> under ../runs.
#
# Each generation g lives in <dir>/gNNN:
#
#   plan.tsv     member, parent, rates, how (init, continue or exploit)
#   mMM/         the member's fern run: config.json, latest.net, <games>.net
#   mMM.fern     the script that trained it, and mMM.log its output
#   mMM.fit      its match against the reference: ppg and standard error,
#                or "fail" if training diverged
#   results.tsv  written once every member has its fitness
#
# <dir>/lineage.tsv has a row per member per generation, with the rms TD
# error and the mean and max step (how far an update moved V(s), as a
# fraction of the error) over its last checkpoint interval, and
# <dir>/schedule.tsv the winner's line. A member is trained once its
# <games>.net exists, so an interrupted population continues where it
# stopped: a member cut off mid-generation starts that generation again.
set -eu

usage() {
    echo "usage: tools/pbt.sh <dir> [<conf>]" >&2
    exit 2
}
[ $# -ge 1 ] && [ $# -le 2 ] || usage
dir=$1

stamp() { date +%Y-%m-%dT%H:%M:%S%z; }
say() { echo "$(stamp) $*"; }
die() {
    echo "$(stamp) pbt: $*" >&2
    exit 1
}

if [ $# -eq 2 ]; then
    [ -f "$2" ] || die "$2: no such file"
    if [ -e "$dir" ]; then
        cmp -s "$2" "$dir/pbt.conf" ||
            die "$dir exists with another configuration; run tools/pbt.sh $dir"
    else
        mkdir -p "$dir"
        cp "$2" "$dir/pbt.conf"
    fi
fi
[ -f "$dir/pbt.conf" ] || die "$dir/pbt.conf: missing; give a configuration"

# Defaults, then the population's own settings.
FERN=./build/fern
setup=''
training=''
rates=2
alpha_lo=0.0005
alpha_hi=0.02
members=8
generations=10
interval=25000
threads=2
parallel=
reference=
match_games=2000
match_threads=
truncation=25
resample=0.25
seed=1
. "$dir/pbt.conf"
parallel=${parallel:-$members}
match_threads=${match_threads:-$threads}

[ -x "$FERN" ] || die "$FERN: not built"
[ -n "$reference" ] || die "reference: set it to a net of the same rules"
[ -f "$reference" ] || die "$reference: no such file"
[ "$members" -ge 2 ] || die "members: at least 2"
[ "$parallel" -ge 1 ] || die "parallel: at least 1"

# Own only the workers we started, not the caller's process group. Each
# worker forwards TERM to its one fern process and waits for its checkpoint.
pids=
stop_children() {
    trap '' INT TERM
    for p in $pids; do kill -TERM "$p" 2>/dev/null || :; done
    for p in $pids; do wait "$p" 2>/dev/null || :; done
    exit "$1"
}
launching=0
parent_signal=0
signal_parent() {
    parent_signal=$1
    [ "$launching" -ne 0 ] || stop_children "$parent_signal"
}
trap 'signal_parent 130' INT
trap 'signal_parent 143' TERM

# A trap may run between launching fern and assigning $!, so remember the
# signal as well as forwarding it. No live child is hidden in a pipeline
# or command substitution.
worker_signal=0
worker_pid=
signal_worker() {
    worker_signal=$1
    if [ -n "$worker_pid" ]; then
        kill -TERM "$worker_pid" 2>/dev/null || :
    fi
}
run_fern() {
    [ "$worker_signal" -eq 0 ] || exit "$worker_signal"
    sh -c 'exec "$1" "$2" > "$3" 2>&1' fern "$FERN" "$1" "$2" &
    worker_pid=$!
    if [ "$worker_signal" -ne 0 ]; then
        kill -TERM "$worker_pid" 2>/dev/null || :
    fi
    fern_status=0
    wait "$worker_pid" 2>/dev/null || fern_status=$?
    if [ "$worker_signal" -ne 0 ]; then
        kill -TERM "$worker_pid" 2>/dev/null || :
        wait "$worker_pid" 2>/dev/null || :
        worker_pid=
        exit "$worker_signal"
    fi
    worker_pid=
    return "$fern_status"
}

gname() { printf 'g%03d' "$1"; }
mname() { printf 'm%02d' "$1"; }

# rates for a member of generation 0, log-uniform between the bounds.
initial_rates() {
    awk -v seed="$1" -v n="$rates" -v lo="$alpha_lo" -v hi="$alpha_hi" '
        BEGIN {
            srand(seed)
            for (k = 1; k <= n; k++) {
                a = exp(log(lo) + rand() * (log(hi) - log(lo)))
                printf "%s%.4g", (k > 1 ? "," : ""), a
            }
            printf "\n"
        }'
}

plan_first() {
    gd=$dir/$(gname 0)
    mkdir -p "$gd"
    m=0
    : > "$gd/plan.tmp"
    while [ $m -lt "$members" ]; do
        a=$(initial_rates $((seed * 1000 + m)))
        [ -n "$a" ] || die "cannot draw the starting rates"
        printf '%s\t-\t%s\tinit\n' "$(mname $m)" "$a" >> "$gd/plan.tmp"
        m=$((m + 1))
    done
    mv "$gd/plan.tmp" "$gd/plan.tsv"
}

# The plan of generation g from the results of g - 1. Members are ranked
# by ppg; the bottom truncation percent, and any member that diverged, copy
# a member of the top truncation percent and perturb its rates: each rate
# times 0.8 or 1.25, or with probability resample drawn afresh. The rest
# continue as they are.
plan_next() {
    g=$1
    prev=$dir/$(gname $((g - 1)))
    gd=$dir/$(gname "$g")
    mkdir -p "$gd"
    # member, ppg, rates, status
    awk -F '\t' 'NR == FNR { r[$1] = $3; next }
                 { printf "%s\t%s\t%s\t%s\n", $1, $2, r[$1], $4 }' \
        "$prev/plan.tsv" "$prev/results.tsv" |
        awk -F '\t' -v seed="$((seed * 1000003 + g))" -v trunc="$truncation" \
            -v resample="$resample" -v lo="$alpha_lo" -v hi="$alpha_hi" '
        function perturb(list,    n, k, x, out, a) {
            n = split(list, x, ",")
            out = ""
            for (k = 1; k <= n; k++) {
                if (rand() < resample)
                    a = exp(log(lo) + rand() * (log(hi) - log(lo)))
                else
                    a = x[k] * ((rand() < 0.5) ? 0.8 : 1.25)
                if (a > 1)
                    a = 1
                out = out (k > 1 ? "," : "") sprintf("%.4g", a)
            }
            return out
        }
        {
            name[NR] = $1; alpha[NR] = $3; fail[NR] = ($4 != "ok")
            fit[NR] = fail[NR] ? -1e9 : $2 + 0
        }
        END {
            n = NR
            srand(seed)
            for (i = 1; i <= n; i++)
                ord[i] = i
            for (i = 2; i <= n; i++) # insertion sort: stable, best first
                for (j = i; j > 1 && fit[ord[j]] > fit[ord[j - 1]]; j--) {
                    t = ord[j]; ord[j] = ord[j - 1]; ord[j - 1] = t
                }
            k = int(n * trunc / 100 + 0.5)
            if (k < 1)
                k = 1
            top = 0
            for (r = 1; r <= k; r++)
                if (!fail[ord[r]])
                    top++
            if (top == 0) {
                print "every top member diverged" > "/dev/stderr"
                exit 1
            }
            for (i = 1; i <= n; i++) {
                for (r = 1; ord[r] != i; r++)
                    ;
                if (r > n - k || fail[i]) {
                    p = ord[1 + int(rand() * top)]
                    printf "%s\t%s\t%s\texploit\n", name[i], name[p], perturb(alpha[p])
                } else {
                    printf "%s\t%s\t%s\tcontinue\n", name[i], name[i], alpha[i]
                }
            }
        }' > "$gd/plan.tmp" || die "$(gname "$g"): no member to copy"
    mv "$gd/plan.tmp" "$gd/plan.tsv"
}

# Trains one member through generation g, unless it already has been.
train_member() {
    g=$1
    mm=$2
    gd=$dir/$(gname "$g")
    md=$gd/$mm
    target=$(((g + 1) * interval))
    [ -f "$md/$target.net" ] && return 0
    grep -qs fail "$gd/$mm.fit" && return 0
    rm -rf "$md" "$gd/$mm.fit"
    line=$(awk -F '\t' -v m="$mm" '$1 == m' "$gd/plan.tsv")
    parent=$(echo "$line" | cut -f 2)
    alpha=$(echo "$line" | cut -f 3)
    m=${mm#m}
    m=${m#0}
    {
        if [ "$g" -eq 0 ]; then
            echo "$setup"
        else
            echo "load weights $dir/$(gname $((g - 1)))/$parent/latest.net"
        fi
        echo "$training"
        echo "set alpha $alpha"
        echo "set seed $((seed * 1000000 + g * 1000 + m))"
        echo "set episodes $target"
        echo "set checkpoint-every $interval"
        echo "set threads $threads"
        echo "set checkpoints $md"
        echo "train"
    } > "$gd/$mm.fern"
    # The subshell keeps the shell's own "Abort trap" report out of sight;
    # the log says why.
    if run_fern "$gd/$mm.fern" "$gd/$mm.log" &&
        [ -f "$md/$target.net" ]; then
        return 0
    fi
    # Divergence aborts fern; anything else is not the member's fault.
    if grep -q "training diverged" "$gd/$mm.log"; then
        echo fail > "$gd/$mm.fit"
        say "$(gname "$g") $mm: diverged at rates $alpha"
        return 0
    fi
    say "$(gname "$g") $mm: fern failed; see $gd/$mm.log"
    return 1
}

# Plays one member against the reference. Every member of a generation
# gets the same dice, so their scores differ by skill and not by luck.
evaluate_member() {
    g=$1
    mm=$2
    gd=$dir/$(gname "$g")
    [ -f "$gd/$mm.fit" ] && return 0
    printf 'set seed %s\nset threads %s\nmatch %s %s %s\n' \
        "$((seed * 7919 + g))" "$match_threads" "$gd/$mm/latest.net" \
        "$reference" "$match_games" > "$gd/$mm.match.fern"
    if ! run_fern "$gd/$mm.match.fern" "$gd/$mm.match.log"; then
        say "$(gname "$g") $mm: match failed; see $gd/$mm.match.log"
        return 1
    fi
    sed -n 's/.* ppg \([-+0-9.]*\)  se \([0-9.]*\) .*/\1 \2/p' \
        "$gd/$mm.match.log" > "$gd/$mm.fit.tmp"
    [ -s "$gd/$mm.fit.tmp" ] || {
        say "$(gname "$g") $mm: cannot read the match: $gd/$mm.match.log"
        return 1
    }
    mv "$gd/$mm.fit.tmp" "$gd/$mm.fit"
}

# Runs a function over every member, parallel at a time; false if any
# call failed.
each_member() {
    fn=$1
    g=$2
    status=0
    m=0
    while [ $m -lt "$members" ]; do
        pids=
        b=0
        while [ $b -lt "$parallel" ] && [ $m -lt "$members" ]; do
            launching=1
            (
                worker_pid=
                worker_signal=0
                trap 'signal_worker 130' INT
                trap 'signal_worker 143' TERM
                job_status=0
                $fn "$g" "$(mname $m)" || job_status=$?
                [ "$worker_signal" -eq 0 ] || exit "$worker_signal"
                exit "$job_status"
            ) &
            pids="$pids $!"
            launching=0
            [ "$parent_signal" -eq 0 ] || stop_children "$parent_signal"
            m=$((m + 1))
            b=$((b + 1))
        done
        for p in $pids; do
            wait "$p" || status=1
            pids=${pids#*"$p"}
        done
        pids=
    done
    return $status
}

# The training measures of a member's generation, from its log: the TD
# error and the step (how far an update moved V(s), as a fraction of the
# error) over the last checkpoint interval, or over the updates before it
# diverged. "- - -" if the log has none.
measures() {
    sed -n -e 's/.*  td \([0-9.]*\)  step \([-0-9.]*\) max \([-0-9.]*\)$/\1 \2 \3/p' \
        -e 's/.*diverged.*: td rms \([-0-9.a-z]*\), step mean \([-0-9.a-z]*\) max \([-0-9.a-z]*\);.*/\1 \2 \3/p' \
        "$1" | tail -1 | grep . || echo "- - -"
}

collect() {
    g=$1
    gd=$dir/$(gname "$g")
    games=$(((g + 1) * interval))
    : > "$gd/results.tmp"
    : > "$gd/measures.tmp"
    m=0
    while [ $m -lt "$members" ]; do
        mm=$(mname $m)
        printf '%s\t%s\n' "$mm" "$(measures "$gd/$mm.log" | tr ' ' '\t')" \
            >> "$gd/measures.tmp"
        read -r ppg se < "$gd/$mm.fit" || :
        if [ "$ppg" = fail ]; then
            printf '%s\t-\t-\tfail\n' "$mm" >> "$gd/results.tmp"
        else
            printf '%s\t%s\t%s\tok\n' "$mm" "$ppg" "$se" >> "$gd/results.tmp"
        fi
        m=$((m + 1))
    done
    [ -f "$dir/lineage.tsv" ] ||
        printf 'gen\tmember\tparent\thow\talpha\tgames\tppg\tse\tstatus\ttd\tstep\tstep_max\n' \
            > "$dir/lineage.tsv"
    # A population begun before the measures were recorded keeps its
    # columns.
    extra=0
    head -1 "$dir/lineage.tsv" | grep -q 'step_max' && extra=1
    # Replace this generation rather than append: a signal after publishing
    # lineage but before results.tsv must be safe to repeat on restart.
    awk -F '\t' -v g="$g" 'NR == 1 || $1 != g' "$dir/lineage.tsv" \
        > "$dir/lineage.tmp"
    awk -F '\t' -v g="$g" -v games="$games" -v extra=$extra '
        FILENAME == ARGV[1] { p[$1] = $2; a[$1] = $3; h[$1] = $4; next }
        FILENAME == ARGV[2] { m[$1] = "\t" $2 "\t" $3 "\t" $4; next }
        { printf "%d\t%s\t%s\t%s\t%s\t%d\t%s\t%s\t%s%s\n",
                 g, $1, p[$1], h[$1], a[$1], games, $2, $3, $4,
                 extra ? m[$1] : "" }' \
        "$gd/plan.tsv" "$gd/measures.tmp" "$gd/results.tmp" \
        >> "$dir/lineage.tmp"
    mv "$dir/lineage.tmp" "$dir/lineage.tsv"
    rm -f "$gd/measures.tmp"
    mv "$gd/results.tmp" "$gd/results.tsv"
    best=$(sort -t "$(printf '\t')" -k4,4r -k2,2gr "$gd/results.tsv" | head -1)
    say "$(gname "$g") done at $games games: best $(echo "$best" | cut -f 1)" \
        "ppg $(echo "$best" | cut -f 2) se $(echo "$best" | cut -f 3)," \
        "$(grep -c 'fail$' "$gd/results.tsv" || :) diverged"
}

# The best member of the last generation and its ancestors, oldest first.
schedule() {
    last=$(($1 - 1))
    gd=$dir/$(gname $last)
    mm=$(grep 'ok$' "$gd/results.tsv" | sort -t "$(printf '\t')" -k2,2gr |
        head -1 | cut -f 1)
    [ -n "$mm" ] || die "no member of $(gname $last) survived"
    g=$last
    : > "$dir/schedule.tmp"
    while [ "$g" -ge 0 ]; do
        awk -F '\t' -v g="$g" -v m="$mm" '$1 == g && $2 == m' \
            "$dir/lineage.tsv" >> "$dir/schedule.tmp"
        parent=$(awk -F '\t' -v m="$mm" '$1 == m { print $2 }' \
            "$dir/$(gname "$g")/plan.tsv")
        mm=$parent
        g=$((g - 1))
    done
    {
        head -1 "$dir/lineage.tsv"
        sort -t "$(printf '\t')" -k1,1n "$dir/schedule.tmp"
    } > "$dir/schedule.tsv"
    rm -f "$dir/schedule.tmp"
    say "the line of $(gname $last) $(tail -1 "$dir/schedule.tsv" | cut -f 2)," \
        "in $dir/schedule.tsv:"
    column -t -s "$(printf '\t')" "$dir/schedule.tsv" 2>/dev/null ||
        cat "$dir/schedule.tsv"
}

say "population $dir: $members members, $generations generations of" \
    "$interval games, $rates rates in [$alpha_lo, $alpha_hi]," \
    "fitness against $reference over $match_games games"
g=0
while [ $g -lt "$generations" ]; do
    gd=$dir/$(gname $g)
    if [ ! -f "$gd/results.tsv" ]; then
        if [ ! -f "$gd/plan.tsv" ]; then
            if [ $g -eq 0 ]; then plan_first; else plan_next $g; fi
        fi
        say "$(gname "$g"): training to $(((g + 1) * interval)) games"
        each_member train_member "$g" || die "$(gname "$g"): training failed"
        each_member evaluate_member "$g" ||
            die "$(gname "$g"): evaluation failed"
        collect "$g"
    fi
    g=$((g + 1))
done
schedule "$generations"
