#!/bin/sh
# Dirty source and compiler settings must change a build's identity.
set -eu
fingerprint=$(pwd)/build/fingerprint
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
cd "$dir"
printf 'int x;\n' > source.c
printf 'cc -O2\n' | "$fingerprint" source.c > one
printf 'cc -O2\n' | "$fingerprint" source.c > same
cmp -s one same
printf 'cc -O1\n' | "$fingerprint" source.c > flags
if cmp -s one flags; then echo 'flags not fingerprinted' >&2; exit 1; fi
printf 'int y;\n' > source.c
printf 'cc -O2\n' | "$fingerprint" source.c > source
if cmp -s one source; then echo 'source not fingerprinted' >&2; exit 1; fi
if "$fingerprint" missing.c < /dev/null > missing; then
    echo 'missing source accepted' >&2
    exit 1
fi
echo 'fingerprint ok'
