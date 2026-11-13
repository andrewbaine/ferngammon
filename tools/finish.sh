#!/bin/sh
# Finishes a branch that start.sh began: lands it on main, ends its agent,
# and removes its worktree and branch. Meant to be run from main/, but runs
# from anywhere in the checkout, the branch's own window included.
#
#   tools/finish.sh <name>
#
# In order, stopping at the first failure:
#   1. land the branch with land.sh: refuse a dirty worktree, rebase onto
#      main, run make test, fast-forward main;
#   2. close the branch's tmux window, which ends its agent;
#   3. remove the worktree and delete the branch.
# Nothing is lost before step 1 succeeds: see land.sh. To land work and
# keep going on the branch, use land.sh alone.
#
# FERN_TEST is passed on to land.sh. The agent's session files stay in pi's
# session directory; start.sh never resumes them for a new worktree.
set -eu

usage() {
    echo "usage: tools/finish.sh <name>" >&2
    exit 2
}
[ $# -eq 1 ] || usage
name=$1
case $name in
    -*|*/*|*' '*|''|main|runs|.*) usage ;;
esac
land=$(cd "$(dirname "$0")" && pwd)/land.sh

common=$(git rev-parse --path-format=absolute --git-common-dir)
top=$(dirname "$common")
[ "$(basename "$common")" = .bare ] && [ -d "$top/main" ] || {
    echo "finish.sh: expected a bare checkout with main/ beside it" >&2
    exit 1
}
dir=$top/$name
main=$top/main

# 1. Land it; land.sh does every check and stops before main moves.
sh "$land" "$name"

# 2 and 3. The window goes first, so the agent stops before its directory
# does, unless this script runs in that window: killing it would kill the
# script, so then it goes last.
window=
here=
if [ -n "${TMUX:-}" ]; then
    window=$(tmux list-windows -F '#{window_id} #{window_name}' |
        awk -v n="$name" '{ id = $1; sub(/^[^ ]* /, "") } $0 == n { print id }' |
        head -n 1)
    here=$(tmux display-message -p -t "${TMUX_PANE:-}" '#{window_id}' \
        2>/dev/null || true)
fi
if [ -n "$window" ] && [ "$window" != "$here" ]; then
    tmux kill-window -t "$window"
    echo "finish.sh: closed window $name"
fi

cd "$top"
git worktree remove "$dir"
git -C "$main" branch --quiet -d "$name"
echo "finish.sh: removed worktree and branch $name"

if [ -n "$window" ] && [ "$window" = "$here" ]; then
    exec tmux kill-window -t "$window"
fi
