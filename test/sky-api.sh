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

[ "$fail" = 0 ] && echo "sky-api ok"
exit "$fail"
