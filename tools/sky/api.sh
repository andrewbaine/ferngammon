# Sourced by tools/sky/*-launch.sh: sky_api_home makes sure the SkyPilot
# API server is up before the first launch.
#
# The server runs in the container fern-sky-api (docker/sky-server/), so
# that it can require a password of the host and of every aoe sandbox,
# and holds only the scoped AWS key of tools/sky/iam/. sky itself would
# start a server of its own on the Mac when it finds none at its
# endpoint: one with no password, run from whatever directory the
# command ran in. So the container is brought up first, and a launch
# stops if sky is not pointed at it with a password.
#
# In a sandbox there is no docker: the server is the host's, and only
# the endpoint is checked.

# The endpoint sky uses: the environment's, else ~/.sky/config.yaml's.
sky_api_endpoint() {
    printf '%s\n' "${SKYPILOT_API_SERVER_ENDPOINT:-}" | grep -q . &&
        { printf '%s\n' "$SKYPILOT_API_SERVER_ENDPOINT"; return; }
    sed -n 's/^ *endpoint: *//p' "$HOME/.sky/config.yaml" 2> /dev/null |
        head -n 1
}

# Fails unless sky is pointed at the server with a password; on the host,
# starts the container if it is not running.
sky_api_home() {
    case $(sky_api_endpoint) in
    http://*:*@*) ;;
    *) echo "sky api: sky is not logged in to the server in a container;" \
           "see tools/sky/server.md" >&2
       return 1 ;;
    esac
    command -v docker > /dev/null 2>&1 || return 0
    [ "$(docker inspect -f '{{.State.Running}}' fern-sky-api \
        2> /dev/null)" = true ] && return 0
    echo "sky api: starting the server container fern-sky-api" >&2
    top=$(git rev-parse --show-toplevel) &&
        docker compose -f "$top/docker/sky-server/compose.yaml" up -d \
            > /dev/null 2>&1 ||
        { echo "sky api: could not start fern-sky-api" >&2; return 1; }
}
