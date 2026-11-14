#!/bin/sh
# bearoff-probe (test/bearoff_probe.c) on a cloud VM, against a database in
# s3://fern-runs/bearoff/: tools/sky/bearoff-probe.yaml runs it. The
# database is copied to the VM's local NVMe disk, like the laptop's SSD,
# when there is one. It runs on a Mac too, for testing.
#
#   RULES     the database, s3://fern-runs/bearoff/<rules>-15-6.db
#   NET       the net, a key in the bucket, as reference/tpd128-1000000.net
#   STOP, THROUGH, SEED   bearoff-probe's games and seed
#
# The output is s3://fern-runs/bearoff/probe/<rules>.out.
set -eu

: "${RULES:?}" "${NET:?}"
BUCKET=${BUCKET:-s3://fern-runs}
STOP=${STOP:-10000}
THROUGH=${THROUGH:-3000}
SEED=${SEED:-1}
DB=$RULES-15-6.db
CPUS=$(nproc --all 2>/dev/null || sysctl -n hw.ncpu)

stamp() { date -u +%Y-%m-%dT%H:%M:%SZ; }
say() { echo "$(stamp) probe $RULES: $*"; }

# A local NVMe disk, unformatted on a new VM: format and mount it.
D=${WORK:-$HOME/fern-probe}
if [ -z "${WORK:-}" ] && [ -b /dev/nvme1n1 ] && ! mount | grep -q nvme1n1; then
    sudo mkfs.ext4 -q -F /dev/nvme1n1
    sudo mkdir -p /mnt/nvme
    sudo mount /dev/nvme1n1 /mnt/nvme
    sudo chown "$(id -u):$(id -g)" /mnt/nvme
    D=/mnt/nvme/fern-probe
fi
mkdir -p "$D"

make -j"$CPUS" build/bearoff-probe > /dev/null
[ -f "$D/$DB" ] || aws s3 cp "$BUCKET/bearoff/$DB" "$D/$DB" --only-show-errors
aws s3 cp "$BUCKET/$NET" "$D/net.net" --only-show-errors
{
    echo "machine $(uname -m), $CPUS cpus,$(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2), $(free -g 2>/dev/null | awk '/^Mem:/ {print $2 " GB"}'), disk $(df -h "$D" | awk 'NR == 2 {print $1}')"
    echo "commit ${COMMIT:-unknown}"
    echo "net $NET"
} > "$D/$RULES.out"
say "probing $DB, $STOP stop games, $THROUGH through"
status=0
./build/bearoff-probe "$D/$DB" "$D/net.net" "$STOP" "$THROUGH" "$SEED" \
    >> "$D/$RULES.out" 2>&1 || status=$?
aws s3 cp "$D/$RULES.out" "$BUCKET/bearoff/probe/$RULES.out" --only-show-errors
tail -n 1 "$D/$RULES.out"
[ "$status" -eq 0 ] || { say "bearoff-probe stopped with status $status"; exit 1; }
