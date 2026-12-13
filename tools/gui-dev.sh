#!/bin/sh
# The gui's development loop: rebuild fern and restart it in the gui
# whenever a source, the page or the Makefile changes. The page notices
# the restart and reloads itself, with the game its URL holds.
#
#   tools/gui-dev.sh [setup] [port]
#
# setup is a fern script run before the gui on each start, such as
# "load weights <net>" and "set ...". The port (default 8086) stays the
# same across restarts, so the page's URL keeps working. Run it from the
# repository root. Needs watchexec (https://watchexec.github.io/).
set -eu
setup=${1:-}
port=${2:-8086}
case $port in
'' | *[!0-9]*)
    echo "usage: tools/gui-dev.sh [setup] [port]" >&2
    exit 2
    ;;
esac
if [ -n "$setup" ] && [ ! -r "$setup" ]; then
    echo "gui-dev: cannot read $setup" >&2
    exit 2
fi
if [ ! -f src/gui.html ]; then
    echo "gui-dev: run it from the repository root" >&2
    exit 2
fi
if ! command -v watchexec > /dev/null; then
    echo "gui-dev: needs watchexec (brew install watchexec, or" \
        "cargo install watchexec-cli)" >&2
    exit 1
fi

# The script fern runs: the setup, then the gui. Made once, outside the
# tree, so that writing it does not set the watch off.
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
script="$dir/gui.fern"
: > "$script"
if [ -n "$setup" ]; then
    cat "$setup" >> "$script"
    echo >> "$script"
fi
echo "gui $port" >> "$script"

# The page is read from src/gui.html, so an edit to it alone shows on
# the reload without waiting for the build.
FERN_GUI_HTML=src/gui.html watchexec -r -w src -w Makefile \
    -f '*.c' -f '*.h' -f '*.html' -f '*.cu' -f Makefile \
    -- "make && exec ./build/fern '$script'"
