#!/bin/sh
# Builds and tests the working tree under gcc 13 on Linux, in docker: make
# gcc. The Mac builds with clang and allocates with better alignment than
# glibc, so some warnings and faults show only here: gcc's
# -Wformat-truncation, and a heap GameState aligned to 16 bytes, not 32,
# which gcc's aligned stores fault on. Warnings are errors.
#
# Without docker, as in the agents' sandboxes, it runs the same build with
# the machine's own gcc if that is GNU gcc on Linux, and says so: a newer
# gcc than 13, but the same glibc allocator and the same warnings as
# errors. Anywhere else it fails.
#
# GCC_ALIGN=1 adds the alignment sanitizer, which stops at the first
# misaligned access, faulting or not; it makes build/test about four times
# slower. GCC_IMAGE names another image.
#
# The tree is copied as it stands, uncommitted changes and all, without
# build/, so the build starts from clean and leaves the worktree alone.
set -eu
image=${GCC_IMAGE:-gcc:13}
flags='-std=c11 -O2 -g -march=native -pthread -Wall -Wextra -Wpedantic'
flags="$flags -Werror"
if [ -n "${GCC_ALIGN:-}" ]; then
    flags="$flags -fsanitize=alignment -fno-sanitize-recover=alignment"
fi
golden=test/data/successors-golden.10-games.jsonl.gz
build="
    set -e
    gcc --version | head -1
    make -j\$(nproc) CC=gcc CCACHE= LIBEDIT= CFLAGS='$flags' \
        build/test build/test-successors build/fern
    ./build/test
    gzip -dc $golden | ./build/test-successors
    echo gcc ok"
cd "$(git rev-parse --show-toplevel)"
# Files git tracks or would track. ustar has no room for the extended
# attributes macOS's tar would add, which GNU tar complains of.
tree() {
    git ls-files -z --cached --others --exclude-standard |
        tar --format=ustar --null -T - -cf -
}
if command -v docker >/dev/null 2>&1; then
    tree | docker run -i --rm "$image" sh -c "
        mkdir /w && cd /w && tar -xf -
        $build"
    exit
fi
if [ "$(uname -s)" != Linux ] ||
    ! gcc --version 2>/dev/null | grep -q 'Free Software Foundation'; then
    echo "gcc.sh: no docker, and no GNU gcc on Linux to build with" >&2
    exit 1
fi
echo "gcc.sh: no docker: building with this machine's gcc, not $image"
dir=$(mktemp -d "${TMPDIR:-/tmp}/fern-gcc.XXXXXX")
trap 'rm -rf "$dir"' EXIT
trap 'exit 1' HUP INT TERM
tree | (cd "$dir" && tar -xf -)
(cd "$dir" && sh -c "$build")
