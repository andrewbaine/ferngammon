#!/bin/sh
# Lands a branch on main and keeps working on it: the branch, its worktree
# and its agent stay, and the branch now equals main, so more commits on it
# can be landed the same way. finish.sh does this and then tears down.
#
#   tools/land.sh [name]
#
# name defaults to the branch checked out here, so an agent can land its own
# work from inside its worktree. In order, stopping at the first failure:
#   1. refuse unless the worktree is clean and main/ is on main;
#   2. rebase the branch onto main;
#   3. run make test in the worktree, always, since main only takes
#      commits that passed it and nobody can tell how stale a run was;
#   4. fast-forward main to the branch.
# Nothing is lost before step 4 succeeds: a failed rebase is aborted and a
# failed test leaves the rebased branch for you to fix. A branch with no
# commits beyond main has nothing to land and is not tested.
#
# FERN_TEST names another test command instead of make test, run in the
# worktree; FERN_TEST=: skips it.
set -eu

usage() {
    echo "usage: tools/land.sh [name]" >&2
    exit 2
}
[ $# -le 1 ] || usage
if [ $# -eq 1 ]; then
    name=$1
else
    name=$(git rev-parse --abbrev-ref HEAD)
fi
case $name in
    -*|*/*|*' '*|''|main|runs|.*|HEAD) usage ;;
esac
test_cmd=${FERN_TEST:-make test}

common=$(git rev-parse --path-format=absolute --git-common-dir)
top=$(dirname "$common")
[ "$(basename "$common")" = .bare ] && [ -d "$top/main" ] || {
    echo "land.sh: expected a bare checkout with main/ beside it" >&2
    exit 1
}
dir=$top/$name
main=$top/main

# 1. Checks that make nothing.
[ -d "$dir" ] &&
    [ "$(git -C "$dir" rev-parse --abbrev-ref HEAD)" = "$name" ] || {
    echo "land.sh: $dir is not the worktree of branch $name" >&2
    exit 1
}
[ "$(git -C "$main" rev-parse --abbrev-ref HEAD)" = main ] || {
    echo "land.sh: $main is not on main" >&2
    exit 1
}
# Untracked files count: they may be work the agent forgot to commit, and
# finish.sh's worktree removal would refuse them. Ignored files (build/)
# don't.
if [ -n "$(git -C "$dir" status --porcelain)" ]; then
    echo "land.sh: $name has uncommitted changes; commit or discard them:" >&2
    git -C "$dir" status --short >&2
    exit 1
fi

# 2. Rebase.
git -C "$dir" rebase --quiet main || {
    git -C "$dir" rebase --abort
    echo "land.sh: $name does not rebase cleanly onto main; rebase it" \
        "by hand in $dir" >&2
    exit 1
}
if [ "$(git -C "$main" rev-parse HEAD)" = "$(git -C "$dir" rev-parse HEAD)" ]
then
    echo "land.sh: $name has no commits beyond main"
    exit 0
fi

# 3. Test what will land.
echo "land.sh: testing $name: $test_cmd"
(cd "$dir" && $test_cmd) || {
    echo "land.sh: $test_cmd failed on $name; fix it in $dir" >&2
    exit 1
}

# 4. Land it.
# main may have moved while the tests ran, if another branch landed.
git -C "$main" merge --quiet --ff-only "$name" || {
    echo "land.sh: main moved on during the test; run land.sh again" >&2
    exit 1
}
echo "land.sh: main is now $(git -C "$main" log -1 --format='%h %s')"
