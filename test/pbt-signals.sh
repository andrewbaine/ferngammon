#!/bin/sh
# If kill 0 regresses, it must fail this test, not kill make or its caller.
set -eu
if [ "${1:-}" != isolated ]; then
    exec ./build/test-session sh "$0" isolated
fi
dir=$(mktemp -d)
pbt=''
sentinel=''
cleanup() {
    trap '' INT TERM
    if [ -n "$pbt" ]; then
        kill -TERM "$pbt" 2>/dev/null || :
        wait "$pbt" 2>/dev/null || :
    fi
    if [ -n "$sentinel" ]; then
        kill -TERM "$sentinel" 2>/dev/null || :
        wait "$sentinel" 2>/dev/null || :
    fi
    rm -rf "$dir"
}
trap cleanup EXIT
trap 'echo "pbt signalled its caller" >&2; exit 1' INT TERM
export FERN_TEST_DIR="$dir"
cat > "$dir/fern" <<'FAKE'
#!/bin/sh
trap 'echo stopped >> "$FERN_TEST_DIR/stopped"; exit 143' TERM
echo "$$" >> "$FERN_TEST_DIR/ready"
while :; do sleep 1; done
FAKE
chmod +x "$dir/fern"
touch "$dir/reference.net"
cat > "$dir/config" <<CONF
FERN=$dir/fern
reference=$dir/reference.net
members=2
parallel=2
generations=1
interval=1
CONF
# An unrelated process in the same group must survive too.
sleep 120 & sentinel=$!
sh tools/pbt.sh "$dir/pop" "$dir/config" > "$dir/pbt.log" 2>&1 & pbt=$!
tries=0
until [ -f "$dir/ready" ] && [ "$(wc -l < "$dir/ready")" -eq 2 ]; do
    if ! kill -0 "$pbt" 2>/dev/null || [ "$tries" -ge 200 ]; then
        echo 'pbt workers did not start' >&2
        exit 1
    fi
    tries=$((tries + 1))
    sleep 0.05
done
kill -TERM "$pbt"
tries=0
while kill -0 "$pbt" 2>/dev/null; do
    if [ "$tries" -ge 200 ]; then
        echo 'pbt did not cancel its workers' >&2
        exit 1
    fi
    tries=$((tries + 1))
    sleep 0.05
done
status=0
wait "$pbt" || status=$?
pbt=
test "$status" -eq 143
kill -0 "$sentinel"
test "$(wc -l < "$dir/stopped")" -eq 2
while IFS= read -r worker; do
    if kill -0 "$worker" 2>/dev/null; then
        echo "pbt left worker $worker running" >&2
        exit 1
    fi
done < "$dir/ready"
echo 'pbt signals ok'
