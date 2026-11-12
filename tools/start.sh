#!/bin/sh
# Starts work on a branch: a worktree for it beside main/, then a coding
# agent (pi) inside it, so the agent's working directory and AGENTS.md are
# the branch's own. Run it again with the same name to come back to the
# branch: it reuses the worktree and continues that worktree's last session.
#
#   tools/start.sh <name> [pi arguments...]
#
#   tools/start.sh bar-render                       a new branch off main
#   tools/start.sh bar-render "draw the bar in..."  with a first prompt
#   tools/start.sh bar-render --model sonnet        any pi options
#
# Runs from anywhere in the checkout. FERN_AGENT names another agent
# command instead of pi; FERN_AGENT=: makes the worktree and stops.
set -eu

usage() {
    echo "usage: tools/start.sh <name> [pi arguments...]" >&2
    exit 2
}
[ $# -ge 1 ] || usage
name=$1
shift
case $name in
    # Not an option, a path, main, or a name the top level already uses.
    -*|*/*|*' '*|''|main|runs|.*) usage ;;
esac
git check-ref-format --branch "$name" > /dev/null 2>&1 || {
    echo "start.sh: '$name' is not a valid branch name" >&2
    exit 2
}

# The top of the checkout: the directory that holds .bare and main/.
common=$(git rev-parse --path-format=absolute --git-common-dir)
top=$(dirname "$common")
[ "$(basename "$common")" = .bare ] && [ -d "$top/main" ] || {
    echo "start.sh: expected a bare checkout with main/ beside it" >&2
    exit 1
}
dir=$top/$name

if [ -d "$dir" ]; then
    # Coming back to a branch: reuse its worktree and its agent session.
    [ "$(git -C "$dir" rev-parse --abbrev-ref HEAD)" = "$name" ] || {
        echo "start.sh: $dir is not the worktree of branch $name" >&2
        exit 1
    }
    echo "start.sh: back to $name in $dir"
    resume=--continue
    # pi keeps sessions in a directory per working directory, named after
    # its path. Continue only if this worktree has one; otherwise, as after
    # FERN_AGENT=:, start a new session. The naming is pi's, seen not
    # documented: if it changes, this starts a new session, which is safe.
    sessions=${PI_CODING_AGENT_SESSION_DIR:-$HOME/.pi/agent/sessions}
    key=--$(printf '%s' "${dir#/}" | tr / -)--
    [ -n "$(ls -A "$sessions/$key" 2>/dev/null)" ] || resume=

else
    if git show-ref --verify --quiet "refs/heads/$name"; then
        echo "start.sh: branch $name exists; checking it out in $dir"
        git worktree add "$dir" "$name"
    else
        echo "start.sh: new branch $name off main, in $dir"
        git worktree add "$dir" -b "$name" main
    fi
    resume=
fi

agent=${FERN_AGENT:-pi}
[ "$agent" = : ] && exit 0
cd "$dir"
# A fresh worktree has no session to continue, so pi starts a new one.
# $agent is unquoted on purpose: FERN_AGENT may carry its own arguments.
exec $agent $resume "$@"
