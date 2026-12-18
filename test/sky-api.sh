#!/bin/sh
# tools/sky/api.sh's sky_api_home, with a stand-in for docker: it refuses
# an endpoint with no password, starts the server's container when it is
# not running, leaves a running one alone, and needs no docker in a
# sandbox.
set -eu
top=$PWD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail=0
no() { echo "sky-api: $*"; fail=1; }

mkdir -p "$tmp/bin" "$tmp/nodocker" "$tmp/home/.sky"
# docker answers inspect with $RUNNING and logs every call.
cat > "$tmp/bin/docker" << 'EOF'
#!/bin/sh
echo "docker $*" >> "$DOCKERLOG"
case $1 in inspect) echo "$RUNNING" ;; esac
EOF
chmod +x "$tmp/bin/docker"
for c in sh sed grep head printf git dirname cat; do
    ln -s "$(command -v $c)" "$tmp/nodocker/$c"
done

# Runs sky_api_home with endpoint $1 in the environment ("" for none),
# the container running or not ($2), and PATH $3; prints its messages.
home() {
    : > "$tmp/docker.log"
    (cd "$top" && HOME=$tmp/home PATH=$3 DOCKERLOG=$tmp/docker.log \
        RUNNING=$2 SKYPILOT_API_SERVER_ENDPOINT=$1 \
        sh -c ". '$top/tools/sky/api.sh' && sky_api_home" 2>&1)
}
ok=http://fern:pw@127.0.0.1:46580
with=$tmp/bin:$PATH

if out=$(home http://127.0.0.1:46580 false "$with"); then
    no "no password: not refused"
fi
echo "$out" | grep -q 'not logged in' || no "no password: unsaid: $out"
[ ! -s "$tmp/docker.log" ] || no "no password: docker run"

out=$(home "" false "$with") && no "no endpoint: not refused"

printf 'api_server:\n  endpoint: %s\n' "$ok" > "$tmp/home/.sky/config.yaml"
out=$(home "" true "$with") || no "endpoint in config.yaml: refused: $out"
rm "$tmp/home/.sky/config.yaml"

out=$(home "$ok" true "$with") || no "running: failed: $out"
grep -q 'compose' "$tmp/docker.log" && no "running: restarted"
[ -z "$out" ] || no "running: said: $out"

out=$(home "$ok" false "$with") || no "stopped: failed: $out"
grep -q "compose -f $top/docker/sky-server/compose.yaml up -d" \
    "$tmp/docker.log" || no "stopped: not started: $(cat "$tmp/docker.log")"
echo "$out" | grep -q 'starting the server' || no "stopped: unsaid: $out"

out=$(home "$ok" false "$tmp/nodocker") || no "sandbox: failed: $out"

# check.sh must stream the launch log without dashboard credentials and
# return launch's exit status, even when launch fails.
cat > "$tmp/bin/sky" << 'EOF'
#!/bin/sh
case $1 in
launch)
    echo 'job output: make test'
    echo 'dashboard: http://fern:dummy-secret@127.0.0.1:46580/dashboard/'
    echo 'error: https://fern:another-secret@server/dashboard/' >&2
    exit "$LAUNCH_STATUS"
    ;;
down) echo 'down' >> "$SKYLOG" ;;
*) exit 99 ;;
esac
EOF
chmod +x "$tmp/bin/sky"
for expected in 0 7; do
    : > "$tmp/sky.log"
    status=0
    out=$(HOME=$tmp/home PATH=$with DOCKERLOG=$tmp/docker.log RUNNING=true \
        SKYPILOT_API_SERVER_ENDPOINT=$ok SKYLOG=$tmp/sky.log \
        LAUNCH_STATUS=$expected KEEP= sh tools/sky/check.sh asan 2>&1) || status=$?
    [ "$status" = "$expected" ] || no "check: exit $status, expected $expected"
    echo "$out" | grep -q 'job output: make test' || no "check: missing job log"
    echo "$out" | grep -q 'dashboard: http://127.0.0.1:46580/dashboard/' ||
        no "check: missing sanitized dashboard"
    echo "$out" | grep -q 'error: https://server/dashboard/' ||
        no "check: missing sanitized stderr"
    echo "$out" | grep -q 'secret' && no "check: exposed credentials"
    echo "$out" | grep -q "status $expected in" || no "check: missing status log"
    grep -qx down "$tmp/sky.log" || no "check: no cluster cleanup"
done

[ "$fail" = 0 ] && echo "sky-api ok"
exit "$fail"
