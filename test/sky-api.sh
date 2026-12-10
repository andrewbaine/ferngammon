#!/bin/sh
# tools/sky/api.sh's sky_api_home, with stand-ins for pgrep, lsof and sky:
# it starts a missing server from $HOME, restarts one whose cwd is gone,
# and leaves alone one whose cwd still exists.
set -eu
top=$PWD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail=0
no() { echo "sky-api: $*"; fail=1; }

mkdir -p "$tmp/bin" "$tmp/home" "$tmp/tree" "$tmp/work"
# The server's pid and cwd come from $PID and $CWD; sky logs each call
# with the directory it was run from.
printf '#!/bin/sh\n[ -n "$PID" ] && echo "$PID"\n' > "$tmp/bin/pgrep"
printf '#!/bin/sh\necho "p$PID"; echo fcwd; echo "n$CWD"\n' > "$tmp/bin/lsof"
printf '#!/bin/sh\necho "$PWD: sky $*" >> "$SKYLOG"\n' > "$tmp/bin/sky"
chmod +x "$tmp/bin/pgrep" "$tmp/bin/lsof" "$tmp/bin/sky"

# Runs sky_api_home from $tmp/work, as a launch script runs from its
# worktree, with the server $1 in directory $2; prints its messages.
home() {
    : > "$tmp/sky.log"
    (cd "$tmp/work" && HOME=$tmp/home PATH="$tmp/bin:$PATH" \
        SKYLOG=$tmp/sky.log PID=$1 CWD=$2 \
        sh -c ". '$top/tools/sky/api.sh' && sky_api_home" 2>&1)
}

out=$(home "" "") || no "no server: failed: $out"
[ "$(cat "$tmp/sky.log")" = "$tmp/home: sky api start" ] ||
    no "no server: not started from home: $(cat "$tmp/sky.log")"
echo "$out" | grep -q 'no server; starting it' || no "no server: unsaid: $out"

out=$(home 42 "$tmp/home") || no "server at home: failed: $out"
[ ! -s "$tmp/sky.log" ] || no "server at home: touched: $(cat "$tmp/sky.log")"
[ -z "$out" ] || no "server at home: said: $out"

for cwd in "$tmp/gone" "$tmp/trash/.aoe-trash/w" "$tmp/tree (deleted)"; do
    out=$(home 42 "$cwd") || no "$cwd: failed: $out"
    printf 'sky api stop\n%s: sky api start\n' "$tmp/home" > "$tmp/want"
    sed "s|^$tmp/work: ||" "$tmp/sky.log" | diff "$tmp/want" - > /dev/null ||
        no "$cwd: not restarted from home: $(cat "$tmp/sky.log")"
    echo "$out" | grep -q 'server 42 has lost its cwd' ||
        no "$cwd: restart unsaid: $out"
done
mkdir -p "$tmp/trash/.aoe-trash/w"
out=$(home 42 "$tmp/trash/.aoe-trash/w") || no "trash: failed: $out"
grep -q 'sky api stop' "$tmp/sky.log" || no "cwd in .aoe-trash not restarted"

out=$(home 42 "$tmp/tree") || no "server in a worktree: failed: $out"
[ ! -s "$tmp/sky.log" ] ||
    no "server in a live worktree: touched: $(cat "$tmp/sky.log")"
echo "$out" | grep -q "runs from $tmp/tree, which may not last" ||
    no "server in a worktree: unwarned: $out"

[ "$fail" = 0 ] && echo "sky-api ok"
exit "$fail"
