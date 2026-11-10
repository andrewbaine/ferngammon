#!/bin/sh
# A training job as a script: train into a new directory, refuse an existing
# one, resume from the directory alone, load, and the one-line form. Runs from
# the repository root with build/fern built.
set -e
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
fern=${FERN:-./build/fern}
run=$dir/run

$fern <<SCRIPT > "$dir/out1"
# a tiny cubeful job
set doubling on
set gammons jacoby
set hidden 32,16
set activation sigmoid,relu
set episodes 6
set checkpoint-every 4
set threads 2
set seed 5
set checkpoints $run
train
SCRIPT
test -f "$run/config.json" && test -f "$run/4.net" && test -f "$run/6.net" && test -f "$run/latest.net"
grep -q "^games        6" "$dir/out1"
grep -q "net 32,16 sigmoid,relu:" "$dir/out1"
grep -q '"gammons": "jacoby"' "$run/config.json"
grep -q '"hidden": \[32, 16\]' "$run/config.json"
grep -q '"activation": \["sigmoid", "relu"\]' "$run/config.json"
grep -q '"episodes": 6,' "$run/config.json"

# The directory of a run is never reused by train.
if printf 'set checkpoints %s\ntrain\n' "$run" | $fern 2> "$dir/err2"; then echo "expected train to refuse"; exit 1; fi
grep -q "^line 2: $run: .*use resume" "$dir/err2"

# A finished run says so; a run extended by editing its config continues from
# latest.net with the count it had.
printf 'resume %s\n' "$run" | $fern | grep -q "already trained to 6 games"
sed -i.bak 's/"episodes": 6,/"episodes": 9,/' "$run/config.json"
$fern --exec resume "$run" > "$dir/out3"
grep -q "loaded $run/latest.net: jacoby, net 32,16 sigmoid,relu, 6 games" "$dir/out3"
grep -q "training to 9 games from 6" "$dir/out3"
test -f "$run/9.net"

# A run that died before its first checkpoint still resumes: latest.net holds
# the starting weights.
mkdir "$dir/early"
cp "$run/config.json" "$dir/early/"
$fern <<SCRIPT > "$dir/out4"
set doubling on
set gammons jacoby
set episodes 2
set threads 2
set checkpoints $dir/fresh
train
SCRIPT
cp "$dir/fresh/latest.net" "$dir/early/latest.net"
$fern --exec resume "$dir/early" | grep -q "training to 9 games from 2"

# Settings in the directory win over the session, except threads.
printf 'set gammons off\nset episodes 1\nresume %s\n' "$run" | $fern | grep -q "already trained to 9 games"

# A loaded net brings its rules; training it under others is refused, as is
# a combination that is not a game. Bad input stops a script with its line.
if printf 'load %s/9.net\nset gammons on\nset checkpoints %s/x\ntrain\n' "$run" "$dir" | $fern > /dev/null 2> "$dir/err5"; then echo "expected a rules mismatch"; exit 1; fi
grep -q "line 4: the loaded net was trained under other rules" "$dir/err5"
test ! -d "$dir/x"
if printf 'set doubling off\nset gammons jacoby\nset checkpoints %s/y\ntrain\n' "$dir" | $fern 2> "$dir/err6"; then echo "expected a rules error"; exit 1; fi
grep -q "^line 4: jacoby needs doubling on" "$dir/err6"
if printf 'set alpha 2\n' | $fern 2> "$dir/err7"; then echo "expected an error"; exit 1; fi
if printf 'set hidden 100\nbench 1 1\n' | $fern 2> "$dir/err9"; then echo "expected an error"; exit 1; fi
grep -q "^line 2: widths are positive multiples of 16" "$dir/err9"
if printf 'set hidden 32,32\nset activation relu,relu,relu\nbench 1 1\n' | $fern 2> "$dir/err10"; then echo "expected an error"; exit 1; fi
grep -q "^line 3: activation needs one entry" "$dir/err10"
grep -q "^line 1: alpha" "$dir/err7"
if printf 'train\n' | $fern 2> "$dir/err8"; then echo "expected an error"; exit 1; fi
grep -q "^line 1: set checkpoints" "$dir/err8"
$fern --exec moves 4HPwATDgc/ABMA 3 1 | grep -q "^8/5 6/5$"
$fern --exec "moves 4HPwATDgc/ABMA 3 1" | grep -q "^8/5 6/5$"
# a script by file: resumes the run, and errors name the file
printf 'resume %s\n' "$run" > "$dir/job.fern"
$fern "$dir/job.fern" | grep -q "already trained"
printf 'set alpha 0.01\nset alpha x\n' > "$dir/bad.fern"
if $fern "$dir/bad.fern" 2> "$dir/err11"; then echo "expected an error"; exit 1; fi
grep -q "^$dir/bad.fern 2: alpha" "$dir/err11"
echo "smoke ok"
