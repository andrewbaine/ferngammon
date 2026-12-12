#!/bin/sh
# Builds and tests the working tree under gcc 13 on Linux, in docker: make
# gcc. The Mac builds with clang and allocates with better alignment than
# glibc, so some warnings and faults show only here: gcc's
# -Wformat-truncation, and a heap GameState aligned to 16 bytes, not 32,
# which gcc's aligned stores fault on. Warnings are errors.
#
# GCC_ALIGN=1 adds the alignment sanitizer, which stops at the first
# misaligned access, faulting or not; it makes build/test about four times
# slower. GCC_IMAGE names another image.
#
# The tree is copied as it stands, uncommitted changes and all, without
# build/, so the container builds from clean and leaves the worktree alone.
set -eu
image=${GCC_IMAGE:-gcc:13}
flags='-std=c11 -O2 -g -march=native -pthread -Wall -Wextra -Wpedantic'
flags="$flags -Werror"
if [ -n "${GCC_ALIGN:-}" ]; then
    flags="$flags -fsanitize=alignment -fno-sanitize-recover=alignment"
fi
golden=test/data/successors-golden.10-games.jsonl.gz
cd "$(git rev-parse --show-toplevel)"
# Files git tracks or would track. ustar has no room for the extended
# attributes macOS's tar would add, which GNU tar complains of.
git ls-files -z --cached --others --exclude-standard |
    tar --format=ustar --null -T - -cf - |
    docker run -i --rm "$image" sh -c "
        set -e
        mkdir /w && cd /w && tar -xf -
        gcc --version | head -1
        make -j\$(nproc) CC=gcc CCACHE= LIBEDIT= CFLAGS='$flags' \
            build/test build/test-successors build/fern
        ./build/test
        gzip -dc $golden | ./build/test-successors
        echo gcc ok"
