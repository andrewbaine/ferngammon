#!/bin/sh
# Times fern's training on this machine, by backup, cube and threads, with
# fern's bench (random weights, so only the speed means anything), and
# copies the table to s3://fern-runs/bench/<name>.tsv. tools/sky/bench.yaml
# runs it on a VM; it runs on a Mac too.
#
#   HIDDEN, ENCODING   the net (default 256,256 tesauro)
#   NAME               the table's name (default instance type or hostname)
#   THREADS            the thread counts to try (default 1 2 4 ... up to
#                      the CPUs)
set -eu
HIDDEN=${HIDDEN:-256,256}
ENCODING=${ENCODING:-tesauro}
BUCKET=${BUCKET:-s3://fern-runs}
CPUS=$(nproc --all 2>/dev/null || sysctl -n hw.ncpu)
# The instance's type, by IMDSv2, which needs a token first.
imds() {
    tok=$(curl -s -m 2 -X PUT http://169.254.169.254/latest/api/token \
        -H 'X-aws-ec2-metadata-token-ttl-seconds: 60' 2>/dev/null) || return 1
    curl -s -m 2 -H "X-aws-ec2-metadata-token: $tok" \
        http://169.254.169.254/latest/meta-data/instance-type 2>/dev/null
}
[ -n "${NAME:-}" ] || NAME=$(imds || :)
[ -n "$NAME" ] || NAME=$(hostname || :)
if [ -z "$NAME" ]; then
    echo "bench.sh: set NAME for the benchmark table" >&2
    exit 1
fi
if [ -z "${THREADS:-}" ]; then
    THREADS=1
    t=2
    while [ "$t" -le "$CPUS" ]; do
        THREADS="$THREADS $t"
        t=$((t * 2))
    done
    [ "$((t / 2))" -eq "$CPUS" ] || THREADS="$THREADS $CPUS"
fi

make -j"$CPUS" build/fern > /dev/null
out=$(mktemp)
cpu=$(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2 | sed 's/^ //')
printf '# %s, %s cpus, %s, net %s %s\n' "$NAME" "$CPUS" "${cpu:-unknown}" "$HIDDEN" "$ENCODING" > "$out"
printf 'backup\tcube\tthreads\tplies/s\n' >> "$out"
for backup in sampled sextet bellman; do
    case $backup in sampled) plies=40000 ;; sextet) plies=15000 ;; *) plies=5000 ;; esac
    for cube in off on; do
        for th in $THREADS; do
            rate=$(printf 'set hidden %s\nset encoding %s\nset backup %s\nset cube use %s\nbench %s %s\n' \
                "$HIDDEN" "$ENCODING" "$backup" "$cube" "$th" "$plies" |
                ./build/fern | sed -n 's/.* \([0-9]*\) plies\/s.*/\1/p')
            printf '%s\t%s\t%s\t%s\n' "$backup" "$cube" "$th" "$rate" | tee -a "$out"
        done
    done
done
aws s3 cp "$out" "$BUCKET/bench/$NAME.tsv" --only-show-errors || cat "$out"
rm -f "$out"
