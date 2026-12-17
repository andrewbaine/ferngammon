#!/bin/sh
# The ports fern talks to its gnubgs on (src/gnubg.c): two ferns starting
# gnubg at once never give theirs the same one, and a connection that the
# system joins to itself is not taken for gnubg. Either is too rare to wait
# for, so test/gnubg-ports.c, preloaded, makes both certain.
set -eu
skip() {
    echo "gnubg ports skipped: $1"
    exit 0
}
[ "$(uname -s)" = Linux ] || skip 'it preloads a library, as Linux does'
command -v gnubg > /dev/null || skip 'gnubg is not installed'

fern=${FERN:-./build/fern}
dir=$(mktemp -d)
one='' two=''
cleanup() {
    # A fern that is told to stop stops its gnubg, but first waits for it to
    # start, so it must be let go.
    [ -z "${PORTS_GO:-}" ] || touch "$PORTS_GO"
    [ -z "$one" ] || kill "$one" 2> /dev/null || :
    [ -z "$two" ] || kill "$two" 2> /dev/null || :
    wait
    rm -rf "$dir"
}
trap cleanup EXIT
trap 'exit 1' INT TERM
fail() {
    echo "gnubg ports: $1" >&2
    cat "$dir"/*.log "$dir"/*.out >&2 || :
    exit 1
}
# Not -Wpedantic: glibc declares bind and connect in a way that ISO C has no
# match for, so it warns of any definition of them.
${CC:-cc} -std=c11 -Wall -Wextra -shared -fPIC -o "$dir/ports.so" \
    test/gnubg-ports.c -ldl

# Below the ports that Linux gives out, and apart from another run's.
PORTS_BASE=$((20000 + $$ % 150 * 64))
export PORTS_BASE

# play <name>: a match of one thread, so of one gnubg, its log <name>.out.
# For the background, where exec makes $! fern itself, to be stopped.
printf 'set seed 1\nset threads 1\nmatch gnubg pubeval 2\n' > "$dir/script"
play() {
    export LD_PRELOAD="$dir/ports.so"
    exec "$fern" < "$dir/script" > "$dir/$1.out" 2>&1
}
# until_count <n> <what>: waits for n lines of what in the log.
until_count() {
    tries=0
    until [ "$(grep -c "^$2 " "$PORTS_LOG")" -ge "$1" ]; do
        [ "$tries" -lt 600 ] || fail "waited too long for $1 $2"
        tries=$((tries + 1))
        sleep 0.05
    done
}

# Two ferns. The second looks for a port once the first has found its own
# and started gnubg, and while that gnubg has yet to bind it.
export PORTS_LOG="$dir/two.log" PORTS_GO="$dir/two.go"
: > "$PORTS_LOG"
play one & one=$!
until_count 1 listen
play two & two=$!
until_count 2 listen
ports=$(sed -n 's/^listen [0-9]* //p' "$PORTS_LOG" | sort -u | wc -l)
[ "$ports" -eq 2 ] || fail 'two ferns gave their gnubgs one port'
touch "$PORTS_GO"
wait "$one" || fail 'the first of two ferns failed'
one=''
wait "$two" || fail 'the second of two ferns failed'
two=''

# One fern, whose first connection is joined to itself.
export PORTS_LOG="$dir/self.log" PORTS_GO="$dir/self.go" PORTS_SELF=1
: > "$PORTS_LOG"
play self & one=$!
until_count 1 self
touch "$PORTS_GO"
wait "$one" || fail 'fern took a connection to itself for gnubg'
one=''
for k in one two self; do
    grep -q 'match gnubg vs pubeval: .* games 2 ' "$dir/$k.out" ||
        fail "$k: no result"
done
echo 'gnubg ports ok'
