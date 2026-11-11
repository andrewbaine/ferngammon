#!/bin/sh
# Links the hooks in tools/hooks into the repository's shared hooks
# directory. Worktrees share it, so run this once per clone, from any
# worktree.
set -e
top=$(git rev-parse --show-toplevel)
hooks=$(git rev-parse --path-format=absolute --git-common-dir)/hooks
mkdir -p "$hooks"
for hook in "$top"/tools/hooks/*; do
    name=$(basename "$hook")
    # Each hook runs the copy in whatever worktree is committing, so a
    # branch that changes a hook tests its own version, and a worktree on a
    # commit from before the hook existed simply has none.
    cat > "$hooks/$name" <<HOOK
#!/bin/sh
hook="\$(git rev-parse --show-toplevel)/tools/hooks/$name"
[ -x "\$hook" ] || exit 0
exec "\$hook" "\$@"
HOOK
    chmod +x "$hooks/$name"
    echo "installed $name"
done
