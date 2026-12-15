# Sourced by tools/sky/*-launch.sh: sky_api_home makes sure the local
# SkyPilot API server runs from a directory that will last.
#
# The server starts itself on the first sky command after it stops, and
# keeps that shell's cwd. Started from an agent's worktree, it loses its
# cwd when aoe moves the worktree to .aoe-trash and deletes it, and from
# then on every subprocess it spawns fails in getcwd: jobs are registered
# but sit PENDING, half made (seen 2026-12-09). So the server is started from
# $HOME before the first launch, and restarted from $HOME if its cwd is
# gone. A cwd in a worktree that still exists only gets a warning: the
# server is shared by every agent, and a restart cuts their requests.

# The pid of the API server, or nothing if none runs.
sky_api_pid() {
    pgrep -f 'sky\.server\.server' 2> /dev/null | head -n 1
}

# The cwd of process $1, as lsof reports it.
sky_api_cwd() {
    lsof -a -p "$1" -d cwd -Fn 2> /dev/null | sed -n 's/^n//p' | head -n 1
}

# The server takes its AWS credentials from the shell that starts it, and
# whatever it holds every sandbox holds: so it runs as the scoped IAM user
# skypilot-server (tools/sky/iam/), never as the caller's own profile.
sky_api_start() {
    (cd "$HOME" && unset AWS_DEFAULT_PROFILE &&
        AWS_PROFILE=skypilot-server sky api start) > /dev/null 2>&1 ||
        { echo "sky api start failed" >&2; return 1; }
}

sky_api_home() {
    pid=$(sky_api_pid)
    if [ -z "$pid" ]; then
        echo "sky api: no server; starting it from $HOME" >&2
        sky_api_start
        return
    fi
    cwd=$(sky_api_cwd "$pid")
    case $cwd in
    "" | */.aoe-trash/* | *" (deleted)") gone=yes ;;
    *) if [ -d "$cwd" ]; then gone=; else gone=yes; fi ;;
    esac
    if [ -n "$gone" ]; then
        echo "sky api: server $pid has lost its cwd (${cwd:-none});" \
            "restarting it from $HOME" >&2
        sky api stop > /dev/null 2>&1 || true
        sky_api_start
        return
    fi
    case $cwd in
    "$HOME") ;;
    *) echo "sky api: server $pid runs from $cwd, which may not last;" \
           "to move it: sky api stop; (cd ~ && sky api start)" >&2 ;;
    esac
}
