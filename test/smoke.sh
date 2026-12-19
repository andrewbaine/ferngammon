#!/bin/sh
# A training job as a script: train into a new directory, refuse an existing
# one, resume from the directory alone, load, and the one-line form. Runs from
# the repository root with build/fern built.
set -e
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
fern=${FERN:-./build/fern}
# A bare `! command` is exempt from errexit, even when the assertion fails.
not() {
    if "$@"; then
        echo "unexpected success: $*" >&2
        exit 1
    else
        status=$?
    fi
    test "$status" -eq 1
}
# Resumes a run on 2 threads. A run does not keep its thread count, and
# fern's own is every core: on a busy machine the threads of one ply then
# wait for each other, and a resume of seconds takes many minutes.
resume() {
    printf 'set threads 2\nresume %s\n' "$1" | $fern
}
run=$dir/run
# Log lines start with the local time, as 2026-11-11T10:54:55-0500.
ts='[0-9]\{4\}-[0-9][0-9]-[0-9][0-9]T[0-9][0-9]:[0-9][0-9]:[0-9][0-9][-+][0-9]\{4\} '

$fern <<SCRIPT > "$dir/out1"
# a tiny cubeful job
set cube use on
set jacoby on
set hidden 32,16
set activation sigmoid,relu
set episodes 6
set checkpoint-every 4
set threads 2
set seed 5
set checkpoints $run
train
SCRIPT
test -f "$run/config.json"
test -f "$run/4.net"
test -f "$run/6.net"
test -f "$run/latest.net"
grep -q "^${ts}games        6 .*  td [0-9.]*  step [0-9.]* max [0-9.]*$" "$dir/out1"
grep -q "net 32,16 sigmoid,relu tesauro:" "$dir/out1"
grep -q '"cube use": "on"' "$run/config.json"
grep -q '"gammons": "on"' "$run/config.json"
grep -q '"jacoby": "on"' "$run/config.json"
grep -q '"hidden": \[32, 16\]' "$run/config.json"
grep -q '"activation": \["sigmoid", "relu"\]' "$run/config.json"
grep -q '"episodes": 6,' "$run/config.json"

# The directory of a run is never reused by train.
if printf 'set checkpoints %s\ntrain\n' "$run" | $fern 2> "$dir/err2"; then echo "expected train to refuse"; exit 1; fi
grep -q "^${ts}line 2: $run: .*use resume" "$dir/err2"

# A finished run says so; a run extended by editing its config continues from
# latest.net with the count it had.
printf 'resume %s\n' "$run" | $fern | grep -q "already trained to 6 games"
sed -i.bak 's/"episodes": 6,/"episodes": 9,/' "$run/config.json"
resume "$run" > "$dir/out3"
grep -q "loaded $run/latest.net: jacoby, net 32,16 sigmoid,relu tesauro, 6 games" "$dir/out3"
grep -q "training to 9 games from 6" "$dir/out3"
test -f "$run/9.net"

# A run that died before its first checkpoint still resumes: latest.net holds
# the starting weights.
mkdir "$dir/early"
cp "$run/config.json" "$dir/early/"
$fern <<SCRIPT > "$dir/out4"
set cube use on
set jacoby on
set episodes 2
set threads 2
set seed 5
set checkpoints $dir/fresh
set hidden 32,16
set activation sigmoid,relu
train
SCRIPT
cp "$dir/fresh/latest.net" "$dir/early/latest.net"
resume "$dir/early" > "$dir/early.out"
grep -q "training to 9 games from 2" "$dir/early.out"

# compare: a run's newest checkpoint, or a named one, against those before
# it, newest first and no more than there are; bad input is refused.
printf 'set threads 2\ncompare %s 5 4\ncompare %s/6.net 1 2\n' "$run" "$run" |
    $fern > "$dir/cmp1"
grep -q "^${ts}jacoby, $run/9.net at 9 games against the 2 before it, 4 games each" "$dir/cmp1"
grep -A1 "against the 2" "$dir/cmp1" | grep -q "^${ts}vs        6  win .* pts [-+][0-9.]* +/- [0-9.]*  (4 games"
grep -q "^${ts}vs        4 " "$dir/cmp1"
grep -q "6.net at 6 games against the 1 before it" "$dir/cmp1"
if $fern --exec compare "$run/4.net" 1 2>"$dir/err18"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}.*: no checkpoints before 4 games" "$dir/err18"
if printf 'compare %s 0\n' "$run" | $fern 2>"$dir/err19"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: compare <file|dir> <n> \[games\]" "$dir/err19"
if printf 'compare %s/none 1\n' "$dir" | $fern 2>"$dir/err20"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: $dir/none: No such file" "$dir/err20"

# Settings in the directory win over the session, except threads.
printf 'set gammons off\nset episodes 1\nresume %s\n' "$run" | $fern | grep -q "already trained to 9 games"

# A loaded net brings its rules; training it under others is refused, as is
# a combination that is not a game. Bad input stops a script with its line.
if printf 'load weights %s/9.net\nset jacoby off\nset checkpoints %s/x\ntrain\n' "$run" "$dir" | $fern > /dev/null 2> "$dir/err5"; then echo "expected a rules mismatch"; exit 1; fi
grep -q "line 4: the loaded net was trained under jacoby; a run may start from simpler rules only" "$dir/err5"
test ! -d "$dir/x"
if printf 'set cube use off\nset jacoby on\nset checkpoints %s/y\ntrain\n' "$dir" | $fern 2> "$dir/err6"; then echo "expected a rules error"; exit 1; fi
grep -q "^${ts}line 4: jacoby needs the cube in use" "$dir/err6"
if printf 'set cube use on\nset gammons off\nnew game\n' | $fern 2> "$dir/err12"; then echo "expected a rules error"; exit 1; fi
grep -q "^${ts}line 3: the cube with gammons off is not a game" "$dir/err12"
if printf 'set cube use maybe\n' | $fern 2> "$dir/err13"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: cube use is on or off" "$dir/err13"
if printf 'set doubling on\n' | $fern 2> "$dir/err14"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: unknown setting" "$dir/err14"

# A cubeful run configured before the cube settings were renamed decided
# its cube at 1-ply, so it is refused; its checkpoints still load.
mkdir "$dir/old"
sed -e 's/"cube use": "on"/"doubling": "on"/' -e 's/"gammons": "on"/"gammons": "jacoby"/' \
    -e '/"jacoby": "on"/d' -e 's/"version": 3,/"version": 1,/' "$run/config.json" > "$dir/old/config.json"
cp "$run/latest.net" "$dir/old/"
if $fern --exec resume "$dir/old" 2> "$dir/err4b"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}$dir/old/config.json: a cubeful run from when the cube was decided at 1-ply; start a new run, from one of its checkpoints if you like$" "$dir/err4b"
printf 'load weights %s/old/latest.net\n' "$dir" | $fern > /dev/null
if printf 'set alpha 2\n' | $fern 2> "$dir/err7"; then echo "expected an error"; exit 1; fi
if printf 'set hidden 100\nbench 1 1\n' | $fern 2> "$dir/err9"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: widths are positive multiples of 16" "$dir/err9"
if printf 'set hidden 32,32\nset activation relu,relu,relu\nbench 1 1\n' | $fern 2> "$dir/err10"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 3: activation needs one entry" "$dir/err10"
grep -q "^${ts}line 1: alpha" "$dir/err7"
if printf 'train\n' | $fern 2> "$dir/err8"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: set checkpoints" "$dir/err8"
$fern --exec moves 4HPwATDgc/ABMA 3 1 | grep -q "^8/5 6/5$"
$fern --exec "moves 4HPwATDgc/ABMA 3 1" | grep -q "^8/5 6/5$"
# a script by file: resumes the run, and errors name the file
printf 'resume %s\n' "$run" > "$dir/job.fern"
$fern "$dir/job.fern" | grep -q "already trained"
printf 'set alpha 0.01\nset alpha x\n' > "$dir/bad.fern"
if $fern "$dir/bad.fern" 2> "$dir/err11"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}$dir/bad.fern 2: alpha" "$dir/err11"
# A game at the prompt against the random mover, as in gnubg: the opening
# roll, refusals that do not stop the script, the cube, and gnubg's board.
printf 'set seed 4\nset cube use on\nset jacoby on\nset player 1 name you\nnew session\nmove 13/9\n13/9 6/5\n13/7\ndouble\nroll\ndouble\nshow cube\nshow pipcount\nhint\nshow board 4HPwATDgc/ABMA\n' |
    $fern > "$dir/game1"
grep -q "^Player 1 is now known as \`you'.$" "$dir/game1"
grep -q "^A new session has been started.$" "$dir/game1"
grep -q "^fern rolls 4, you rolls 1.$" "$dir/game1"
grep -q "^fern moves 13/9 24/23.$" "$dir/game1"
grep -q "^ ferngammon      Position ID: 4HPhASjgc/ABMA$" "$dir/game1"
grep -q "^                 Match ID   : cAkAAAAAAAAA$" "$dir/game1" # as gnubg
grep -q "^ +13-14-15-16-17-18------19-20-21-22-23-24-+     O: fern$" "$dir/game1"
grep -q "^ +12-11-10--9--8--7-------6--5--4--3--2--1-+     X: you$" "$dir/game1"
grep -q "^v|                  |BAR|                  |     (Cube: 1)$" "$dir/game1"
grep -q "|     On roll$" "$dir/game1"
grep -q "^You must roll the dice before you can move.$" "$dir/game1"
grep -q "^you doubles.$" "$dir/game1"
grep -q "|     Cube offered at 2$" "$dir/game1"
# A game keeps its rules: a change during it waits for the next game.
printf 'set seed 4\nnew game\nset cube use on\ndouble\n' | $fern > "$dir/game1b"
grep -q "^${ts}set cube use on: the game in progress keeps its rules (cubeless); this takes effect from the next game$" "$dir/game1b"
# show jacoby says both, as gnubg does: the game's rule, then the next's.
printf 'set cube use on\nset jacoby on\nnew game\nset jacoby off\nshow jacoby\n' |
    $fern | grep 'Jacoby rule' > "$dir/game1c"
printf '%s\n' 'This money session is played with the Jacoby rule.' \
    'New money sessions are played without the Jacoby rule.' |
    cmp - "$dir/game1c"
grep -q "^fern accepts the cube at 2.$" "$dir/game1"
grep -q "+     O: fern (Cube: 2)$" "$dir/game1"
grep -q "^You have already rolled the dice.$" "$dir/game1"
grep -q "^You can't double after rolling the dice -- wait until your next turn.$" "$dir/game1"
grep -q "^The cube is at 2, and is owned by fern.$" "$dir/game1"
grep -q "^The pip counts are: you 167, fern 162.$" "$dir/game1"
grep -q "^hint needs a net (see \`load weights')$" "$dir/game1"
grep -q "^                 Match ID   : cAgAAAAAAAAA$" "$dir/game1" # a bare position
if printf 'load x.net\n' | $fern 2> "$dir/err18"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: load weights <file>$" "$dir/err18"
if printf 'show 4HPwATDgc/ABMA\n' | $fern 2> "$dir/err19"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: Unknown keyword \`4HPwATDgc/ABMA'.$" "$dir/err19"
if printf 'tui\n' | $fern 2> "$dir/err20"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: unknown command" "$dir/err20"
# A line too long is refused whole, not split with its tail run as a command.
pad=$(printf '%4086s' '')
if printf 'set seed 5%shelp\n' "$pad" | $fern > "$dir/long" 2> "$dir/err-long"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: the line is longer than 4095 characters$" "$dir/err-long"
test ! -s "$dir/long"
# 4095 characters fit, with or without their newline.
if printf 'set seed 5%.4085s\nbogus\n' "$pad" | $fern 2> "$dir/err-long"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: unknown command" "$dir/err-long"
printf 'set seed 5%.4085s' "$pad" | $fern
# Checkers on the bar stack from the middle of the board, by BAR, outwards.
printf 'show board AAAAGwAAIAAAAA\n' | $fern > "$dir/bar"
grep -A2 "^ |                  |   |                  | OOO$" "$dir/bar" | tail -1 | grep -q "^ |                  | O |"
grep -A1 "BAR" "$dir/bar" | tail -1 | grep -q "^ |                  | X |"
not grep -q "^ |                  | X |                X |" "$dir/bar"
# No game, no position.
printf 'show board\nroll\n' | $fern > "$dir/game0"
grep -q "^No position specified and no game in progress.$" "$dir/game0"
grep -q "^No game in progress (type \`new game' to start one).$" "$dir/game0"
# A closed board: X dances, and O plays on by itself.
printf 'set seed 1\nnew game\nset board d7cNAAAAwP8PQA\nset turn 1\nroll\n' | $fern > "$dir/game4"
grep -q "^\`.*' is now on roll.$" "$dir/game4"
grep -q " cannot move.$" "$dir/game4"
grep -q "^fern moves " "$dir/game4"
# A source on its own plays one die from there: in the bearoff 3 2 is
# 3/off 2/off, and 2 2 is no play of 3-2. A bare 7 is read as a play.
printf 'set seed 1\nset player 0 human\nnew game\nset board /38AAAD+vwEAAA\nset turn 1\nset dice 3 2\n2 2\n3 2\n' |
    $fern > "$dir/bearoff-play"
grep -q "^Illegal or unparsable move.$" "$dir/bearoff-play"
grep -q "Position ID: /l8AAMD/HwAAAA$" "$dir/bearoff-play"
printf 'set seed 1\nset player 0 human\nnew game\nset board /38AAAD+vwEAAA\nset turn 1\nset dice 3 2\n7\n' |
    $fern > "$dir/bare7"
grep -q "^Illegal or unparsable move.$" "$dir/bare7"
# With doubles the sources say it all, and with two dice a source on its
# own plays the die the other move leaves; 8 6 could be 3-1 either way round.
for play in '8/5(2) 6/3(2)' '8(2) 6(2)' '8 8 6 6' '8(2) 6 6'; do
    printf 'set seed 1\nset player 0 human\nnew game\nset turn 1\nset dice 3 3\n%s\n' "$play" |
        $fern | grep "Position ID" | tail -1
done > "$dir/bare33"
[ "$(sort -u "$dir/bare33" | wc -l)" -eq 1 ]
[ "$(sort -u "$dir/bare33")" != "$(printf 'new game\n' | $fern | grep "Position ID" | tail -1)" ]
for play in '8/5 6/5' '8/5 6' '6 8/5' '8 6'; do
    printf 'set seed 1\nset player 0 human\nnew game\nset turn 1\nset dice 3 1\n%s\n' "$play" |
        $fern | grep -c "Illegal or unparsable move." || true
done > "$dir/bare31"
[ "$(tr -d '\n' < "$dir/bare31")" = 0001 ]
# Against a loaded net, O plays the net's choice. A net of the run above's
# rules: refused under other rules, and with its own, O's first play is the
# net's best one.
printf 'set encoding tesauro\nset hidden 32\nset episodes 2\nset threads 2\nset seed 3\nset checkpoints %s/tes2\ntrain\n' "$dir" |
    $fern > "$dir/tes2.out" # not straight into grep -q, which would stop train early
grep -q "net 32 relu tesauro: training to 2 games" "$dir/tes2.out"
printf 'load weights %s/tes2/latest.net\nset seed 4\nnew game\nhint 3\n' "$dir" | $fern > "$dir/game2"
# The tutor tells of a human's play that loses its threshold or more, and
# says nothing of the best play. Without a net it says so; bad thresholds
# are refused, as the game refuses, without stopping the script; and off
# silences it. Each play is of 4-1 from the start.
s='set turn 1\nset board 4HPwATDgc/ABMA\nset dice 4 1\n'
printf "show tutor\nset tutor blunder\nset tutor x\nset tutor 0\nset tutor 4\nset tutor 1 2\nload weights %s/tes2/latest.net\nset tutor 0.001\nshow tutor\nset seed 4\nnew game\n${s}6/2 24/23\n${s}8/4 8/7\nset tutor off\n${s}8/4 8/7\n" "$dir" |
    $fern > "$dir/tutor1"
grep -q "^The tutor is off.$" "$dir/tutor1"
grep -q "^The tutor tells of every choice of yours that loses 0.080 or more (blunder).$" "$dir/tutor1"
grep -q "^It needs a net to judge by (see \`load weights').$" "$dir/tutor1"
[ "$(grep -c "^usage: set tutor off|blunder|bad|doubtful|<loss>, a loss from 0.001 to 3$" "$dir/tutor1")" -eq 4 ]
grep -q "^The tutor tells of every choice of yours that loses 0.001 or more.$" "$dir/tutor1"
[ "$(grep -c "^Tutor" "$dir/tutor1")" -eq 1 ]
grep -q "^Tutor\( ([a-z]*)\)\?: 8/4 8/7 loses 0\.[0-9][0-9][0-9]; the best play was 6/2 24/23\.$" "$dir/tutor1"
# The quiz after a game (docs/quiz.md): the same play, then the roll that
# wins, and the offer. A miss, an illegal play, which is not a try, and what
# has no place in the quiz; leaving it and starting again; the pass.
w='set turn 1\nset board GAAAMAAAAAAAAA\nset dice 6 5\nmove\n'
g="load weights $dir/tes2/latest.net\nset seed 4\nset player 1 name you\n"
printf "${g}quiz\ngive up\nend quiz\nset quiz 0.001\nquiz\nnew game\nquiz\n${s}8/4 8/7\n${w}roll\nquiz\n8/4 8/7\n24/1\nroll\ntake\nhint\nset dice 1 2\nset board x\nresign\nend game\ngive in\nshow dice\nend quiz\nshow turn\nquiz\n6/2 24/23\nroll\nquiz\n8/4 8/7\n6/2 24/23\nquiz\ngive up\nquiz\nset quiz blunder\nnew game\nquiz\n" |
    $fern > "$dir/quiz1"
grep -q "^The quiz is off (see \`set quiz').$" "$dir/quiz1"
[ "$(grep -c "^You are not in the quiz.$" "$dir/quiz1")" -eq 2 ]
grep -q "^There is no game to go over.$" "$dir/quiz1"
[ "$(grep -c "^The quiz comes after the game.$" "$dir/quiz1")" -eq 2 ]
grep -q "^You made 1 error of 0.001 or more, losing 0\.[0-9]*\. Type \`quiz' to go over it, or \`new game' to play on.$" "$dir/quiz1"
[ "$(grep -c "^No game in progress (type \`new game' to start one).$" "$dir/quiz1")" -eq 2 ]
[ "$(grep -c "^Error 1 of 1: you moved 8/4 8/7, which loses 0\.[0-9]*\.$" "$dir/quiz1")" -eq 5 ]
[ "$(grep -c "^8/4 8/7 loses 0\.[0-9]*\. Try again, or \`give up'.$" "$dir/quiz1")" -eq 2 ]
grep -q "^Illegal or unparsable move.$" "$dir/quiz1"
[ "$(grep -c "^The question is which play to make.$" "$dir/quiz1")" -eq 2 ]
grep -q "^\`hint' would give the answer away; \`give up' shows it.$" "$dir/quiz1"
[ "$(grep -c "^You are in the quiz: answer, \`give up' or \`end quiz'.$" "$dir/quiz1")" -eq 4 ]
grep -q "^usage: give up$" "$dir/quiz1"
grep -q "^you has rolled 4 and 1.$" "$dir/quiz1"
[ "$(grep -c "^You have left the quiz.$" "$dir/quiz1")" -eq 2 ]
grep -q "^No game is being played.$" "$dir/quiz1"
[ "$(grep -c "^Passed. In the game: 8/4 8/7, loses 0\.[0-9]*\.$" "$dir/quiz1")" -eq 2 ]
[ "$(grep -c "^        Now:         6/2 24/23, the best.$" "$dir/quiz1")" -eq 2 ]
grep -q "^The quiz is over: 1 of 1 passed, 1 at the first try.$" "$dir/quiz1"
grep -q "^The quiz is over: 1 of 1 passed, 0 at the first try.$" "$dir/quiz1"
grep -q "^In the game: 8/4 8/7, loses 0\.[0-9]*\.$" "$dir/quiz1"
grep -q "^Best:        6/2 24/23.$" "$dir/quiz1"
grep -q "^The quiz is over: 0 of 1 passed, 0 at the first try.$" "$dir/quiz1"
# A script sees no offer, and its next game starts at once; nor does a game
# with no error wait. A quiz without a net says what it lacks.
printf "${g}new game\n${s}8/4 8/7\n${w}" | $fern > "$dir/quiz2"
not grep -q "quiz" "$dir/quiz2"
[ "$(grep -c "^[a-z]* rolls [1-6], [a-z]* rolls [1-6].$" "$dir/quiz2")" -ge 2 ]
printf "${g}set quiz 0.001\nnew game\n${s}6/2 24/23\n${w}" | $fern > "$dir/quiz3"
not grep -q "Type \`quiz'" "$dir/quiz3"
[ "$(grep -c "^[a-z]* rolls [1-6], [a-z]* rolls [1-6].$" "$dir/quiz3")" -ge 2 ]
printf "set quiz doubtful\nshow quiz\nnew game\n${w}quiz\nset quiz ply 1\nset quiz off\nset quiz x\nset quiz 0\nset quiz 4\nset quiz 1 2\nset quiz\nset quiz ply\nset quiz ply 5\nset quiz ply 01\nset quiz ply x\n" | $fern > "$dir/quiz4"
grep -q "^The quiz after a game goes over every choice of yours that loses 0.020 or more (doubtful), judged at 0-ply.$" "$dir/quiz4"
[ "$(grep -c "^The quiz needs a net to judge by (see \`load weights').$" "$dir/quiz4")" -ge 2 ]
grep -q "^The quiz after a game .*, judged at 1-ply.$" "$dir/quiz4"
grep -q "^The quiz is off. It judges at 1-ply.$" "$dir/quiz4"
[ "$(grep -c "^usage: set quiz off|blunder|bad|doubtful|<loss>, a loss from 0.001 to 3, or set quiz ply <n>$" "$dir/quiz4")" -eq 5 ]
[ "$(grep -c "^usage: set quiz ply <n>, 0 to 4$" "$dir/quiz4")" -eq 4 ]
grep -q "loaded .*: cubeless, net 32 relu tesauro, 2 games" "$dir/game2"
grep -q "^fern moves " "$dir/game2"
grep -q "^    1. Cubeless 0-ply  *.*Eq.: [-+]" "$dir/game2"
grep -q "^    3. Cubeless 0-ply  *.*Eq.: [-+][0-9.]* ([-+]" "$dir/game2"
not grep -q "^    4\." "$dir/game2"
if printf 'load weights %s/tes2/latest.net\nset cube use on\nset jacoby on\nnew game\n' "$dir" | $fern > /dev/null 2> "$dir/err15"; then echo "expected a rules mismatch"; exit 1; fi
grep -q "^${ts}line 4: the loaded net was trained under other rules (cubeless, not jacoby)" "$dir/err15"
grep -q '"encoding": "tesauro"' "$dir/tes2/config.json"
# The curriculum: a cubeless net starts a cubeful run, counted from 0, and
# the config says where it came from. A dmp net cannot start from it.
printf 'load weights %s/tes2/latest.net\nset cube use on\nset episodes 2\nset threads 2\nset seed 3\nset checkpoints %s/cubeful\ntrain\n' "$dir" "$dir" |
    $fern > "$dir/cur1"
grep -q "^${ts}from $dir/tes2/latest.net, cubeless at 2 games, to cubeful" "$dir/cur1"
grep -q "cubeful, net 32 relu tesauro: training to 2 games from 0" "$dir/cur1"
grep -q "\"from\": \"$dir/tes2/latest.net\"" "$dir/cubeful/config.json"
grep -q '"from games": 2$' "$dir/cubeful/config.json"
$fern --exec resume "$dir/cubeful" | grep -q "already trained to 2 games"
if printf 'load weights %s/tes2/latest.net\nset gammons off\nset checkpoints %s/dmp\ntrain\n' "$dir" "$dir" | $fern > /dev/null 2> "$dir/err21"; then echo "expected a rules error"; exit 1; fi
grep -q "^${ts}line 4: the loaded net was trained under cubeless; a run may start from simpler rules only (dmp, cubeless, cubeful, jacoby)" "$dir/err21"
test ! -d "$dir/dmp"

# Per-layer rates: one per hidden layer and the output, recorded as a list
# and read back by resume; the wrong count is refused before the directory
# is made. A single rate stays a number in config.json.
printf 'set encoding tesauro\nset hidden 16,16\nset alpha 0.004,0.002,0.001\nset episodes 1\nset threads 1\nset seed 3\nset checkpoints %s/rates\ntrain\n' "$dir" |
    $fern > "$dir/rates.out"
grep -q "training to 1 games from 0, alpha 0.004,0.002,0.001," "$dir/rates.out"
grep -q '"alpha": \[0.004, 0.002, 0.001\],' "$dir/rates/config.json"
sed -i.bak 's/"episodes": 1,/"episodes": 2,/' "$dir/rates/config.json"
resume "$dir/rates" > "$dir/rates2.out" # grep -q would stop it early
grep -q "training to 2 games from 1, alpha 0.004,0.002,0.001," "$dir/rates2.out"
test -f "$dir/rates/2.net"
grep -q '"alpha": 0.003,' "$dir/tes2/config.json"
if printf 'set hidden 16,16\nset alpha 0.01,0.01\nset checkpoints %s/rates2\ntrain\n' "$dir" | $fern 2> "$dir/err18"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 4: alpha needs one rate, or one per hidden layer and the output" "$dir/err18"
test ! -d "$dir/rates2"
if printf 'set alpha 0.01,0\n' | $fern 2> "$dir/err19"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: alpha is up to 9 rates, each a number in (0, 1]" "$dir/err19"

# The optimizer, batch, weight decay and initialization: recorded in
# config.json, logged, and read back by resume; a run from before them is
# plain sgd from a uniform 0.1. Bad values are refused with their line.
grep -q '"optimizer": "sgd",' "$dir/tes2/config.json"
grep -q '"batch": 1,' "$dir/tes2/config.json"
grep -q '"init": "0.1",' "$dir/tes2/config.json"
printf 'set encoding tesauro\nset hidden 16\nset optimizer adam\nset batch 8\nset momentum 0.5\nset adam beta1 0.8\nset adam beta2 0.99\nset adam epsilon 1e-6\nset weight-decay 0.0001\nset init he\nset alpha 0.001\nset episodes 1\nset threads 1\nset seed 3\nset checkpoints %s/adam\ntrain\n' "$dir" |
    $fern > "$dir/adam.out"
grep -q "alpha 0.001, backup bellman, adam 0.8,0.99,1e-06 batch 8 decay 0.0001, 1 threads" "$dir/adam.out"
grep -q "^${ts}games        1 .*  td [0-9.]*  step [-0-9.]* max [-0-9.]*$" "$dir/adam.out"
for kv in '"optimizer": "adam"' '"batch": 8' '"momentum": 0.5' '"adam beta1": 0.8' \
    '"adam beta2": 0.99' '"adam epsilon": 1e-06' '"weight-decay": 0.0001' '"init": "he"'; do
    grep -q "$kv," "$dir/adam/config.json"
done
sed -i.bak 's/"episodes": 1,/"episodes": 2,/' "$dir/adam/config.json"
resume "$dir/adam" > "$dir/adam2.out"
grep -q "training to 2 games from 1, alpha 0.001, backup bellman, adam 0.8,0.99,1e-06 batch 8 decay 0.0001," "$dir/adam2.out"
mkdir "$dir/noopt"
sed -e '/"optimizer"/d' -e '/"batch"/d' -e '/"momentum"/d' -e '/"adam /d' \
    -e '/"weight-decay"/d' -e '/"init"/d' \
    -e 's/"episodes": 2,/"episodes": 3,/' "$dir/adam/config.json" > "$dir/noopt/config.json"
cp "$dir/adam/latest.net" "$dir/noopt/"
resume "$dir/noopt" > "$dir/noopt.out"
grep -q "training to 3 games from 2, alpha 0.001, backup bellman, sgd, " "$dir/noopt.out"
printf 'set optimizer momentum\nset momentum 0.5\nset batch 4\nset init xavier\nset init 0.05\nset optimizer sgd\n' | $fern
# Slots: games in lockstep. The run stops at exactly its last game, writes
# slots to config.json only when not 1, logs them, and resume reads them back.
grep -vq '"slots"' "$dir/tes2/config.json"
printf 'set encoding tesauro\nset hidden 16\nset slots 5\nset backup sampled\nset episodes 7\nset checkpoint-every 3\nset threads 2\nset seed 3\nset checkpoints %s/slots\ntrain\n' "$dir" |
    $fern > "$dir/slots.out"
grep -q "training to 7 games from 0, alpha 0.003, backup sampled, sgd, 5 slots, 2 threads, seed 3" "$dir/slots.out"
grep -q '"slots": 5' "$dir/slots/config.json"
for g in 3 6 7; do test -f "$dir/slots/$g.net"; done
test "$(ls "$dir/slots" | grep -c '^[0-9]*\.net$')" -eq 3
grep -q "^${ts}games        7 " "$dir/slots.out"
sed -i.bak 's/"episodes": 7,/"episodes": 9,/' "$dir/slots/config.json"
resume "$dir/slots" > "$dir/slots2.out"
grep -q "training to 9 games from 7, .* 5 slots, " "$dir/slots2.out"
test -f "$dir/slots/9.net"
# Training states: each checkpoint has its <games>.state, and a run stopped
# and resumed trains exactly as one that was not, Adam's moments and all.
for g in 0 3 6 7 9; do test -f "$dir/slots/$g.state"; done
common='set encoding tesauro\nset hidden 16\nset cube use on\nset slots 5\nset optimizer adam\nset batch 4\nset alpha 0.001\nset backup sextet\nset checkpoint-every 3\nset threads 2\nset seed 8\n'
printf "${common}set episodes 9\nset checkpoints %s/st1\ntrain\n" "$dir" | $fern > /dev/null
printf "${common}set episodes 3\nset checkpoints %s/st2\ntrain\n" "$dir" | $fern > /dev/null
sed -i.bak 's/"episodes": 3,/"episodes": 9,/' "$dir/st2/config.json"
resume "$dir/st2" > "$dir/st2.out"
grep -q "^${ts}resumed $dir/st2/3.state$" "$dir/st2.out"
cmp "$dir/st1/9.net" "$dir/st2/9.net"
cmp "$dir/st1/9.state" "$dir/st2/9.state"
# A run from before states has none: it resumes, warned; a state that is
# not of latest.net is refused.
rm "$dir/st2"/*.state
sed -i.bak 's/"episodes": 9,/"episodes": 10,/' "$dir/st2/config.json"
resume "$dir/st2" > /dev/null 2> "$dir/st2.err"
grep -q "^${ts}warning: $dir/st2 has no 9.state, from before training states were kept" "$dir/st2.err"
cp "$dir/st1/6.state" "$dir/st1/9.state"
sed -i.bak 's/"episodes": 9,/"episodes": 10,/' "$dir/st1/config.json"
if $fern --exec resume "$dir/st1" > /dev/null 2> "$dir/st1.err"; then echo "expected an error"; exit 1; fi
grep -q "$dir/st1/9.state: the state of another checkpoint$" "$dir/st1.err"
# A schedule: logged, recorded with the games it starts from, its factor
# on each checkpoint's line, and read back by resume; bad values refused.
printf 'set encoding tesauro\nset hidden 16\nset alpha 0.002\nset schedule cosine\nset schedule end 0.05\nset warmup 2\nset episodes 6\nset checkpoint-every 3\nset threads 2\nset seed 8\nset checkpoints %s/sched\ntrain\n' "$dir" |
    $fern > "$dir/sched.out"
grep -q "alpha 0.002, backup bellman, sgd, cosine schedule to 0.05 from 0, warmup 2, 2 threads" "$dir/sched.out"
grep -q "^${ts}games        3 .*  rate x0.5250$" "$dir/sched.out"
grep -q "^${ts}games        6 .*  rate x0.0500$" "$dir/sched.out"
for kv in '"schedule": "cosine"' '"schedule end": 0.05' '"warmup": 2' '"start": 0'; do
    grep -q "$kv" "$dir/sched/config.json"
done
grep -vq '"schedule"' "$dir/tes2/config.json"
sed -i.bak 's/"episodes": 6,/"episodes": 8,/' "$dir/sched/config.json"
resume "$dir/sched" > "$dir/sched2.out"
grep -q "training to 8 games from 6, .* cosine schedule to 0.05 from 0, warmup 2," "$dir/sched2.out"
if printf 'set schedule step\n' | $fern 2> "$dir/errsc1"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: schedule is constant, linear or cosine$" "$dir/errsc1"
if printf 'set schedule end 2\n' | $fern 2> "$dir/errsc2"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: schedule end is a factor in \[0, 1\]$" "$dir/errsc2"
if printf 'set warmup -1\n' | $fern 2> "$dir/errsc3"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: warmup is a number of games, 0 or more$" "$dir/errsc3"
# Training at n-ply: logged, recorded only above 0, read back by resume,
# and only with the Bellman backup; bad values refused.
grep -vq '"train ply"' "$dir/tes2/config.json"
printf 'set encoding tesauro\nset hidden 16\nset cube use on\nset train ply 2\nset train play-candidates 2\nset train play-delta 0.05\nset slots 2\nset episodes 1\nset threads 2\nset seed 5\nset checkpoints %s/ply\ntrain\n' "$dir" |
    $fern > "$dir/ply.out"
grep -q "backup bellman, train ply 2 over 2 within 0.05 toward mean, sgd, 2 slots, 2 threads" "$dir/ply.out"
for kv in '"train ply": 2' '"train play-candidates": 2' '"train play-delta": 0.05' '"train target": "mean"'; do
    grep -q "$kv" "$dir/ply/config.json"
done
test -f "$dir/ply/1.net" && test -f "$dir/ply/1.state"
sed -i.bak 's/"episodes": 1,/"episodes": 2,/' "$dir/ply/config.json"
resume "$dir/ply" > "$dir/ply2.out"
grep -q "^${ts}resumed $dir/ply/1.state$" "$dir/ply2.out"
grep -q "training to 2 games from 1, .* train ply 2 over 2 within 0.05 toward mean, " "$dir/ply2.out"
test -f "$dir/ply/2.net"
# The target at 2 is read back from config.json, and changes on a resume.
sed -i.bak2 's/"train target": "mean"/"train target": "h1"/; s/"episodes": 2,/"episodes": 3,/' "$dir/ply/config.json"
resume "$dir/ply" > "$dir/ply2b.out"
grep -q "training to 3 games from 2, .* train ply 2 over 2 within 0.05 toward h1, " "$dir/ply2b.out"
test -f "$dir/ply/3.net"
# At ply 1 the target is not logged nor recorded: it changes nothing.
printf 'set encoding tesauro\nset hidden 16\nset train ply 1\nset train target h2\nset episodes 1\nset seed 5\nset checkpoints %s/ply1t\ntrain\n' "$dir" |
    $fern > "$dir/ply1t.out"
grep -q "backup bellman, train ply 1 over 8 within 0.16, sgd" "$dir/ply1t.out"
if grep -q '"train target"' "$dir/ply1t/config.json"; then echo "train target recorded at ply 1"; exit 1; fi
printf 'set hidden 16\nset train ply 1\nbench 1 3\n' | $fern > "$dir/ply3.out"
grep -q "^${ts}cubeless, bellman backup, train ply 1, 1 slots, 1 threads: " "$dir/ply3.out"
if printf 'set hidden 16\nset train ply 2\nset backup sextet\nset checkpoints %s/plyx\ntrain\n' "$dir" | $fern 2> "$dir/errp1"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 5: train ply above 0 needs backup bellman: its targets are the search's full backups$" "$dir/errp1"
if printf 'set train ply 3\n' | $fern 2> "$dir/errp2"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: train ply is 0..2$" "$dir/errp2"
if printf 'set train play-candidates 0\n' | $fern 2> "$dir/errp3"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: train play-candidates is a positive number$" "$dir/errp3"
if printf 'set train play-delta -1\n' | $fern 2> "$dir/errp4"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: train play-delta is an equity of at least 0$" "$dir/errp4"
if printf 'set train target h3\n' | $fern 2> "$dir/errp5"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: train target is mean, h1 or h2$" "$dir/errp5"
# show settings: every setting as config.json holds it, in its order, so
# each line of a run's config.json, but for what is not a setting, is one
# of a session set the same way. show <setting> reads back one; after load
# weights, the rules and shape are the net's.
printf 'set encoding tesauro\nset hidden 16\nset cube use on\nset train ply 2\nset train play-candidates 2\nset train play-delta 0.05\nset slots 2\nset episodes 1\nset threads 2\nset seed 5\nshow settings\n' |
    $fern | sed 's/,$//' > "$dir/show1"
head -1 "$dir/show1" | grep -qx '{'
tail -1 "$dir/show1" | grep -qx '}'
grep -v '^[{}]$\|"version"' "$dir/ply/config.json.bak" | sed 's/,$//' |
    while IFS= read -r line; do grep -qxF "$line" "$dir/show1"; done
grep -n '"cube use"\|"checkpoint-every"\|"slots"\|"bearoff training"\|"score cap"' "$dir/show1" |
    cut -d: -f1 | tr '\n' ' ' | grep -qx '2 20 23 32 50 '
printf 'set cube use on\nset jacoby on\nset hidden 64\nshow jacoby\nshow hidden\nload weights %s/tes2/latest.net\nshow cube use\nshow jacoby\nshow hidden\nshow activation\nset seed 7\nshow seed\nset threads 1\nshow threads\nset threads 3\nshow threads\nset match reference x.net\nshow match reference\nshow rollout truncate\nset score cap 0.5\nshow score cap\n' "$dir" |
    $fern | grep -v "^${ts}" > "$dir/show2"
cat > "$dir/show2.want" <<'END'
This money session is played with the Jacoby rule.
New money sessions are played with the Jacoby rule.
[64]
"off"
This money session is played without the Jacoby rule.
New money sessions are played without the Jacoby rule.
[32]
["relu"]
The current seed is 7
1 calculation thread.
3 calculation threads.
"x.net"
"off"
0.5
END
diff "$dir/show2.want" "$dir/show2"
if printf 'show gammons\nshow bogus\n' | $fern > /dev/null 2> "$dir/errsh1"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: Unknown keyword \`bogus'.$" "$dir/errsh1"
if printf 'show\n' | $fern 2> "$dir/errsh2"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: show <setting>|settings$" "$dir/errsh2"
printf 'set slots 1\nset slots 65536\n' | $fern
if printf 'set slots 0\n' | $fern 2> "$dir/errs1"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: slots is 1..65536 games$" "$dir/errs1"
# The GPU: refused in a build without CUDA; trained on and recorded in one
# with it, when there is a device.
if printf 'set gpu x\n' | $fern 2> "$dir/errg1"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: gpu is off, on or learn$" "$dir/errg1"
if printf 'set gpu on\n' | $fern 2> "$dir/errg2"; then
    if printf 'set hidden 32\nset slots 8\nset gpu on\nset episodes 3\nset threads 2\nset seed 3\nset checkpoints %s/gpu\ntrain\n' "$dir" | $fern > "$dir/gpu.out" 2> "$dir/gpu.err"; then
        grep -q "8 slots on the gpu, 2 threads" "$dir/gpu.out"
        grep -q '"gpu": "on"' "$dir/gpu/config.json"
        test -f "$dir/gpu/3.net"
        # The learner: it trains, checkpoints what it learned, resumes.
        printf 'set hidden 32\nset slots 16\nset gpu learn\nset optimizer adam\nset batch 16\nset alpha 0.001\nset episodes 5\nset checkpoint-every 2\nset threads 2\nset seed 3\nset checkpoints %s/learn\ntrain\n' "$dir" | $fern > "$dir/learn.out"
        grep -q "16 slots learning on the gpu, 2 threads" "$dir/learn.out"
        grep -q '"gpu": "learn"' "$dir/learn/config.json"
        for g in 2 4 5; do test -f "$dir/learn/$g.net"; done
        ! cmp -s "$dir/learn/2.net" "$dir/learn/5.net"
        sed -i.bak 's/"episodes": 5,/"episodes": 7,/' "$dir/learn/config.json"
        resume "$dir/learn" > "$dir/learn2.out"
        test -f "$dir/learn/7.net"
    else
        grep -q "gpu: no CUDA device" "$dir/gpu.err"
    fi
else
    grep -q "^${ts}line 1: gpu: this fern was built without CUDA; make CUDA=1$" "$dir/errg2"
    if printf 'set gpu learn\n' | $fern 2> "$dir/errg3"; then echo "expected an error"; exit 1; fi
    grep -q "^${ts}line 1: gpu: this fern was built without CUDA; make CUDA=1$" "$dir/errg3"
fi
printf 'set hidden 16\nset slots 4\nbench 1 9\n' | $fern > "$dir/slots3.out"
grep -q "^${ts}cubeless, bellman backup, 4 slots, 1 threads: [0-9.]* us/ply" "$dir/slots3.out"
if printf 'set optimizer rmsprop\n' | $fern 2> "$dir/err30"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: optimizer is sgd, momentum or adam$" "$dir/err30"
if printf 'set batch 0\n' | $fern 2> "$dir/err31"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: batch is 1..1048576 updates$" "$dir/err31"
if printf 'set momentum 1\n' | $fern 2> "$dir/err32"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: momentum is a number in \[0, 1)$" "$dir/err32"
if printf 'set adam beta1 1\n' | $fern 2> "$dir/err37"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: adam beta1 is a number in \[0, 1)$" "$dir/err37"
if printf 'set adam beta2 x\n' | $fern 2> "$dir/err33"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: adam beta2 is a number in \[0, 1)$" "$dir/err33"
if printf 'set adam epsilon 0\n' | $fern 2> "$dir/err34"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: adam epsilon is a number in (0, 1]$" "$dir/err34"
# Without adam's prefix they are not settings: momentum is not beta1.
if printf 'set beta2 0.99\n' | $fern 2> "$dir/err38"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: unknown setting$" "$dir/err38"
if printf 'set weight-decay -1\n' | $fern 2> "$dir/err35"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: weight-decay is a number in \[0, 1]$" "$dir/err35"
if printf 'set init glorot\n' | $fern 2> "$dir/err36"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: init is a scale in (0, 1\], he or xavier$" "$dir/err36"

# A match between two nets: a net against itself breaks even exactly, since
# each pair of games swaps the sides on the same dice; the result does not
# depend on the thread count; bad input is refused.
printf 'set seed 2\nset threads 1\nmatch %s/tes2/latest.net %s/tes2/latest.net 4\n' "$dir" "$dir" | $fern > "$dir/match1"
grep -q "^${ts}match .* vs .*: cubeless, seed 2, games 4  ppg +0.0000  se 0.0000  wins 50.00%" "$dir/match1"
grep -q "^${ts}match .* vs .*: won by a:  drops 0 (0.0000)  singles [0-9]* ([0-9.]*)  gammons [0-9]* ([0-9.]*)  backgammons [0-9]* ([0-9.]*)$" "$dir/match1"
grep -q "^${ts}match .* vs .*: won by b:  drops 0 (0.0000)  singles " "$dir/match1"
grep -q "^${ts}match .* vs .*: a's ppg from games with the cube turned +0.0000$" "$dir/match1"
printf 'set seed 2\nset threads 1\nmatch %s/rates/1.net %s/rates/2.net 6\n' "$dir" "$dir" | $fern | sed 's/^[^ ]* //; s/.*games/games/; s/  [0-9.]*s$//' > "$dir/match2"
printf 'set seed 2\nset threads 3\nmatch %s/rates/1.net %s/rates/2.net 6\n' "$dir" "$dir" | $fern | sed 's/^[^ ]* //; s/.*games/games/; s/  [0-9.]*s$//' > "$dir/match3"
grep -q "^games 6  ppg" "$dir/match2"
cmp -s "$dir/match2" "$dir/match3"
if printf 'match %s/tes2/latest.net %s/tes2/latest.net 3\n' "$dir" "$dir" | $fern 2> "$dir/err20"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: match needs an even number of games" "$dir/err20"
if printf 'match %s/tes2/latest.net %s/9.net 2\n' "$dir" "$run" | $fern 2> "$dir/err21"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: the nets were trained under different rules" "$dir/err21"
if printf 'match %s/nothing.net %s/9.net 2\n' "$dir" "$run" | $fern 2> "$dir/err22"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: cannot load $dir/nothing.net" "$dir/err22"
if printf 'match a b\n' | $fern 2> "$dir/err23"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: match <a> <b> <games> \[<every>\]" "$dir/err23"
# Progress every 4 games of 10: at 4 and 8, then the result.
printf 'set seed 2\nmatch pubeval pubeval 10 4\n' | $fern > "$dir/progress"
grep -q "^${ts}match pubeval vs pubeval: 4/10 games  ppg +0.0000  se 0.0000  wins 50.00%  [0-9.]*s, [0-9]*s left" "$dir/progress"
grep -q "^${ts}match pubeval vs pubeval: 8/10 games" "$dir/progress"
test "$(grep -c "  ppg " "$dir/progress")" = 3
grep -q "^${ts}match pubeval vs pubeval: cubeless, seed 2, games 10  ppg" "$dir/progress"
if printf 'match pubeval pubeval 10 3\n' | $fern 2> "$dir/err23b"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: match reports every even number of games" "$dir/err23b"

# Reference engines as sides of a match. pubeval against a net, at any
# thread count; with no net, under the session's rules.
printf 'set seed 2\nset threads 1\nmatch %s/tes2/latest.net pubeval 6\n' "$dir" | $fern | sed 's/^[^ ]* //; s/.*games/games/; s/  [0-9.]*s$//' > "$dir/pub1"
printf 'set seed 2\nset threads 3\nmatch %s/tes2/latest.net pubeval 6\n' "$dir" | $fern | sed 's/^[^ ]* //; s/.*games/games/; s/  [0-9.]*s$//' > "$dir/pub3"
grep -q "^games 6  ppg" "$dir/pub1"
cmp -s "$dir/pub1" "$dir/pub3"
printf 'set cube use on\nset seed 2\nmatch pubeval pubeval 4\n' | $fern | grep -q "^${ts}match pubeval vs pubeval: cubeful, seed 2, games 4  ppg +0.0000  se 0.0000  wins 50.00%"
# A PureTD export (BGNV 2) of a cubeless net of one hidden layer of 16,
# all zero: written byte by byte, so the test needs neither torch nor
# PureTD.
{
    printf 'BGNV\002\000\000\000perspective196'
    head -c 50 /dev/zero
    printf '\001\000\000\000\304\000\000\000\000\000\000\000\001\000\000\000\020\000\000\000'
    head -c $(( (196 * 16 + 16 + 16 + 1) * 4 )) /dev/zero
} > "$dir/ptd.bin"
printf 'set seed 2\nmatch %s/tes2/latest.net puretd:%s/ptd.bin 4\n' "$dir" "$dir" | $fern | grep -q "^${ts}match $dir/tes2/latest.net vs puretd:$dir/ptd.bin: cubeless, seed 2, games 4  ppg"
if printf 'set gammons off\nmatch puretd:%s/ptd.bin pubeval 2\n' "$dir" | $fern 2> "$dir/err24"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: puretd:$dir/ptd.bin: a PureTD cubeless net plays cubeless only, and the match is dmp" "$dir/err24"
if printf 'match puretd:%s/tes2/latest.net pubeval 2\n' "$dir" | $fern 2> "$dir/err25"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: $dir/tes2/latest.net is not a PureTD export" "$dir/err25"
if printf 'match gnubg:8 pubeval 2\n' | $fern 2> "$dir/err26"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: gnubg plies are 0..7, as in gnubg:2" "$dir/err26"
if printf 'set gnubg %s/no-gnubg\nmatch gnubg pubeval 2\n' "$dir" | $fern 2> "$dir/err27"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: cannot run match: cannot start gnubg as $dir/no-gnubg" "$dir/err27"
# A reference net takes the luck of the dice out: a line of its luck and
# the adjusted ppg after the result, the same at any thread count, on
# the progress lines too; a PureTD export may be the reference; off
# turns it off. A reference of other rules is refused.
printf 'set seed 2\nset threads 1\nset match reference %s/tes2/latest.net\nmatch %s/tes2/latest.net pubeval 8 4\n' "$dir" "$dir" | $fern > "$dir/vr1"
printf 'set seed 2\nset threads 3\nset match reference %s/tes2/latest.net\nmatch %s/tes2/latest.net pubeval 8 4\n' "$dir" "$dir" | $fern > "$dir/vr3"
grep -q "^${ts}match .* vs pubeval: 4/8 games  ppg [-+0-9.]*  se [0-9.]*  wins [0-9.]*%  [0-9.]*s, [0-9]*s left  adjusted [-+0-9.]*  se [0-9.]*$" "$dir/vr1"
grep -q "^${ts}match .* vs pubeval: luck by $dir/tes2/latest.net [-+0-9.]*  se [0-9.]*, adjusted [-+0-9.]*  se [0-9.]*$" "$dir/vr1"
grep 'luck by' "$dir/vr1" | sed 's/^[^ ]* //' > "$dir/vr1.luck"
grep 'luck by' "$dir/vr3" | sed 's/^[^ ]* //' > "$dir/vr3.luck"
test -s "$dir/vr1.luck" && cmp -s "$dir/vr1.luck" "$dir/vr3.luck"
printf 'set seed 2\nset match reference puretd:%s/ptd.bin\nset match reference off\nmatch pubeval pubeval 2\n' "$dir" | $fern > "$dir/vr4"
if grep -q 'luck by' "$dir/vr4"; then echo "expected no luck line"; exit 1; fi
printf 'set seed 2\nset match reference puretd:%s/ptd.bin\nmatch pubeval pubeval 2\n' "$dir" | $fern | grep -q "^${ts}match pubeval vs pubeval: luck by puretd:$dir/ptd.bin +0.0000  se 0.0000, adjusted +0.0000  se 0.0000$"
if printf 'set match reference %s/9.net\nmatch pubeval pubeval 2\n' "$run" | $fern 2> "$dir/err27b"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: match reference $run/9.net is [a-z]*, and the match is cubeless$" "$dir/err27b"
if printf 'set gammons off\nset match reference puretd:%s/ptd.bin\nmatch pubeval pubeval 2\n' "$dir" | $fern 2> "$dir/err27c"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 3: match reference puretd:$dir/ptd.bin: a PureTD cubeless net plays cubeless only, and the match is dmp$" "$dir/err27c"
if printf 'set match reference %s/nothing.net\nmatch pubeval pubeval 2\n' "$dir" | $fern 2> "$dir/err27d"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: cannot load $dir/nothing.net" "$dir/err27d"
# gnubg itself, where it is installed: against itself it breaks even.
if command -v gnubg > /dev/null; then
    printf 'set seed 2\nset threads 2\nmatch gnubg gnubg 4\nmatch %s/tes2/latest.net gnubg 4\n' "$dir" | $fern > "$dir/gnubg"
    grep -q "^${ts}match gnubg vs gnubg: cubeless, seed 2, games 4  ppg +0.0000  se 0.0000  wins 50.00%" "$dir/gnubg"
    grep -q "^${ts}match $dir/tes2/latest.net vs gnubg: cubeless, seed 2, games 4  ppg" "$dir/gnubg"
fi

# Population based training, driven from outside by tools/pbt.sh: a tiny
# population runs its generations, records its lineage and the winner's
# schedule, and a second run finds it done. The reference is a net of the
# same rules.
cat > "$dir/pbt.conf" <<CONF
FERN=$fern
setup='set encoding tesauro
set hidden 16'
training='set optimizer momentum
set batch 2'
rates=2
members=3
generations=2
interval=2
threads=1
reference=$dir/rates/latest.net
match_games=4
seed=5
CONF
sh tools/pbt.sh "$dir/pop" "$dir/pbt.conf" > "$dir/pbt.out"
grep -q "^${ts}g001 done at 4 games: best m0" "$dir/pbt.out"
test -f "$dir/pop/g001/m02/4.net"
[ "$(wc -l < "$dir/pop/lineage.tsv")" -eq 7 ]
[ "$(wc -l < "$dir/pop/schedule.tsv")" -eq 3 ]
grep -q "^0	m0.	-	init	" "$dir/pop/schedule.tsv"
head -1 "$dir/pop/lineage.tsv" | grep -q "	status	td	step	step_max$"
awk -F '\t' 'NR > 1 && ($10 !~ /^[0-9.]+$/ || $11 !~ /^-?[0-9.]+$/) { exit 1 }' "$dir/pop/lineage.tsv"
grep -q "exploit" "$dir/pop/g001/plan.tsv"
grep -q "^set optimizer momentum$" "$dir/pop/g001/m00.fern"
grep -q ", momentum 0.9 batch 2, " "$dir/pop/g001/m00.log"
sh tools/pbt.sh "$dir/pop" > "$dir/pbt2.out"
not grep -q "training to" "$dir/pbt2.out"
grep -q "the line of g001" "$dir/pbt2.out"
# Simulate a stop after lineage was published but before the completion
# marker: collection is repeated, with no duplicate generation rows.
cp "$dir/pop/lineage.tsv" "$dir/lineage.before"
cp "$dir/pop/schedule.tsv" "$dir/schedule.before"
rm "$dir/pop/g001/results.tsv"
sh tools/pbt.sh "$dir/pop" > "$dir/pbt3.out"
cmp -s "$dir/lineage.before" "$dir/pop/lineage.tsv"
cmp -s "$dir/schedule.before" "$dir/pop/schedule.tsv"
if sh tools/pbt.sh "$dir/nopop" 2> "$dir/err24"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}pbt: $dir/nopop/pbt.conf: missing" "$dir/err24"

# Net2Net: the loaded net grown wider and deeper plays exactly as it did,
# trains on from there, and bad growth is refused with its line.
printf 'load weights %s/tes2/latest.net\nset seed 5\nwiden 64\ndeepen 1\nwiden 64,96\nsave weights %s/grown.net\nset episodes 4\nset threads 2\nset checkpoints %s/grown\ntrain\n' "$dir" "$dir" "$dir" |
    $fern > "$dir/grow.out"
grep -q "^${ts}widened: net 64 relu tesauro, 2 games$" "$dir/grow.out"
grep -q "^${ts}deepened: net 64,64 relu,relu tesauro, 2 games$" "$dir/grow.out"
grep -q "^${ts}widened: net 64,96 relu,relu tesauro, 2 games$" "$dir/grow.out"
grep -q "net 64,96 relu,relu tesauro: training to 4 games from 2" "$dir/grow.out"
grep -q '"hidden": \[64, 96\]' "$dir/grown/config.json"
printf 'set seed 3\nset threads 2\nmatch %s/tes2/latest.net %s/grown.net 40\n' "$dir" "$dir" | $fern > "$dir/grow.match"
grep -q "ppg +0.0000  se 0.0000  wins 50.00%" "$dir/grow.match"
if printf 'widen 64\n' | $fern 2> "$dir/err25"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: nothing to widen: load weights first" "$dir/err25"
if printf 'load weights %s/tes2/latest.net\nwiden 16\n' "$dir" | $fern > /dev/null 2> "$dir/err26"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: layer 1 is 32 wide; widen cannot narrow it" "$dir/err26"
if printf 'load weights %s/tes2/latest.net\nwiden 64,64\n' "$dir" | $fern > /dev/null 2> "$dir/err27"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: widen takes a width per hidden layer" "$dir/err27"
if printf 'load weights %s/tes2/latest.net\ndeepen 2\n' "$dir" | $fern > /dev/null 2> "$dir/err28"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: the net has hidden layers 1 to 1" "$dir/err28"
if printf 'load weights %s/run/9.net\ndeepen 1\n' "$dir" | $fern > /dev/null 2> "$dir/err29"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: layer 1 is sigmoid; a layer can be added exactly only after relu" "$dir/err29"
# A narrower layer before the output plays as the net did.
printf 'load weights %s/grown.net\ndeepen 2 32\nsave weights %s/narrow.net\n' "$dir" "$dir" | $fern > "$dir/narrow.out"
grep -q "^${ts}deepened: net 64,96,32 relu,relu,relu tesauro, 2 games$" "$dir/narrow.out"
printf 'set seed 3\nset threads 2\nmatch %s/grown.net %s/narrow.net 40\n' "$dir" "$dir" | $fern > "$dir/narrow.match"
grep -q "ppg +0.0000  se 0.0000  wins 50.00%" "$dir/narrow.match"
if printf 'load weights %s/grown.net\ndeepen 1 32\n' "$dir" | $fern > /dev/null 2> "$dir/err29b"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: a narrower layer can be added exactly only before the output" "$dir/err29b"
if printf 'load weights %s/grown.net\ndeepen 2 128\n' "$dir" | $fern > /dev/null 2> "$dir/err29c"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: the new layer is at most 96 wide, as layer 2" "$dir/err29c"

# The backup: Bellman by default and not written; sextet and sampled are
# recorded in config.json, read back by resume, and named in the log.
grep -q "backup bellman," "$dir/out1"
not grep -q '"backup"' "$run/config.json"
printf 'set encoding tesauro\nset hidden 16\nset backup sextet\nset episodes 2\nset threads 2\nset seed 3\nset checkpoints %s/sextet\ntrain\n' "$dir" | $fern > "$dir/sextet.out"
grep -q "training to 2 games from 0, alpha 0.003, backup sextet," "$dir/sextet.out"
grep -q '"backup": "sextet"' "$dir/sextet/config.json"
sed -i.bak 's/"episodes": 2,/"episodes": 3,/' "$dir/sextet/config.json"
resume "$dir/sextet" > "$dir/sextet2.out"
grep -q "training to 3 games from 2, alpha 0.003, backup sextet," "$dir/sextet2.out"
printf 'set encoding tesauro\nset hidden 16\nset backup sampled\nset cube use on\nset episodes 2\nset threads 2\nset seed 3\nset checkpoints %s/sampled\ntrain\n' "$dir" | $fern > "$dir/sampled.out"
grep -q "backup sampled," "$dir/sampled.out"
grep -q '"backup": "sampled"' "$dir/sampled/config.json"
if printf 'set backup coin\n' | $fern 2> "$dir/err30"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: backup is bellman, sextet or sampled" "$dir/err30"

# The clamp: off by default and not written; on, it is named in the log,
# each checkpoint says how many targets it moved, and resume reads it back.
not grep -q 'clamp' "$dir/out1"
not grep -q '"clamp"' "$run/config.json"
printf 'set encoding tesauro\nset hidden 16\nset clamp on\nset cube use on\nset episodes 2\nset threads 2\nset seed 3\nset checkpoints %s/clamp\ntrain\n' "$dir" | $fern > "$dir/clamp.out"
grep -q "training to 2 games from 0, alpha 0.003, backup bellman clamped, sgd," "$dir/clamp.out"
grep -q "^${ts}games        2 .* max [-0-9.]*  clamped [0-9.]*%$" "$dir/clamp.out"
grep -q '"clamp": "on"' "$dir/clamp/config.json"
sed -i.bak 's/"episodes": 2,/"episodes": 3,/' "$dir/clamp/config.json"
resume "$dir/clamp" > "$dir/clamp2.out"
grep -q "training to 3 games from 2, alpha 0.003, backup bellman clamped," "$dir/clamp2.out"
printf 'set clamp on\nset clamp off\n' | $fern
if printf 'set clamp yes\n' | $fern 2> "$dir/err58"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: clamp is on or off$" "$dir/err58"

# The cube is decided at 0-ply, the only way: set cube ply is gone. Runs
# are version 3. A cubeful run from before, or one whose config.json says
# "cube ply", decided its cube at 1-ply and is refused; a run without the
# cube from before resumes, since nothing changed for it.
if printf 'set cube ply 0\n' | $fern 2> "$dir/err30b"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: unknown setting" "$dir/err30b"
grep -q '"version": 3,' "$dir/sampled/config.json"
not grep -q '"cube ply"' "$dir/sampled/config.json"
cp -R "$dir/sampled" "$dir/ply1"
sed -i.bak 's/"episodes": 2,/"episodes": 3, "cube ply": 1,/' "$dir/ply1/config.json"
if $fern --exec resume "$dir/ply1" 2> "$dir/err30c"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}$dir/ply1/config.json: a cubeful run from when the cube was decided at 1-ply" "$dir/err30c"
cp -R "$dir/sampled" "$dir/v2cube"
sed -i.bak 's/"version": 3,/"version": 2,/' "$dir/v2cube/config.json"
if $fern --exec resume "$dir/v2cube" 2> "$dir/err30d"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}$dir/v2cube/config.json: a cubeful run from when the cube was decided at 1-ply" "$dir/err30d"
cp -R "$dir/sextet" "$dir/v2nocube"
sed -i.bak -e 's/"version": 3,/"version": 2,/' -e 's/"episodes": 3,/"episodes": 4,/' "$dir/v2nocube/config.json"
resume "$dir/v2nocube" > "$dir/v2nocube.out"
grep -q "training to 4 games from 3, alpha 0.003, backup sextet," "$dir/v2nocube.out"
cp -R "$dir/sextet" "$dir/nocubeply"
sed -i.bak 's/"episodes": 3,/"episodes": 3, "cube ply": 0,/' "$dir/nocubeply/config.json"
if $fern --exec resume "$dir/nocubeply" 2> "$dir/err30e"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}$dir/nocubeply/config.json: cube ply: the cube is decided at 0-ply; remove the key$" "$dir/err30e"

# The encoding by name: tesauro trains and records its name; the retired
# table and tesauro+derived are refused, as setting, as run and as net.
printf 'set encoding tesauro\nset hidden 16\nset episodes 1\nset threads 1\nset seed 3\nset checkpoints %s/tes\ntrain\n' "$dir" > "$dir/tes.fern"
$fern "$dir/tes.fern" > "$dir/tes.out"
grep -q "net 16 relu tesauro: training to 1 games" "$dir/tes.out"
grep -q '"encoding": "tesauro"' "$dir/tes/config.json"
if printf 'set encoding table\n' | $fern 2> "$dir/err16"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: encoding is tesauro; tesauro+derived is retired" "$dir/err16"
for name in tesauro+derived tpd; do
    if printf 'set encoding %s\n' "$name" | $fern 2> "$dir/err16"; then echo "expected an error"; exit 1; fi
    grep -q "^${ts}line 1: encoding is tesauro; tesauro+derived is retired" "$dir/err16"
done
mkdir "$dir/oldtpd"
sed 's/"encoding": "tesauro"/"encoding": "tesauro+derived"/' "$dir/tes/config.json" > "$dir/oldtpd/config.json"
if $fern --exec resume "$dir/oldtpd" 2> "$dir/err17"; then echo "expected an error"; exit 1; fi
grep -q "encoding: tesauro+derived is retired; start a new tesauro run" "$dir/err17"
# A checkpoint of encoding 1, tesauro, is refused with its reason:
# the encoding is the 4 bytes after the magic, rules, layers, widths,
# activations and games (8 + 4 + 4 + 32 + 32 + 8 = 88).
cp "$dir/tes/latest.net" "$dir/oldtpd.net"
printf '\001\000\000\000' | dd of="$dir/oldtpd.net" bs=1 seek=88 conv=notrunc 2>/dev/null
if $fern --exec load weights "$dir/oldtpd.net" 2> "$dir/err18"; then echo "expected an error"; exit 1; fi
grep -q "cannot load $dir/oldtpd.net: a net of a retired encoding (the table or tesauro+derived); train a tesauro net$" "$dir/err18"
mkdir "$dir/oldtable"
sed '/"encoding"/d' "$dir/tes/config.json" > "$dir/oldtable/config.json"
if $fern --exec resume "$dir/oldtable" 2> "$dir/err17"; then echo "expected an error"; exit 1; fi
grep -q "encoding: the table encoding is retired; start a new run" "$dir/err17"

# The rest of gnubg's game commands: before a game, setting the dice and the
# cube, the cube's refusals, a computer that takes and then a human that
# drops, the players, and beavers.
printf 'take\ndrop\nplay\nend\nend game\nset dice 3 1\nset cube value 2\nshow dice\nshow turn\nset seed 4\nset cube use on\nset player 1 name you\nset player 0 human\nnew game\nset turn 1\nshow dice\nset dice 7\nset dice 2 1\nshow dice\nset turn 1\nset cube owner 0\ndouble\nset cube value 3\nset cube owner nobody\nset cube owner you\nset cube value 4096\nset turn you\nshow cube\ndouble\nset cube centre\nset cube value 1\nset turn 1\ndouble\nredouble\nset dice 21\nroll\nplay\nset player 0 fern\nplay\nset player 0 human\nset turn 0\ndouble\ndrop\nshow player\nset beavers 1\nset beavers 0\nshow beavers\nset player both name x\nset player both bogus\nset player 1 name fern\nset player both fern\n' |
    $fern > "$dir/game5"
grep -q "^The cube must have been offered before you can take it.$" "$dir/game5"
grep -q "^The cube must have been offered before you can drop it.$" "$dir/game5"
grep -q "^usage: end game|quiz$" "$dir/game5"
[ "$(grep -c "^No game in progress (type \`new game' to start one).$" "$dir/game5")" -eq 2 ]
grep -q "^There must be a game in progress to set the dice.$" "$dir/game5"
grep -q "^There must be a game in progress to set the cube.$" "$dir/game5"
grep -q "^No game in progress.$" "$dir/game5"
grep -q "^No game is being played.$" "$dir/game5"
grep -q "^Moves for fern must now be entered manually.$" "$dir/game5"
grep -q "^you has not rolled the dice.$" "$dir/game5"
grep -q "^You must specify two numbers from 1 to 6 for the dice.$" "$dir/game5"
grep -q "^The dice have been set to 2 and 1.$" "$dir/game5"
grep -q "^you has rolled 2 and 1.$" "$dir/game5"
grep -q "^fern now owns the cube.$" "$dir/game5"
grep -q "^You do not own the cube.$" "$dir/game5"
grep -q "^You must specify a legal cube value (see \`help set cube value').$" "$dir/game5"
grep -q "^Unknown player \`nobody'$" "$dir/game5"
grep -q "^you now owns the cube.$" "$dir/game5"
grep -q "^The cube has been set to 4096.$" "$dir/game5"
grep -q "^The cube is at 4096, and is owned by you.$" "$dir/game5"
grep -q "^The cube is already at its highest supported value ; you can't double any more.$" "$dir/game5"
grep -q "^The cube has been centred.$" "$dir/game5"
grep -q "^Beavers are disabled (see \`help set beavers').$" "$dir/game5"
[ "$(grep -c "^Please wait for fern to consider the cube before moving.$" "$dir/game5")" -eq 2 ]
grep -q "^It's not the computer's turn to play.$" "$dir/game5"
grep -q "^fern accepts the cube at 2.$" "$dir/game5"
grep -q "^fern doubles.$" "$dir/game5"
grep -q "^you refuses the cube and gives up 2 points.$" "$dir/game5"
grep -q "^fern wins a single game and 2 points.$" "$dir/game5"
grep -q "^  Type: human$" "$dir/game5"
grep -q "^fern does not allow beavers.$" "$dir/game5"
[ "$(grep -c "^No beavers allowed in money sessions.$" "$dir/game5")" -eq 2 ]
grep -q "^You must specify two player names.$" "$dir/game5"
grep -q "^usage: set player <player> human|fern|name <name>$" "$dir/game5"
grep -q "^\`fern' is not a valid name.$" "$dir/game5"
grep -q "^Moves for you will now be played by fern.$" "$dir/game5"
# Resignation, as gnubg 1.08 words it: before a game, by either human
# side, declined and not offered again smaller, refusals while one waits,
# the margin and Match ID, and accepted at the cube's value.
printf 'resign\naccept\nreject\nagree\nset seed 5\nset cube use on\nset player 1 name you\nset player 0 human\nnew game\ndecline\nresign foo\nresign 4\nresign\nshow board\nroll\nmove 24/23\ndouble\nset turn 0\nshow turn\nresign\nreject\nresign\nresign single\nresign gammon\nreject\nresign\nset cube value 2\nresign g\naccept\nnew game\nset turn 0\ndouble\nresign backgammon\ntake\nagree\n' |
    $fern > "$dir/resign"
grep -q "^You must be playing a game if you want to resign it.$" "$dir/resign"
grep -q "^You can only accept if the cube or a resignation has been offered.$" "$dir/resign"
grep -q "^You can only reject if the cube or a resignation has been offered.$" "$dir/resign"
grep -q "^No game in progress (type \`new game' to start one).$" "$dir/resign"
grep -q "^No resignation was offered.$" "$dir/resign"
grep -q "^Unknown keyword \`foo' (see \`help resign').$" "$dir/resign"
grep -q "^Unknown keyword \`4' (see \`help resign').$" "$dir/resign"
grep -q "^you offers to resign a single game.$" "$dir/resign"
grep -q ", resigns single game$" "$dir/resign"
grep -q "^Please resolve the resignation first.$" "$dir/resign"
grep -q "^Please wait for fern to consider the resignation before moving.$" "$dir/resign"
grep -q "^You are only allowed to double if you are on roll.$" "$dir/resign"
grep -q "^you has offered to resign a single game.$" "$dir/resign"
grep -q "^fern has already declined your offer of a single game.$" "$dir/resign"
grep -q "^fern offers to resign a single game.$" "$dir/resign"
grep -q "^you declines the single game.$" "$dir/resign"
grep -q "^fern declines the gammon.$" "$dir/resign"
grep -q "^fern has already declined your offer of a gammon.$" "$dir/resign"
grep -q "^fern accepts and wins a gammon.$" "$dir/resign"
grep -q "^fern wins a gammon and 4 points.$" "$dir/resign"
grep -q "^you offers to resign a backgammon.$" "$dir/resign"
grep -q "^fern accepts and wins a backgammon.$" "$dir/resign"
grep -q "^fern wins a backgammon and 3 points.$" "$dir/resign"
# set matchid reads back every board drawn above, with its Position ID:
# the same two IDs are drawn again. Then gnubg's refusals, and fern's.
ids() {
    sed -n 's/^ ferngammon      Position ID: //p' "$1" > "$dir/ids.pos"
    sed -n 's/^                 Match ID   : //p' "$1" > "$dir/ids.mid"
    paste -d' ' "$dir/ids.pos" "$dir/ids.mid" | sort -u
}
ids "$dir/resign" > "$dir/matchids"
[ "$(wc -l < "$dir/matchids")" -ge 8 ]
{ printf 'set cube use on\nset player both human\nnew game\n'
  awk '{print "set board " $1 "\nset matchid " $2 "\nshow board"}' \
      "$dir/matchids"; } | $fern > "$dir/matchid"
ids "$dir/matchid" > "$dir/matchids2"
[ -z "$(comm -23 "$dir/matchids" "$dir/matchids2")" ]
printf 'set matchid cAkAAAAAAAAA\nset seed 4\nset cube use on\nset player 1 name you\nnew session\nset matchid EgEAADAAEAAA\nshow score\nset matchid cIkOAAAAAAAA\nset matchid\nset matchid !!!!\nset matchid cAkAAAAAAAA\nset matchid cIkPAAAAAAAA\nset matchid 8AkAAAAAAAAA\nset matchid cAmgAAAAAAAA\nset cube use off\nnew game\nset matchid cQkAAAAAAAAA\nset matchid cIkOAAAAAAAA\n' |
    $fern > "$dir/matchid2"
grep -q "^There must be a game in progress to set the match ID.$" "$dir/matchid2"
grep -q "^The cube has been set to 4.$" "$dir/matchid2"
grep -q "^The score (after 0 games) is: fern 3, you 2 (money session, without Jacoby rule).$" "$dir/matchid2"
grep -q "^                 Match ID   : EgEAADAAEAAA$" "$dir/matchid2"
grep -q "^The dice have been set to 5 and 3.$" "$dir/matchid2"
grep -q "^Usage: set matchid <matchid>$" "$dir/matchid2"
grep -q "^Illegal match ID '!!!!'$" "$dir/matchid2"
grep -q "^Illegal match ID 'cAkAAAAAAAA'$" "$dir/matchid2"
grep -q "^Illegal match ID 'cIkPAAAAAAAA'$" "$dir/matchid2" # a die of 7
grep -q "^Illegal match ID '8AkAAAAAAAAA'$" "$dir/matchid2" # Crawford
grep -q "^fern has no match play; 'cAmgAAAAAAAA' is a match to 5 points.$" "$dir/matchid2"
grep -q "^The cube is disabled (see \`help set cube use').$" "$dir/matchid2"
grep -q "^                 Match ID   : cIkOAAAAAAAA$" "$dir/matchid2"
# fern answers by the net at 0-ply, as hint advises: the first offer, in
# rising order, that hint would accept is the one fern accepts. A
# backgammon is the most a game is worth, so it is always accepted. The
# cube is turned, so that under jacoby gammons count.
printf 'load weights %s/9.net\nset seed 5\nset cube use on\nset jacoby on\nset player 1 name you\nset player 0 human\nnew game\nset turn 1\nset board BgAAAAAA/P8BAA\nset cube value 2\nset cube owner 1\nresign\nhint\nreject\nresign gammon\nhint\nreject\nresign backgammon\nhint\n' "$run" |
    $fern > "$dir/resign2"
[ "$(grep -c "^Equity before resignation : [-+][0-9.]*$" "$dir/resign2")" -eq 3 ]
grep -q "^Equity after resignation : +3.000 ([-+][0-9.]*)$" "$dir/resign2"
[ "$(grep "^Correct resign decision : " "$dir/resign2" | tail -1)" = "Correct resign decision : Accept" ]
first=$(grep "^Correct resign decision : " "$dir/resign2" | grep -n Accept | head -1 | cut -d: -f1)
printf 'load weights %s/9.net\nset seed 5\nset cube use on\nset jacoby on\nset player 1 name you\nset player 0 human\nnew game\nset turn 1\nset board BgAAAAAA/P8BAA\nset cube value 2\nset cube owner 1\nset player 0 fern\nresign\nresign gammon\nresign backgammon\n' "$run" |
    $fern > "$dir/resign3"
kind=$(sed -n "${first}p" <<KINDS
single game
gammon
backgammon
KINDS
)
grep -q "^fern accepts and wins a $kind.$" "$dir/resign3"
[ "$(grep -c "^fern declines the " "$dir/resign3")" -eq $((first - 1)) ]
# At dmp every resignation is worth a point.
printf 'set cube use off\nset gammons off\nset seed 5\nnew game\nresign backgammon\n' | $fern > "$dir/resign4"
grep -q "^fern accepts and wins a backgammon.$" "$dir/resign4"
grep -q "^fern wins a single game and 1 point.$" "$dir/resign4"
# Under jacoby with the cube centred, a gammon resigned at cube 4 is a
# single game: hint says +1.000 as gnubg 1.08 does, and it scores 4 points
# where gnubg scores 8.
printf 'load weights %s/9.net\nset cube use on\nset jacoby on\nset player 1 name you\nset player 0 human\nnew game\nset turn 1\nset board BgAAAAAA/P8BAA\nset cube value 4\nresign gammon\nhint\naccept\n' "$run" |
    $fern > "$dir/resign5"
grep -q "^Equity after resignation : +1.000 ([-+][0-9.]*)$" "$dir/resign5"
grep -q "^fern wins a single game and 4 points.$" "$dir/resign5"
# end game: the computer plays both sides to the finish. A cube hint with a
# net of the game's rules, on the centred cube and on an owned one.
printf 'load weights %s/9.net\nset seed 4\nset cube use on\nset jacoby on\nset player 1 name you\nnew game\nhint\nset cube owner 1\nhint\nend game\n' "$run" |
    $fern > "$dir/game6"
grep -q "^Cube analysis$" "$dir/game6"
grep -q "^[123]\. No double  *[-+][0-9.]*" "$dir/game6"
grep -q "^[123]\. Double, take  *[-+][0-9.]*" "$dir/game6"
grep -q "^[23]\. Redouble, pass  *+1.000  ([-+][0-9.]*)$" "$dir/game6"
grep -q "^Proper cube action: " "$dir/game6"
grep -q " wins a .* point.*\.$" "$dir/game6"
grep -q "^The score (after 1 game) is: " "$dir/game6"

# With the game won, the net doubles and the human drops; then the human
# doubles and the net drops. The cube is decided at 0-ply, by values alone,
# so the race's exact values come from a database: two on the 2 point
# against two on the opponent's 4 point.
printf 'set cube use on\nset jacoby on\nset threads 2\nbearoff build 2 6 %s/won.db\n' "$dir" | $fern > /dev/null
printf 'load weights %s/9.net\nload bearoff %s/won.db\nset seed 4\nset cube use on\nset jacoby on\nset player 1 name you\nnew game\nset turn 0\nset board GAAAMAAAAAAAAA\nplay\nhint\ndrop\nset turn 1\nset board GAAAMAAAAAAAAA\ndouble\n' "$run" "$dir" |
    $fern > "$dir/game7"
grep -q "^fern doubles.$" "$dir/game7"
grep -q "^Proper cube action: Double, pass$" "$dir/game7"
grep -q "^you refuses the cube and gives up 1 point.$" "$dir/game7"
grep -q "^you doubles.$" "$dir/game7"
grep -q "^fern refuses the cube and gives up 1 point.$" "$dir/game7"
grep -q "^The score (after 2 games) is: fern 1, you 1 " "$dir/game7"
# The tutor on the cube, in the same won race: holding loses, and so does
# taking the net's double; a blunder is named as one.
printf 'load weights %s/9.net\nload bearoff %s/won.db\nset seed 4\nset cube use on\nset jacoby on\nset player 1 name you\nset tutor blunder\nnew game\nset turn 0\nset board GAAAMAAAAAAAAA\nplay\ntake\nnew game\nset turn 1\nset board GAAAMAAAAAAAAA\nroll\n' "$run" "$dir" |
    $fern > "$dir/tutor2"
grep -q "^Tutor (blunder): take loses [0-9]\.[0-9][0-9][0-9]; the best action was drop\.$" "$dir/tutor2"
grep -q "^Tutor (blunder): no double loses [0-9]\.[0-9][0-9][0-9]; the best action was double\.$" "$dir/tutor2"
# The same with single letters: d drops when doubled and doubles on roll;
# then t takes and r rolls. The same won race as above.
printf 'load weights %s/9.net\nload bearoff %s/won.db\nset seed 4\nset cube use on\nset jacoby on\nset player 1 name you\nnew game\nset turn 0\nset board GAAAMAAAAAAAAA\nplay\nd\nset turn 1\nset board GAAAMAAAAAAAAA\nd\nnew game\nset turn 0\nset board GAAAMAAAAAAAAA\nplay\nt\nset turn 1\nr\nshow dice\n' "$run" "$dir" |
    $fern > "$dir/game8"
grep -q "^you refuses the cube and gives up 1 point.$" "$dir/game8"
grep -q "^you doubles.$" "$dir/game8"
grep -q "^fern refuses the cube and gives up 1 point.$" "$dir/game8"
grep -q "^you accepts the cube at 2.$" "$dir/game8"
grep -q "^you has rolled [1-6] and [1-6].$" "$dir/game8"
# fern offers to resign a race it has lost for sure: five on its 6 point
# against one on its opponent's ace. A decline holds until the game moves;
# the next offer is accepted.
printf 'set cube use on\nset jacoby on\nset threads 2\nbearoff build 5 6 %s/lost.db\n' "$dir" | $fern > /dev/null
printf 'load weights %s/9.net\nload bearoff %s/lost.db\nset seed 4\nset cube use on\nset jacoby on\nset player 1 name you\nnew game\nset turn 0\nset board AQAAgA8AAAAAAA\nplay\nreject\nnew game\nset turn 0\nset board AQAAgA8AAAAAAA\nplay\naccept\n' "$run" "$dir" |
    $fern > "$dir/resign5"
[ "$(grep -c "^fern offers to resign a single game.$" "$dir/resign5")" -eq 2 ]
grep -q "^you declines the single game.$" "$dir/resign5"
grep -q "^fern moves 6/3 6/3 6/3 6/3.$" "$dir/resign5"
grep -q "^you accepts and wins a single game.$" "$dir/resign5"
grep -q "^you wins a single game and 1 point.$" "$dir/resign5"
# The quiz on the cube: you double in a lost race and bob drops, then bob
# holds in a race to double in, doubles, and you take. Two humans, so
# each is named, and a database, so the losses are exact at any depth.
printf 'load weights %s/9.net\nload bearoff %s/lost.db\nset seed 4\nset cube use on\nset jacoby on\nset player both human\nset player 0 name bob\nset player 1 name you\nset quiz blunder\nset quiz ply 2\nnew game\nset turn 1\nset board AQAAgA8AAAAAAA\ndouble\ndrop\nquiz\n6/5\ndouble\nroll\ntake\nnew game\nset turn 0\nset board GAAAMAAAAAAAAA\nroll\nset turn 0\nset board GAAAMAAAAAAAAA\ndouble\ntake\nset dice 6 5\nmove\nquiz\ndrop\ndouble\nroll\ntake\npass\nset quiz ply 1\nquiz\n' "$run" "$dir" |
    $fern > "$dir/quiz5"
grep -q "^You made 1 error of 0.080 or more, losing [0-9.]*\. bob made 1 error of 0.080 or more, losing [0-9.]*\. Type \`quiz' to go over them, or \`new game' to play on.$" "$dir/quiz5"
grep -q "^Error 1 of 2: you doubled, which loses [0-9.]*\.$" "$dir/quiz5"
grep -q "^The question is whether to \`double', or to \`roll' without doubling.$" "$dir/quiz5"
grep -q "^double loses [0-9.]*\. Try again, or \`give up'.$" "$dir/quiz5"
grep -q "^Passed. In the game: double, loses [0-9.]*\.$" "$dir/quiz5"
grep -q "^        Now:         no double, the best.$" "$dir/quiz5"
grep -q "^Error 2 of 2: bob dropped the cube, which loses 3.000.$" "$dir/quiz5"
grep -q "^The quiz is over: 2 of 2 passed, 1 at the first try.$" "$dir/quiz5"
grep -q "^Error 1 of 2: bob rolled without doubling, which loses [0-9.]*\.$" "$dir/quiz5"
grep -q "^Error 2 of 2: you took the cube, which loses 0.660.$" "$dir/quiz5"
[ "$(grep -c " Cube offered at 2$" "$dir/quiz5")" -ge 4 ]
grep -q "^The question is whether to \`take' or \`drop'.$" "$dir/quiz5"
grep -q "^take loses 0.660. Try again, or \`give up'.$" "$dir/quiz5"
grep -q "^        Now:         drop, the best.$" "$dir/quiz5"
# fern's own choices are not asked: after end game it plays your side.
printf 'load weights %s/9.net\nload bearoff %s/lost.db\nset seed 4\nset cube use on\nset jacoby on\nset player 1 name you\nset quiz blunder\nnew game\nset turn 1\nset board AQAAgA8AAAAAAA\nend game\n' "$run" "$dir" |
    $fern > "$dir/quiz6"
grep -q "wins a " "$dir/quiz6"
not grep -q "Type \`quiz'" "$dir/quiz6"
# Refusals of move, set board, set turn, hint and the cube without it.
printf 'set board x\nset turn 1\nset seed 4\nset player 1 name you\nnew game\nmove\nmove 24/1\nset board\nset board x\nset board AAAAAAAAAAAAAA\nset turn\nset turn nobody\nshow turn\nhint 0\nhint 1 2\ndouble\nset cube value 2\nshow cube\n' |
    $fern > "$dir/game8"
grep -q "^There must be a game in progress to set the board.$" "$dir/game8"
grep -q "^There must be a game in progress to set a player on roll.$" "$dir/game8"
grep -q "^You must specify a move (type \`help move' for instructions).$" "$dir/game8"
grep -q "^Illegal or unparsable move.$" "$dir/game8"
grep -q "^You must specify a position (see \`help set board').$" "$dir/game8"
[ "$(grep -c "^Illegal position.$" "$dir/game8")" -eq 2 ]
grep -q "^Which player do you want to set on roll?$" "$dir/game8"
grep -q "^Unknown player \`nobody'$" "$dir/game8"
grep -q "^you is on move.$" "$dir/game8"
[ "$(grep -c "^usage: hint \[count\]$" "$dir/game8")" -eq 2 ]
[ "$(grep -c "^The cube is not in use (see \`set cube use').$" "$dir/game8")" -eq 2 ]
grep -q "^The cube is not in use.$" "$dir/game8"

# selfplay and bench report what they ran; bad counts are refused.
printf 'set seed 3\nselfplay 10\nset cube use on\nselfplay 10\nset hidden 16\nbench 1 5\n' | $fern > "$dir/self"
grep -q "^${ts}cubeless, seed 3, 10 games in " "$dir/self"
grep -q "^${ts}cubeful, seed 3, 10 games in " "$dir/self"
grep -q "^dropped  *[0-9.]*%$" "$dir/self"
grep -q "^plies/game  *[0-9.]*$" "$dir/self"
grep -q "^${ts}cubeful, .*1 slots, 1 threads: [0-9.]* us/ply" "$dir/self"
if printf 'selfplay 0\n' | $fern 2> "$dir/err30"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: selfplay <games>" "$dir/err30"
if printf 'bench 0\n' | $fern 2> "$dir/err31"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: bench <threads> \[plies\]" "$dir/err31"
$fern --exec help > "$dir/help"
grep -q 'FERN_GUI_HTML' "$dir/help"
$fern --exec 'help set cube' > "$dir/help-set"
grep -q '^set cube value <n>' "$dir/help-set"
grep -q '^set cube use on|off' "$dir/help-set"
if grep -qv '^set cube' "$dir/help-set"; then echo "help set cube: other lines"; exit 1; fi
$fern --exec 'help set beavers' | grep -q '^set beavers 0'
$fern --exec 'help move' > "$dir/help-move"
grep -q '^ *a source alone plays one die' "$dir/help-move"
$fern --exec 'help take' | grep -q '^double | take | drop'
if printf 'help zzz\n' | $fern 2> "$dir/err-help"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: no command starts with \`zzz'" "$dir/err-help"
for bad in 'gui 65536' 'gui x' 'gui 1 2'; do
    if printf '%s\n' "$bad" | $fern 2> "$dir/err32"; then
        echo "expected an error: $bad"; exit 1
    fi
    grep -q "^${ts}line 1: usage: gui \[port\], a port is 0..65535$" "$dir/err32"
done

# A whole game, X's plays from a file. Borne-off checkers sit in a tray
# right of the board, in rows of 3 filled from the border outwards.
(printf 'set seed 7\nset player 1 name you\nnew game\n'; cat test/data/game-seed7.plays) | $fern > "$dir/game3"
grep -q "^you wins a single game and 1 point.$" "$dir/game3"
grep -q "^The score (after 1 game) is: fern 0, you 1 (money session, without the cube).$" "$dir/game3"
grep -q "^ |                  |   |                  | XXX Rolled 62$" "$dir/game3"
# Rolls are shown higher die first, as gnubg shows them.
not grep -q "Rolled \(1[2-6]\|2[3-6]\|3[4-6]\|4[56]\|56\)" "$dir/game3"
grep -q "^ |                  |   |             X  X | XXX 0 points$" "$dir/game3"
grep -q "^ |                  |   |                7 |$" "$dir/game3" # 7 on a point
grep -q "^ |                  |   |                O | OO$" "$dir/game3" # 3, then 2
grep -q "^fern rolls 6, you rolls 3.$" "$dir/game3" # the next game starts
# A sample of hard decisions (docs/rollouts.md): a file the reader accepts,
# its provenance, the same at any thread count, and its errors.
printf 'load weights %s/cubeful/latest.net\nset seed 3\nset threads 1\nset sample ply 1\nsample 3 %s/s1.bm\n' "$dir" "$dir" | $fern > "$dir/sample1"
grep -q "^${ts}sample $dir/s1.bm: cubeful, ply 1, seed 3, 3 games, [0-9]* plies; cube [0-9]* of [0-9]* kept, move [0-9]* of [0-9]*; [0-9]* records  [0-9.]*s$" "$dir/sample1"
head -1 "$dir/s1.bm" | grep -q '^fernbm 2$'
grep -q '^sample.cube-screen-ply   0$' "$dir/s1.bm"
# A version 1 file, whose cube was decided at 1-ply, is refused.
sed '1s/fernbm 2/fernbm 1/' "$dir/s1.bm" > "$dir/v1.bm"
if printf 'load weights %s/cubeful/latest.net\nrollout %s/v1.bm %s/v1out.bm\n' "$dir" "$dir" "$dir" | $fern > /dev/null 2> "$dir/errv1"; then echo "expected an error"; exit 1; fi
grep -q "a fernbm 1 file, whose cube was decided at 1-ply: sample and roll out again" "$dir/errv1"
grep -q '^net.rules                cubeful$' "$dir/s1.bm"
grep -q '^sample.ply               1$' "$dir/s1.bm"
grep -q '^sample.games             3$' "$dir/s1.bm"
grep -q "^net.file                 $dir/cubeful/latest.net$" "$dir/s1.bm"
test -s "$dir/s1.bm.games"
test ! -e "$dir/s1.bm.tmp"
printf 'load weights %s/cubeful/latest.net\nset seed 3\nset threads 3\nset sample ply 1\nsample 3 %s/s3.bm\n' "$dir" "$dir" | $fern > /dev/null
cmp -s "$dir/s1.bm" "$dir/s3.bm"
cmp -s "$dir/s1.bm.games" "$dir/s3.bm.games"
printf 'load weights %s/cubeful/latest.net\nset seed 3\nset sample ply 0\nset sample decisions 50\nsample 100 %s/sd.bm\n' "$dir" "$dir" | $fern > "$dir/sample4"
grep -q "^${ts}sample $dir/sd.bm: cubeful, ply 0, seed 3, [0-9]* games, .* \([5-9][0-9]\|[1-9][0-9][0-9]\) records  [0-9.]*s$" "$dir/sample4"
if printf 'set sample decisions 0\n' | $fern 2> "$dir/err41"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: sample decisions is off or a positive number$" "$dir/err41"
if printf 'sample 3 %s/x.bm\n' "$dir" | $fern 2> "$dir/err22"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: sample needs a net: load weights <file>$" "$dir/err22"
if printf 'load weights %s/cubeful/latest.net\nwiden 32\nsample 3 %s/x.bm\n' "$dir" "$dir" | $fern > /dev/null 2> "$dir/err23"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 3: sample needs a net as loaded from a checkpoint" "$dir/err23"
if printf 'sample 0 %s/x.bm\n' "$dir" | $fern 2> "$dir/err24"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: sample <games> <out>$" "$dir/err24"
if printf 'set sample ply 5\n' | $fern 2> "$dir/err25"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: sample ply is 0..4$" "$dir/err25"
if printf 'set sample candidates 1\n' | $fern 2> "$dir/err26"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: sample candidates is 2 or more$" "$dir/err26"
if printf 'set sample delta -1\n' | $fern 2> "$dir/err27"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: sample delta is an equity of at least 0$" "$dir/err27"
if printf 'load weights %s/cubeful/latest.net\nset seed 3\nset sample delta 0\nset sample cube-delta 0\nset sample ply 0\nsample 1 %s/x.bm\n' "$dir" "$dir" | $fern > /dev/null 2> "$dir/err28"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 6: no decision was close enough to keep in 1 games" "$dir/err28"
test ! -e "$dir/x.bm"
test ! -e "$dir/x.bm.tmp"

# A sample rolled out, briefly: a benchmark the reader accepts, the same in
# shards, continued when run again, and its errors. Cubeless with variance
# reduction off, for speed; test/test.c covers the cube and the rest.
printf 'load weights %s/tes2/latest.net\nset seed 3\nset sample ply 0\nset sample candidates 2\nset sample delta 0.02\nsample 1 %s/s0.bm\n' "$dir" "$dir" | $fern > /dev/null
roll='set threads 2\nset seed 4\nset rollout truncate 2\nset rollout vr off\n'
printf "load weights %s/tes2/latest.net\n$roll"'rollout %s/s0.bm %s/b.bm\n' "$dir" "$dir" "$dir" | $fern > "$dir/roll1"
grep -q "^${ts}rollout $dir/b.bm: record 1 of [0-9]* (1 of the sample), 2 alternatives" "$dir/roll1"
grep -q "^${ts}rollout $dir/b.bm: cubeless, [0-9]* records, 1296 games each, vr off, truncate 2, seed 4  [0-9.]*s$" "$dir/roll1"
grep -q '^rollout.truncate         2$' "$dir/b.bm"
grep -q '^rollout.games            1296$' "$dir/b.bm"
grep -q '^rollout.vr               off$' "$dir/b.bm"
grep -q '^rollout.build-cpu        ' "$dir/b.bm"
grep -q "double when min(dt, 1) > nd" "$dir/b.bm"
not grep -q "action is what the sampler did" "$dir/b.bm"
printf "load weights %s/tes2/latest.net\n$roll"'rollout %s/s0.bm %s/b0.bm 0/2\nrollout %s/s0.bm %s/b1.bm 1/2\n' "$dir" "$dir" "$dir" "$dir" "$dir" | $fern > /dev/null
grep -q '^rollout.shard            1/2$' "$dir/b1.bm"
sed -n '/^end$/,$p' "$dir/b.bm" | sed 1d | awk 'NR % 2 == 1' > "$dir/even"
sed -n '/^end$/,$p' "$dir/b0.bm" | sed 1d > "$dir/even0"
test -s "$dir/even"
cmp -s "$dir/even" "$dir/even0"
printf "load weights %s/tes2/latest.net\n$roll"'rollout %s/s0.bm %s/b.bm\n' "$dir" "$dir" "$dir" | $fern > "$dir/roll2"
grep -q "^${ts}rollout $dir/b.bm: \([0-9]*\) of \1 records done, continuing$" "$dir/roll2"
printf 'merge %s/m.bm %s/s0.bm %s/b%%d.bm 2\n' "$dir" "$dir" "$dir" | $fern > "$dir/merge1"
grep -q "^${ts}merged 2 shards into $dir/m.bm$" "$dir/merge1"
cmp -s "$dir/m.bm" "$dir/b.bm"
if printf 'merge %s/m.bm %s/s0.bm %s/b0.bm\n' "$dir" "$dir" "$dir" | $fern 2> "$dir/err35"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: $dir/b0.bm is a shard of 2, but 1 were given$" "$dir/err35"
if printf 'merge %s/m.bm\n' "$dir" | $fern 2> "$dir/err36"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: merge <out> <sample> <shard>..." "$dir/err36"
# noise: the gradient's noise under each backup, a line a layer; the same
# at any thread count; refused without a net or with too few positions.
printf 'load weights %s/cubeful/latest.net\nset seed 3\nset threads 1\nnoise 200\n' "$dir" | $fern > "$dir/noise1"
grep -q "^${ts}noise: cubeful, seed 3, [0-9]* positions ([0-9]* cube) in [0-9]* games  td rms [0-9.]*  dice rms sextet [0-9.]* sampled [0-9.]*  design effect [-0-9.e+]*$" "$dir/noise1"
grep -q "^${ts}noise layer 1 .* weights  |G|^2 .* scale bellman .* sextet .* sampled " "$dir/noise1"
grep -q "^${ts}noise output .* weights  |G|^2 " "$dir/noise1"
grep -q "^${ts}noise all .* weights  |G|^2 " "$dir/noise1"
printf 'load weights %s/cubeful/latest.net\nset seed 3\nset threads 3\nnoise 200\n' "$dir" | $fern > "$dir/noise3"
test "$(grep 'noise all' "$dir/noise1" | cut -d' ' -f2-)" = "$(grep 'noise all' "$dir/noise3" | cut -d' ' -f2-)"
if printf 'noise 100\n' | $fern 2> "$dir/errn1"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: noise needs a net: load weights <file>$" "$dir/errn1"
if printf 'noise 1\n' | $fern 2> "$dir/errn2"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: noise <positions>, at least 2$" "$dir/errn2"
# Scored: the rollout's own net, with the provenance merge copied.
test -s "$dir/m.bm.games"
printf 'load weights %s/tes2/latest.net\nset threads 2\nscore %s/m.bm %s/d.txt\n' "$dir" "$dir" "$dir" | $fern > "$dir/score1"
grep -q "^${ts}score $dir/m.bm: cubeless, ply 0: move   *[0-9]* decisions  loss [0-9.]* +/- [0-9.]*  best [0-9.]*%  missed 0  (1 games)$" "$dir/score1"
grep -q "^0 move [A-Za-z0-9+/]\{14\} [0-9.]* [01] 0$" "$dir/d.txt"
# Paired: a net against itself differs by nothing; and each checkpoint of a
# run against the one before.
printf 'set threads 2\nscore %s/m.bm %s/tes2/latest.net %s/tes2/latest.net\n' "$dir" "$dir" "$dir" | $fern > "$dir/score2"
grep -q "^${ts}score $dir/m.bm: cubeless, ply 0: move   *[0-9]* decisions  a [0-9.]*  b [0-9.]*  a-b +0.0000 +/- 0.0000  differ 0  missed 0 0  (1 games)$" "$dir/score2"
grep -q "^${ts}score $dir/m.bm: cubeless, ply 0: move   *[0-9]* decisions  a [0-9.]*  b [0-9.]*  a-b +0.0000 +/- 0.0000  where neither missed; misses charged a 0.0000  b 0.0000$" "$dir/score2"
# ... and split by class of position, none by the cube's on a cubeless one.
grep -q "^${ts}score $dir/m.bm: cubeless, ply 0: move   *[0-9]* decisions  a [0-9.]*  b [0-9.]*  a-b +0.0000 +/- 0.0000  where neither missed, \(no contact\|\(not \)\{0,1\}behind, \(<2\|2+\) back\)$" "$dir/score2"
if grep -q "where neither missed, cube" "$dir/score2"; then echo "cube classes on a cubeless benchmark"; exit 1; fi
# With a cap, the lines where neither missed say so, the others do not.
printf 'set threads 2\nset score cap 0.05\nscore %s/m.bm %s/tes2/latest.net %s/tes2/latest.net\n' "$dir" "$dir" "$dir" | $fern > "$dir/score2c"
grep -q "^${ts}score $dir/m.bm: cubeless, ply 0: move   *[0-9]* decisions  a [0-9.]*  b [0-9.]*  a-b +0.0000 +/- 0.0000  where neither missed, each loss capped at 0.05; misses charged a 0.0000  b 0.0000$" "$dir/score2c"
grep -q "^${ts}score $dir/m.bm: cubeless, ply 0: move   *[0-9]* decisions  a [0-9.]*  b [0-9.]*  a-b +0.0000 +/- 0.0000  where neither missed, each loss capped at 0.05, \(no contact\|\(not \)\{0,1\}behind, \(<2\|2+\) back\)$" "$dir/score2c"
grep -q "differ 0  missed 0 0  (1 games)$" "$dir/score2c"
if printf 'set score cap 0\n' | $fern 2> "$dir/errcap"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: score cap is off or an equity above 0$" "$dir/errcap"
mkdir "$dir/run2" && cp "$dir/tes2/latest.net" "$dir/run2/1.net" && cp "$dir/tes2/latest.net" "$dir/run2/2.net"
printf 'set threads 2\nscore-run %s/m.bm %s/run2\n' "$dir" "$dir" | $fern > "$dir/score3"
grep -q "^${ts}score $dir/m.bm: cubeless, ply 0: *1  loss [0-9.]* +/- [0-9.]*  best [0-9.]*%  missed 0$" "$dir/score3"
grep -q "^${ts}score $dir/m.bm: cubeless, ply 0: *2  loss [0-9.]* +/- [0-9.]*  best [0-9.]*%  missed 0  vs 1 +0.0000 +/- 0.0000$" "$dir/score3"
grep -q "^${ts}score $dir/m.bm: 2 checkpoints of $dir/run2  [0-9.]*s$" "$dir/score3"
# A PureTD net as a side: against itself it differs by nothing; against a
# fern net it is scored; a dmp one is refused on a cubeless benchmark.
printf 'score %s/m.bm puretd:%s/ptd.bin puretd:%s/ptd.bin\n' "$dir" "$dir" "$dir" | $fern > "$dir/score4"
grep -q "^${ts}score $dir/m.bm: cubeless, ply 0: move   *[0-9]* decisions  a [0-9.]*  b [0-9.]*  a-b +0.0000 +/- 0.0000  differ 0  missed [0-9]* [0-9]*  (1 games)$" "$dir/score4"
printf 'score %s/m.bm puretd:%s/ptd.bin %s/tes2/latest.net\n' "$dir" "$dir" "$dir" | $fern > "$dir/score5"
grep -q "^${ts}score $dir/m.bm: a puretd:$dir/ptd.bin, b $dir/tes2/latest.net  [0-9.]*s$" "$dir/score5"
{
    printf 'BGNV\002\000\000\000perspective196'
    head -c 50 /dev/zero
    printf '\001\000\000\000\304\000\000\000\000\000\000\000\000\000\000\000\020\000\000\000'
    head -c $(( (196 * 16 + 16 + 16 + 1) * 4 )) /dev/zero
} > "$dir/ptd-dmp.bin"
if printf 'score %s/m.bm puretd:%s/ptd-dmp.bin %s/tes2/latest.net\n' "$dir" "$dir" "$dir" | $fern 2> "$dir/err45"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: a PureTD dmp net plays dmp only, the benchmark is of cubeless$" "$dir/err45"
# A PureTD net as the loaded net: it samples and rolls out, its export's
# hash in the header; what needs fern's weights is refused.
ptd='set threads 2\nset seed 4\nset rollout truncate 2\nset rollout vr off\n'
printf "load weights puretd:%s/ptd.bin\nset seed 3\nset sample ply 0\nset sample decisions 4\nsample 2 %s/ps.bm\n$ptd"'rollout %s/ps.bm %s/pb.bm 0/27\nscore %s/m.bm\n' "$dir" "$dir" "$dir" "$dir" "$dir" | $fern > "$dir/ploaded"
grep -q "^${ts}loaded puretd:$dir/ptd.bin: cubeless, net 16 relu puretd, 0 games$" "$dir/ploaded"
grep -q "^net.file  *puretd:$dir/ptd.bin$" "$dir/pb.bm"
grep -q '^net.encoding  *puretd$' "$dir/pb.bm"
grep -q '^net.hash  *[0-9a-f]\{16\}$' "$dir/pb.bm"
grep -q "^${ts}score $dir/m.bm: cubeless, ply 0: move " "$dir/ploaded"
for c in 'save weights x.net' 'widen 32,32' 'noise 10'; do
    if printf "load weights puretd:%s/ptd.bin\n$c\n" "$dir" | $fern > /dev/null 2> "$dir/err46"; then echo "expected an error"; exit 1; fi
    grep -q "^${ts}line 2: the loaded net is PureTD's: it plays, hints, samples, rolls out and scores, but cannot be trained, grown, saved or measured by noise$" "$dir/err46"
done
if printf 'score %s/m.bm %s/none.net %s/tes2/latest.net\n' "$dir" "$dir" "$dir" | $fern 2> "$dir/err42"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: cannot load $dir/none.net: " "$dir/err42"
if printf 'score-run %s/m.bm %s/none\n' "$dir" "$dir" | $fern 2> "$dir/err43"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: $dir/none: No such file" "$dir/err43"
if printf 'score-run %s/m.bm %s/tes2 0\n' "$dir" "$dir" | $fern 2> "$dir/err44"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: score-run <bench> <dir> \[<every>\]$" "$dir/err44"
if printf 'load weights %s/cubeful/latest.net\nscore %s/m.bm\n' "$dir" "$dir" | $fern > /dev/null 2> "$dir/err37"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: the net was trained under cubeful, the benchmark is of cubeless$" "$dir/err37"
if printf 'load weights %s/tes2/latest.net\nscore %s/s0.bm\n' "$dir" "$dir" | $fern > /dev/null 2> "$dir/err38"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: $dir/s0.bm: a sample file, not a benchmark: roll it out first$" "$dir/err38"
if printf 'load weights %s/tes2/latest.net\nscore %s/b0.bm\n' "$dir" "$dir" | $fern > /dev/null 2> "$dir/err39"; then echo "expected an error"; exit 1; fi
grep -q "one shard of a benchmark: merge them first$" "$dir/err39"
if printf 'set score ply 9\n' | $fern 2> "$dir/err40"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: score ply is 0..4$" "$dir/err40"
if printf 'set score cube-ply 0\n' | $fern 2> "$dir/err40b"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: unknown setting" "$dir/err40b"
if printf "load weights %s/tes2/latest.net\n$roll"'set rollout truncate 3\nrollout %s/s0.bm %s/b.bm\n' "$dir" "$dir" "$dir" | $fern > /dev/null 2> "$dir/err29"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 7: $dir/b.bm exists with another header" "$dir/err29"
if printf 'load weights %s/rates/1.net\nrollout %s/s0.bm %s/c.bm\n' "$dir" "$dir" "$dir" | $fern > /dev/null 2> "$dir/err30"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: the loaded net is not the sample's" "$dir/err30"
if printf 'rollout %s/s0.bm %s/c.bm\n' "$dir" "$dir" | $fern 2> "$dir/err31"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: rollout needs the sample's net: load weights <file>$" "$dir/err31"
if printf 'set rollout games 1000\n' | $fern 2> "$dir/err32"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: rollout games is a positive multiple of 1296$" "$dir/err32"
if printf 'set rollout truncate 1\n' | $fern 2> "$dir/err33"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: rollout truncate is off, or 2 or more plies$" "$dir/err33"
if printf 'rollout a b 2/2\n' | $fern 2> "$dir/err34"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: rollout: a shard is <i>/<k> with 0 <= i < k$" "$dir/err34"
# Bearoff databases: built under the session's rules, loaded, named in a
# rollout's header, and their errors.
printf 'set threads 2\nbearoff build 3 4 %s/bo.db\n' "$dir" | $fern > "$dir/bo1"
grep -q "^${ts}bearoff $dir/bo.db: cubeless, 3 checkers on 4 points, 35 positions a side, hash [0-9a-f]\{16\}  [0-9.]*s$" "$dir/bo1"
test -s "$dir/bo.db"
test ! -e "$dir/bo.db.tmp"
printf 'set threads 1\nbearoff build 3 4 %s/bo1.db\n' "$dir" | $fern > /dev/null
cmp -s "$dir/bo.db" "$dir/bo1.db"
printf 'load bearoff %s/bo.db\nunload bearoff\n' "$dir" | $fern > "$dir/bo2"
grep -q "^${ts}loaded bearoff $dir/bo.db: cubeless, 3 checkers on 4 points, hash [0-9a-f]\{16\}$" "$dir/bo2"
if printf 'load bearoff %s/bo.db 3\n' "$dir" | $fern 2> "$dir/err45"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: load bearoff <file>$" "$dir/err45"
hash=$(sed -n 's/.*hash \([0-9a-f]\{16\}\)  .*/\1/p' "$dir/bo1")
printf "load weights %s/tes2/latest.net\nload bearoff %s/bo.db\n$roll"'rollout %s/s0.bm %s/bb.bm\n' "$dir" "$dir" "$dir" "$dir" | $fern > /dev/null
grep -q "^rollout.bearoff          3 4 $hash$" "$dir/bb.bm"
! grep -q "^rollout.bearoff" "$dir/b.bm"
if printf "load weights %s/tes2/latest.net\nload bearoff %s/bo.db\n$roll"'rollout %s/s0.bm %s/b.bm\n' "$dir" "$dir" "$dir" "$dir" | $fern > /dev/null 2> "$dir/err37"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 7: $dir/b.bm exists with another header" "$dir/err37"
printf 'set gammons off\nbearoff build 2 3 %s/dmp.db\n' "$dir" | $fern > /dev/null
# One rules at a time: a database must agree with the loaded net, the game
# in progress and a new game, whichever comes first.
if printf 'load weights %s/tes2/latest.net\nload bearoff %s/dmp.db\n' "$dir" "$dir" | $fern > /dev/null 2> "$dir/err38"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: the bearoff database is of dmp, but the loaded net is of cubeless: unload bearoff, or load a database of cubeless$" "$dir/err38"
if printf 'load bearoff %s/dmp.db\nload weights %s/tes2/latest.net\n' "$dir" "$dir" | $fern > /dev/null 2> "$dir/err46"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: the net $dir/tes2/latest.net is of cubeless, but the bearoff database is of dmp: unload bearoff first$" "$dir/err46"
if printf 'load bearoff %s/dmp.db\nnew game\n' "$dir" | $fern > /dev/null 2> "$dir/err47"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: the bearoff database is of dmp, but the new game is of cubeless: unload bearoff, or load a database of cubeless$" "$dir/err47"
if printf 'new game\nload bearoff %s/dmp.db\n' "$dir" | $fern > /dev/null 2> "$dir/err48"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: the bearoff database is of dmp, but the game in progress is of cubeless: unload bearoff, or load a database of cubeless$" "$dir/err48"
printf 'set gammons off\nload bearoff %s/dmp.db\nnew game\nunload bearoff\nset gammons on\nnew game\n' "$dir" | $fern > /dev/null
if printf 'bearoff build 3 13 %s/x.db\n' "$dir" | $fern 2> "$dir/err39"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: bearoff points is 1..12$" "$dir/err39"
if printf 'bearoff build 16 4 %s/x.db\n' "$dir" | $fern 2> "$dir/err40"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: bearoff checkers is 1..15$" "$dir/err40"
if printf 'bearoff build 3 x %s/x.db\n' "$dir" | $fern 2> "$dir/err41"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: bearoff build <checkers> <points> <file>$" "$dir/err41"
if printf 'load bearoff %s/tes2/latest.net\n' "$dir" | $fern 2> "$dir/err42"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: cannot load $dir/tes2/latest.net: not a bearoff database$" "$dir/err42"
if printf 'unload weights\n' | $fern 2> "$dir/err43"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: usage: unload bearoff$" "$dir/err43"

# Training with a database: backup trains on through it; stop ends games
# there and the net comes to need the database. Both record it in
# config.json, and resume loads it from there.
printf 'set threads 2\nbearoff build 4 6 %s/b46.db\n' "$dir" | $fern > /dev/null
bo='set hidden 32\nset episodes 6\nset checkpoint-every 3\nset threads 2\nset seed 9\n'
printf "load bearoff %s/b46.db\n${bo}set bearoff training backup\nset checkpoints %s/bkp\ntrain\n" "$dir" "$dir" > "$dir/bkp.fern"
$fern "$dir/bkp.fern" > "$dir/bkp.out"
grep -q "tesauro: training to 6 games from 0, .*, bearoff $dir/b46.db 4 6 by backup$" "$dir/bkp.out"
grep -q "\"bearoff\": \"$dir/b46.db\"" "$dir/bkp/config.json"
grep -q '"bearoff training": "backup"' "$dir/bkp/config.json"
grep -q '"bearoff hash": "[0-9a-f]\{16\}"' "$dir/bkp/config.json"
printf "load bearoff %s/b46.db\n${bo}set bearoff training stop\nset checkpoints %s/stp\ntrain\n" "$dir" "$dir" > "$dir/stp.fern"
$fern "$dir/stp.fern" > "$dir/stp.out"
grep -q "^${ts}games        6 .*  drops .*  bearoff  *[0-9.]*%  vs random" "$dir/stp.out"
# A net trained with stop needs its database, or a bigger one.
if printf 'load weights %s/stp/latest.net\nnew game\n' "$dir" | $fern > /dev/null 2> "$dir/err50"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 2: the loaded net was trained to need a cubeless bearoff database of at least 4 checkers on 6 points, and none is loaded: load bearoff one, or set bearoff requirement off$" "$dir/err50"
if printf 'load weights %s/stp/latest.net\nload bearoff %s/bo.db\nnew game\n' "$dir" "$dir" | $fern > /dev/null 2> "$dir/err51"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 3: .*and the one loaded has 3 checkers on 4 points: load bearoff one" "$dir/err51"
printf 'load weights %s/stp/latest.net\nload bearoff %s/b46.db\nnew game\n' "$dir" "$dir" | $fern > /dev/null
printf 'load weights %s/stp/latest.net\nset bearoff requirement off\nnew game\n' "$dir" | $fern > /dev/null 2> "$dir/err52"
grep -q "^${ts}warning: the loaded net was trained to need a bearoff database of 4 checkers on 6 points, and none is loaded; playing without it" "$dir/err52"
if printf 'match %s/stp/latest.net %s/bkp/latest.net 2\n' "$dir" "$dir" | $fern > /dev/null 2> "$dir/err53"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: $dir/stp/latest.net was trained to need" "$dir/err53"
printf 'load bearoff %s/b46.db\nset seed 2\nmatch %s/stp/latest.net %s/bkp/latest.net 2\n' "$dir" "$dir" "$dir" | $fern | grep -q "^${ts}match $dir/stp/latest.net vs $dir/bkp/latest.net: cubeless"
# resume loads the run's database, and refuses another in its place.
sed -i.bak 's/"episodes": 6,/"episodes": 7,/' "$dir/bkp/config.json"
resume "$dir/bkp" > "$dir/bkp2.out"
grep -q "^${ts}loaded bearoff $dir/b46.db: cubeless, 4 checkers on 6 points" "$dir/bkp2.out"
grep -q "training to 7 games from 6, .*by backup$" "$dir/bkp2.out"
cp "$dir/bo.db" "$dir/b46.db"
sed -i.bak 's/"episodes": 7,/"episodes": 8,/' "$dir/bkp/config.json"
if $fern --exec resume "$dir/bkp" > /dev/null 2> "$dir/err54"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}$dir/bkp/config.json: $dir/b46.db is not the run's bearoff database: its hash is [0-9a-f]\{16\}, the run's [0-9a-f]\{16\}$" "$dir/err54"
if printf "${bo}set bearoff training stop\nset checkpoints %s/nodb\ntrain\n" "$dir" | $fern > /dev/null 2> "$dir/err55"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 8: bearoff training needs a database: load bearoff <file>$" "$dir/err55"
test ! -e "$dir/nodb"
if printf 'set bearoff training on\n' | $fern 2> "$dir/err56"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: bearoff training is off, backup or stop$" "$dir/err56"
if printf 'set bearoff requirement maybe\n' | $fern 2> "$dir/err57"; then echo "expected an error"; exit 1; fi
grep -q "^${ts}line 1: bearoff requirement is on or off$" "$dir/err57"

# Training invalidates the identity of a loaded checkpoint, for both
# sampling and rolling out. A saved checkpoint must be loaded again.
if printf 'load weights %s/tes/latest.net\nset episodes 2\nset threads 1\nset checkpoints %s/identity\ntrain\nsample 1 %s/stale.bm\n' "$dir" "$dir" "$dir" |
    $fern > "$dir/identity.out" 2> "$dir/identity.err"; then
    echo "expected the trained net to lose its checkpoint identity"; exit 1
fi
grep -q "^${ts}line 6: sample needs a net as loaded from a checkpoint" "$dir/identity.err"
sed -i.bak 's/"episodes": 2,/"episodes": 3,/' "$dir/identity/config.json"
if printf 'set threads 1\nresume %s/identity\nrollout unused unused\n' "$dir" |
    $fern > "$dir/identity.out" 2> "$dir/identity.err"; then
    echo "expected resumed training to lose its checkpoint identity"; exit 1
fi
grep -q "^${ts}line 3: rollout needs the sample's net as loaded" "$dir/identity.err"
test ! -e "$dir/stale.bm"

# Resume validates the complete JSON document and the checkpoint's entire
# shape, not just its rules and encoding. Bad input leaves the checkpoint.
mkdir "$dir/badconfig"
cp "$dir/tes2/latest.net" "$dir/badconfig/latest.net"
while IFS='|' read -r change message; do
    sed "$change" "$dir/tes2/config.json" > "$dir/badconfig/config.json"
    if printf 'resume %s/badconfig\n' "$dir" |
        $fern > "$dir/config.out" 2> "$dir/config.err"; then
        echo "unexpected config success: $change"; exit 1
    fi
    grep -q "^${ts}line 1: .*${message}" "$dir/config.err"
    cmp -s "$dir/tes2/latest.net" "$dir/badconfig/latest.net"
done <<'CONFIGS'
s/"hidden": \[32\]/"hidden": [16,16]/|latest.net does not match config.json
s/"activation": \["relu"\]/"activation": ["tanh"]/|latest.net does not match config.json
s/"version": 3,/"version": 3/|invalid configuration JSON
s/"version": 3,/"version": 3, "version": 3,/|invalid configuration JSON
s/"alpha": 0.003,/"alpha": [0.003,],/|invalid configuration JSON
s/"hidden": \[32\]/"hidden": "32"/|wrong JSON type
s/"version": 3,/"version": 99,/|version must be 1, 2 or 3
s/^}/} garbage/|invalid configuration JSON
CONFIGS

# Quotes and backslashes in a checkpoint path survive config round trips.
odd="$dir/a\"b\\c.net"
cp "$dir/tes2/latest.net" "$odd"
printf 'load weights %s\nset episodes 2\nset checkpoints %s/escaped\ntrain\nresume %s/escaped\n' "$odd" "$dir" "$dir" |
    $fern > "$dir/escaped.out"
grep -q 'already trained to 2 games' "$dir/escaped.out"

# Publishing a sample must not replace an old output or leave a new sample
# without its provenance, even when the .games path is a directory.
printf 'original sample\n' > "$dir/preserve.bm"
cp "$dir/preserve.bm" "$dir/preserve.original"
mkdir "$dir/preserve.bm.games"
if printf 'load weights %s/tes2/latest.net\nsample 1 %s/preserve.bm\n' "$dir" "$dir" |
    $fern > /dev/null 2> "$dir/publish.err"; then
    echo 'expected existing sample to be refused'; exit 1
fi
grep -q "^${ts}line 2: sample output already exists:" "$dir/publish.err"
cmp -s "$dir/preserve.bm" "$dir/preserve.original"
mkdir "$dir/orphan.bm.games"
if printf 'load weights %s/tes2/latest.net\nsample 1 %s/orphan.bm\n' "$dir" "$dir" |
    $fern > /dev/null 2> "$dir/publish.err"; then
    echo 'expected existing provenance to be refused'; exit 1
fi
grep -q "^${ts}line 2: sample output already exists: .*orphan.bm.games" "$dir/publish.err"
test ! -e "$dir/orphan.bm"
test -d "$dir/orphan.bm.games"

# Reject numeric input before narrowing or multiplying it.
while IFS='|' read -r command message; do
    if printf '%s\n' "$command" | $fern > "$dir/numeric.out" 2> "$dir/numeric.err"; then
        echo "unexpected success: $command" >&2
        exit 1
    fi
    grep -q "^${ts}line 1: $message" "$dir/numeric.err"
done <<'CASES'
set alpha 1e-100|alpha is up to 9 rates
set adam epsilon 1e-100|adam epsilon is a number
set init 1e-100|init is a scale
set momentum 0.9999999999|momentum is a number
set seed -1|seed is a non-negative number
moves 4HPwATDgc/ABMA 3junk 1|dice must be 1..6
bench 4294967297 1|bench threads is 1..1024
deepen 4294967297|usage: deepen
deepen 1 4294967297|usage: deepen
match a b 4611686018427387906|match game count is out of range
compare a 1 9223372036854775807|match game count is out of range
set rollout games 1152921504606848208|rollout game count is out of range
CASES

echo "smoke ok"
