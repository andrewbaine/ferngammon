#!/bin/sh
# AGENTS.md stays small enough for every agent to read whole. Codex reads
# it, together with a global ~/.codex/AGENTS.md, only up to
# project_doc_max_bytes, 32 KiB by default, and drops the rest without a
# word. The limit here is 24 KiB, which leaves room for a global file.
# The file to check may be named, for testing this script.
set -eu
file=${1:-AGENTS.md}
limit=24576
size=$(wc -c < "$file" | tr -d ' ')
if [ "$size" -gt "$limit" ]; then
    echo "agents-size: $file is $size bytes, over the limit of $limit" \
        "(24 KiB)."
    echo "agents-size: Codex stops reading at 32 KiB, global file" \
        "included, and says nothing."
    echo "agents-size: move how-tos into docs/agents/, leaving the rules;" \
        "do not raise the limit."
    exit 1
fi
echo "agents-size ok ($size of $limit bytes)"
