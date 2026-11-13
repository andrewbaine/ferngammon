#!/bin/sh
# Starts work on a branch: a worktree for it beside main/, then a coding
# agent (pi) inside it, so the agent's working directory and AGENTS.md are
# the branch's own. Run it again with the same name to come back to the
# branch: it reuses the worktree and continues that worktree's last session.
#
# The agent runs in a tmux window of its own, named after the branch, so it
# outlives the terminal it was started from. Starting an agent outside tmux
# is refused. When the agent exits, the window stays open at a shell in the
# worktree, for make test and landing the branch. If the branch already has
# a window, start.sh switches to it rather than start a second agent.
# tools/land.sh lands the branch's work on main as it goes;
# tools/finish.sh <name> lands the branch and undoes all of this.
#
#   tools/start.sh <name> [pi arguments...]
#
#   tools/start.sh bar-render                       a new branch off main
#   tools/start.sh bar-render "draw the bar in..."  with a first prompt
#   tools/start.sh bar-render --model sonnet        any pi options
#
# Runs from anywhere in the checkout. FERN_AGENT names another agent
# command instead of pi; FERN_AGENT=: makes the worktree and stops, and
# needs no tmux.
set -eu

usage() {
    echo "usage: tools/start.sh <name> [pi arguments...]" >&2
    exit 2
}
[ $# -ge 1 ] || usage
name=$1
shift
agent=${FERN_AGENT:-pi}
# Refuse before making anything, so a refusal leaves nothing behind.
if [ "$agent" != : ] && [ -z "${TMUX:-}" ]; then
    echo "start.sh: run this inside tmux, so the agent outlives the terminal:" >&2
    echo "  tmux new-session -A -s fern    # then run start.sh again" >&2
    echo "  (FERN_AGENT=: start.sh <name> only makes the worktree)" >&2
    exit 1
fi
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

# A window of the branch's name in this tmux session means its agent is
# there already: go to it.
if [ "$agent" != : ] &&
    tmux list-windows -F '#{window_name}' | grep -qxF -- "$name"; then
    echo "start.sh: $name has a tmux window already; switching to it"
    [ $# -eq 0 ] || echo "start.sh: ignoring the arguments given" >&2
    exec tmux select-window -t ":=$name"
fi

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

[ "$agent" = : ] && exit 0
# A fresh worktree has no session to continue, so pi starts a new one.
# $agent is unquoted on purpose: FERN_AGENT may carry its own arguments.
set -- $agent $resume "$@"
# The window runs the agent, then a shell in the worktree. Given as separate
# arguments, tmux runs the command directly, so no argument is re-quoted.
exec tmux new-window -n "$name" -c "$dir" -- \
    sh -c '"$@"; exec "${SHELL:-/bin/sh}"' sh "$@"
