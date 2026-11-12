#!/bin/sh
# Finishes a branch that start.sh began: lands it on main, ends its agent,
# and removes its worktree and branch. Meant to be run from main/, but runs
# from anywhere in the checkout, the branch's own window included.
#
#   tools/finish.sh <name>
#
# In order, stopping at the first failure:
#   1. refuse unless the worktree is clean and main/ is on main;
#   2. rebase the branch onto main, and if that moved it, run make test on
#      the result, since those commits have never passed it;
#   3. fast-forward main to the branch;
#   4. close the branch's tmux window, which ends its agent;
#   5. remove the worktree and delete the branch.
# Nothing is lost before step 3 succeeds: a failed rebase is aborted and a
# failed test leaves the rebased branch for you to fix.
#
# FERN_TEST names another test command instead of make test, run in the
# worktree; FERN_TEST=: skips it. The agent's session files stay in pi's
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
test_cmd=${FERN_TEST:-make test}

common=$(git rev-parse --path-format=absolute --git-common-dir)
top=$(dirname "$common")
[ "$(basename "$common")" = .bare ] && [ -d "$top/main" ] || {
    echo "finish.sh: expected a bare checkout with main/ beside it" >&2
    exit 1
}
dir=$top/$name
main=$top/main

# 1. Checks that make nothing.
[ -d "$dir" ] &&
    [ "$(git -C "$dir" rev-parse --abbrev-ref HEAD)" = "$name" ] || {
    echo "finish.sh: $dir is not the worktree of branch $name" >&2
    exit 1
}
[ "$(git -C "$main" rev-parse --abbrev-ref HEAD)" = main ] || {
    echo "finish.sh: $main is not on main" >&2
    exit 1
}
# Untracked files count: worktree removal would refuse them anyway, and
# they may be work the agent forgot to commit. Ignored files (build/) don't.
if [ -n "$(git -C "$dir" status --porcelain)" ]; then
    echo "finish.sh: $name has uncommitted changes; commit or discard them:" >&2
    git -C "$dir" status --short >&2
    exit 1
fi

# 2. Rebase, and test what the rebase made.
before=$(git -C "$dir" rev-parse HEAD)
git -C "$dir" rebase --quiet main || {
    git -C "$dir" rebase --abort
    echo "finish.sh: $name does not rebase cleanly onto main; rebase it" \
        "by hand in $dir" >&2
    exit 1
}
if [ "$(git -C "$dir" rev-parse HEAD)" != "$before" ]; then
    echo "finish.sh: rebased $name onto main; testing: $test_cmd"
    (cd "$dir" && $test_cmd) || {
        echo "finish.sh: $test_cmd failed on rebased $name; fix it in $dir" >&2
        exit 1
    }
fi

# 3. Land it.
if [ "$(git -C "$main" rev-parse HEAD)" = "$(git -C "$dir" rev-parse HEAD)" ]
then
    echo "finish.sh: $name has no commits beyond main"
else
    git -C "$main" merge --quiet --ff-only "$name"
    echo "finish.sh: main is now $(git -C "$main" log -1 --format='%h %s')"
fi

# 4 and 5. The window goes first, so the agent stops before its directory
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
