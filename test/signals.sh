#!/bin/sh
# Only signal children owned by this test, never a process group.
set -eu
fern=${FERN:-./build/fern}
dir=$(mktemp -d)
child=
cleanup() {
    if [ -n "$child" ]; then
        kill -TERM "$child" 2>/dev/null || :
        wait "$child" 2>/dev/null || :
    fi
    rm -rf "$dir"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# Poll until the command succeeds, patience times 0.05 s apart: 20 s unless
# a wait known to be slow sets more. Its errors are dropped: a job started
# with "> file &" may not have made its file when the first poll runs.
patience=400
await() {
    tries=0
    until "$@" 2>/dev/null; do
        if ! kill -0 "$child" 2>/dev/null || [ "$tries" -ge "$patience" ]
        then
            echo "child did not become ready: $*" >&2
            exit 1
        fi
        tries=$((tries + 1))
        sleep 0.05
    done
}
stop_child() {
    signal=$1 expected=$2
    kill -"$signal" "$child"
    tries=0
    while kill -0 "$child" 2>/dev/null; do
        if [ "$tries" -ge 400 ]; then
            kill -KILL "$child" 2>/dev/null || :
            wait "$child" 2>/dev/null || :
            child=
            echo "child ignored $signal" >&2
            exit 1
        fi
        tries=$((tries + 1))
        sleep 0.05
    done
    status=0
    wait "$child" || status=$?
    child=
    if [ "$status" -ne "$expected" ]; then
        echo "signal $signal: expected exit $expected, got $status" >&2
        exit 1
    fi
}

# Training checkpoints even an unfinished first game, and does not execute
# the following command. Reuse that checkpoint for the other jobs.
printf 'set hidden 16\nset activation relu\nset encoding tesauro\nset backup sampled\nset seed 1\nset threads 2\nset episodes 10000000\nset checkpoint-every 10000000\nset checkpoints %s/run\ntrain\nsave weights %s/after-train.net\n' "$dir" "$dir" > "$dir/train.fern"
"$fern" "$dir/train.fern" > "$dir/train.out" 2> "$dir/train.err" & child=$!
await grep -q 'training to 10000000 games' "$dir/train.out"
stop_child TERM 143
test -s "$dir/run/latest.net"
test ! -e "$dir/after-train.net"
grep -q 'stopped by signal' "$dir/train.out"

sample_started() {
    set -- "$dir"/sample.bm.tmp.*
    test -f "$1"
}
printf 'load weights %s/run/latest.net\nset threads 2\nset sample ply 0\nsample 10000000 %s/sample.bm\nsave weights %s/after-sample.net\n' "$dir" "$dir" "$dir" > "$dir/sample.fern"
"$fern" "$dir/sample.fern" > "$dir/sample.out" 2> "$dir/sample.err" & child=$!
await sample_started
sleep 0.1
stop_child TERM 143
test ! -e "$dir/sample.bm"
test ! -e "$dir/sample.bm.games"
test ! -e "$dir/after-sample.net"
for f in "$dir"/sample.bm.tmp.* "$dir"/sample.bm.games.tmp.*; do
    test ! -e "$f"
done

printf 'load weights %s/run/latest.net\nset threads 2\nmatch %s/run/latest.net %s/run/latest.net 10000000\nsave weights %s/after-match.net\n' "$dir" "$dir" "$dir" "$dir" > "$dir/match.fern"
"$fern" "$dir/match.fern" > "$dir/match.out" 2> "$dir/match.err" & child=$!
await grep -q 'loaded ' "$dir/match.out"
sleep 0.1
stop_child TERM 143
test ! -e "$dir/after-match.net"

# --exec also returns a signal status, including Ctrl-C in a script. Wait
# for the log line: a background job starts with SIGINT ignored until fern
# installs its handler, which a sanitizer build is slow to reach.
"$fern" --exec resume "$dir/run" > "$dir/exec.out" 2> "$dir/exec.err" &
child=$!
await grep -q 'training to 10000000 games' "$dir/exec.out"
stop_child INT 130
grep -q 'stopped by signal' "$dir/exec.out"

# gui serves the page and runs the page's commands, sending back what they
# printed and each board drawn; a signal stops it, and the command after it
# in the script never runs. quit at the page quits fern.
if command -v curl > /dev/null; then
    unset FERN_GUI_HTML
    printf 'gui 0\nsave weights %s/after-gui.net\n' "$dir" > "$dir/gui.fern"
    "$fern" "$dir/gui.fern" > "$dir/gui.out" 2> "$dir/gui.err" & child=$!
    await grep -q 'gui at http://127.0.0.1:[0-9]*/$' "$dir/gui.out"
    url=$(sed -n 's|.*gui at \(http://[^ ]*\)$|\1|p' "$dir/gui.out")
    curl -sf "$url" | grep -q '<svg id="board"'
    curl -sf "${url}?pos=4HPwATDgc%2FABMA&match=cAkAAAAAAAAA" |
        grep -q '<svg id="board"'
    curl -sf "${url}state" > "$dir/gui.state"
    grep -q '"prompt":"(No game) ".*"id":"4HPwATDgc/ABMA","game":false' \
        "$dir/gui.state"
    # The quiz's list ends every answer, null with no quiz offered.
    grep -q '"game":false[^}]*},"quiz":null}$' "$dir/gui.state"
    # The server's start id, by which the page knows fern restarted: the
    # same while it runs, another in another fern.
    server=$(sed -n 's/^{"ok":true,"server":"\([^"]*\)",.*/\1/p' \
        "$dir/gui.state")
    test -n "$server"
    curl -sf "${url}state" | grep -Fq "\"server\":\"$server\""
    curl -sf -d 'set seed 3' "${url}command" > /dev/null
    curl -sf -d 'new game' "${url}command" > "$dir/gui.new"
    grep -q '"frames":\[{"text":"fern rolls 2, [^,]* rolls 5.\\n","board":{"id":"4HPwATDgc/ABMA","game":true' \
        "$dir/gui.new"
    grep -q '"dice":\[5,2\]' "$dir/gui.new"
    grep -q '"matchid":"cIkKAAAAAAAA","phase":"rolled"' "$dir/gui.new"
    grep -q ',"quiz":null}$' "$dir/gui.new"
    curl -sf -d '13/8 13/11' "${url}command" > "$dir/gui.move"
    grep -q '"text":"fern moves [^"]*\\n"' "$dir/gui.move"
    curl -sf -d 'roll' "${url}command" | grep -q '"text":"You have already rolled the dice.\\n"'
    curl -sf -d 'bogus' "${url}command" | grep -q '"text":"unknown command; try help\\n"'
    test "$(curl -s -o /dev/null -w '%{http_code}' "${url}nope")" = 404
    test "$(curl -s -o /dev/null -w '%{http_code}' -d x "$url")" = 405
    # Another site, or a hostname rebound to 127.0.0.1, is refused; the
    # page's own origin, by either name, is not.
    port=${url#http://127.0.0.1:}
    port=${port%/}
    curl -sf -H "Origin: http://127.0.0.1:$port" -d 'set seed 3' \
        "${url}command" > /dev/null
    curl -sf -H "Host: localhost:$port" -H "Origin: http://localhost:$port" \
        "${url}state" > /dev/null
    test "$(curl -s -o "$dir/body" -w '%{http_code}' \
        -H 'Origin: http://evil.example' \
        -d "save weights $dir/after-gui.net" "${url}command")" = 403
    grep -qx 'forbidden: requests from other sites are refused' "$dir/body"
    test "$(curl -s -o /dev/null -w '%{http_code}' -H 'Origin: null' \
        -d 'set seed 3' "${url}command")" = 403
    test "$(curl -s -o "$dir/body" -w '%{http_code}' \
        -H 'Host: evil.example' \
        -d "save weights $dir/after-gui.net" "${url}command")" = 403
    grep -qx "forbidden: the Host must be 127.0.0.1 or localhost, at fern's port" \
        "$dir/body"
    test "$(curl -s -o /dev/null -w '%{http_code}' \
        -H "Host: evil.example:$port" "$url")" = 403
    stop_child INT 130
    test ! -e "$dir/after-gui.net"
    test ! -s "$dir/gui.err"

    printf 'gui 0\nsave weights %s/after-quit.net\n' "$dir" > "$dir/quit.fern"
    page="$dir/editable page.html"
    cp src/gui.html "$page"
    FERN_GUI_HTML="$page" "$fern" "$dir/quit.fern" > "$dir/quit.out" 2>&1 &
    child=$!
    await grep -q 'gui at' "$dir/quit.out"
    url=$(sed -n 's|.*gui at \(http://[^ ]*\)$|\1|p' "$dir/quit.out")
    grep -Fq "gui: reading $page on each GET /" "$dir/quit.out"
    curl -sf -d 'new game' "${url}command" > /dev/null
    curl -sf "${url}state" > "$dir/before"
    grep -q '"game":true' "$dir/before"
    grep -q '"server":"[^"]' "$dir/before"
    if grep -Fq "\"server\":\"$server\"" "$dir/before"; then
        echo "a second fern has the first's server id" >&2
        exit 1
    fi
    curl -sf "$url" > "$dir/body"
    cmp "$page" "$dir/body"
    rm "$page"
    test "$(curl -s -o "$dir/body" -w '%{http_code}' "$url")" = 500
    grep -qx 'cannot read FERN_GUI_HTML' "$dir/body"
    printf '<p>edited</p>\n' > "$page"
    curl -sf "$url" > "$dir/body"
    cmp "$page" "$dir/body"
    curl -sf "${url}state" > "$dir/after"
    cmp "$dir/before" "$dir/after"
    curl -sf -d 'quit' "${url}command" | grep -q '"quit":true'
    wait "$child"
    child=
    test ! -e "$dir/after-quit.net"
fi

# While a command waits for the quiz's judging, gui says so in /state, with
# what the command has drawn and printed so far, refuses a second command,
# and ends the wait on POST /stop or a signal. The wait is
# for one play at 4-ply, after the human resigns: over 3 minutes for a net of
# this width, where the 16-wide one above takes 20 s, too near the test's own
# time on a slow machine.
if command -v curl > /dev/null; then
    judging() {
        curl -sf "${url}state" > "$dir/judging.state" &&
            grep -q '"judging":"Judging your choices at 4-ply","frames":\[' \
                "$dir/judging.state"
    }
    printf 'set hidden 256,256\nset activation relu\nset encoding tesauro\nset backup sampled\nset seed 1\nset threads 2\nset episodes 1\nset checkpoints %s/wide\ntrain\nset seed 3\nset player 1 name you\nset quiz ply 4\ngui 0\n' \
        "$dir" > "$dir/wait.fern"
    "$fern" "$dir/wait.fern" > "$dir/wait.out" 2> "$dir/wait.err" & child=$!
    # Training a game of this net checkpoints it, and the checkpoint's
    # 200-game probe takes 45-50 s under ASan.
    patience=2400
    await grep -q 'gui at' "$dir/wait.out"
    patience=400
    url=$(sed -n 's|.*gui at \(http://[^ ]*\)$|\1|p' "$dir/wait.out")
    test "$(curl -sf -X POST "${url}stop")" = '{"stopped":false}'
    test "$(curl -s -o /dev/null -w '%{http_code}' "${url}stop")" = 405
    curl -sf -d 'new game' "${url}command" > /dev/null
    curl -sf -d '13/8 13/11' "${url}command" > /dev/null
    curl -sf -d 'resign backgammon' "${url}command" > "$dir/wait.resign" &
    asker=$!
    await judging
    # The resignation's board and the game's result are there before the
    # answer, which begins with the same.
    sofar='"frames":[{"text":"you offers to resign a backgammon.\n","board":{'
    grep -Fq "\"command\":3,\"judging\":\"Judging your choices at 4-ply\",$sofar" \
        "$dir/judging.state"
    # The answer is not kept for others before the wait is over.
    curl -sf "${url}state?command=3" > "$dir/body"
    grep -Fq '"command":3,"judging":' "$dir/body"
    grep -Fq '}}],"text":"fern accepts and wins a backgammon.\nfern wins a backgammon and 3 points.\nThe score (after 1 game) is: fern 3, you 0 (money session, without the cube).\nJudging your choices at 4-ply...\n","prompt":"(No game) "' \
        "$dir/judging.state"
    test "$(curl -s -o "$dir/body" -w '%{http_code}' -d 'new game' \
        "${url}command")" = 503
    grep -qx "another command is waiting for the quiz's judging" "$dir/body"
    test "$(curl -s -o /dev/null -w '%{http_code}' -X POST \
        -H 'Origin: http://evil.example' "${url}stop")" = 403
    judging
    test "$(curl -sf -X POST "${url}stop")" = '{"stopped":true}'
    wait "$asker"
    grep -Fq "{$sofar" "$dir/wait.resign"
    grep -Fq "Judging your choices at 4-ply...\\nYour choices are not all judged yet. Type \`quiz' to wait" \
        "$dir/wait.resign"
    curl -sf "${url}state" > "$dir/body"
    if grep -q '"judging"' "$dir/body"; then
        echo "gui still tells of a wait that has ended" >&2
        exit 1
    fi
    # A page loaded during the wait asks for the answer, which went to the
    # page that sent the command: fern has kept it, for that command only,
    # through commands that do not wait.
    if grep -q '"frames"' "$dir/body"; then
        echo "gui gives a command's answer to a page that did not ask" >&2
        exit 1
    fi
    curl -sf -d 'show score' "${url}command" > /dev/null
    curl -sf "${url}state?command=3" > "$dir/body"
    grep -Fq "\"command\":3,$sofar" "$dir/body"
    grep -Fq "Judging your choices at 4-ply...\\nYour choices are not all judged yet. Type \`quiz' to wait" \
        "$dir/body"
    grep -Fq '","prompt":"(No game) "' "$dir/body"
    curl -sf "${url}state?command=2" > "$dir/body"
    if grep -q '"frames"' "$dir/body"; then
        echo "gui gives the kept answer for another command" >&2
        exit 1
    fi
    curl -s -d 'quiz' "${url}command" > /dev/null &
    asker=$!
    await judging
    stop_child INT 130
    wait "$asker" || :
    test ! -s "$dir/wait.err"
fi

# SIGTERM interrupts a blocked read, rather than waiting for another line.
mkfifo "$dir/input"
exec 3<> "$dir/input"
"$fern" < "$dir/input" > "$dir/input.out" 2> "$dir/input.err" & child=$!
sleep 0.1
stop_child TERM 143
exec 3>&-
echo 'signals ok'
