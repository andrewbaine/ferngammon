#!/bin/sh
# Runs make's slow checks on a VM of SkyPilot's, tools/sky/check.yaml,
# with the working tree as it stands, uncommitted changes and all:
#
#   sh tools/sky/check.sh asan tsan       # any of asan, tsan and gcc
#
# The targets run together, by make -j over the VM's cores, and the log
# comes back as it is written. It exits with make's status. The cluster,
# fern-check-<worktree>, is taken down when the check ends, or if this
# script is stopped; with KEEP=1 it stays up, so that a check run again
# soon starts at once, and takes itself down after 10 idle minutes.
#
# It needs sky logged in to the server (tools/sky/server.md), not S3: the
# tree goes to the VM by sky's workdir.
set -eu
[ $# -gt 0 ] || { echo "usage: check.sh asan|tsan|gcc ..." >&2; exit 2; }
for t in "$@"; do
    case $t in
    asan|tsan|gcc) ;;
    *) echo "check.sh: $t is not one of asan, tsan and gcc" >&2; exit 2 ;;
    esac
done
top=$(git rev-parse --show-toplevel)
cd "$top"
. tools/sky/api.sh
sky_api_home
# A cluster name is lower case letters, digits and dashes.
name=fern-check-$(basename "$top" | tr -c 'a-z0-9\n' - | tr -s - |
    cut -c1-30 | sed 's/-$//')

# The files git tracks or would track, without build/ and what git
# ignores, as tools/gcc.sh copies them.
dir=$(mktemp -d "${TMPDIR:-/tmp}/fern-check.XXXXXX")
down() {
    rm -rf "$dir"
    [ -n "${KEEP:-}" ] ||
        sky down -y "$name" > /dev/null 2>&1 || :
}
trap down EXIT
trap 'exit 130' HUP INT TERM
git ls-files -z --cached --others --exclude-standard |
    tar --format=ustar --null -T - -cf - | (cd "$dir" && tar -xf -)

echo "check.sh: $* on $name"
start=$(date +%s)
# Filter both streams, flushing each line so the job log stays live.
# Keep launch's status separately because POSIX sh returns the last
# command's status in a pipeline.
(
    status=0
    sky launch -y -c "$name" --down -i 10 --workdir "$dir" \
        --env TARGETS="$*" tools/sky/check.yaml || status=$?
    printf '%s\n' "$status" > "$dir/launch.status"
) 2>&1 | awk '{gsub(/\/\/[^\/@[:space:]]+:[^\/@[:space:]]+@/, "//"); print; fflush()}'
status=$(cat "$dir/launch.status")
echo "check.sh: $*: status $status in $(( $(date +%s) - start )) s," \
    "provisioning included"
exit $status
