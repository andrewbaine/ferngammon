#!/bin/sh
# Runs one unit test of a test binary, as make test, make asan and make
# tsan do for each test: one line when it passes, all it printed when it
# fails, so that make -j's interleaved output stays readable.
#   sh test/unit.sh ./build/test-asan rollout_file
set -u
bin=$1
name=$2
out=$("$bin" "$name" 2>&1)
status=$?
if [ "$status" -eq 0 ]; then
    printf '%s %s: %s\n' "${bin##*/}" "$name" "$(printf '%s\n' "$out" | tail -1)"
    exit 0
fi
printf '%s\n' "$out" | sed "s|^|${bin##*/} $name: |"
printf '%s %s: failed, status %d\n' "${bin##*/}" "$name" "$status"
exit 1
