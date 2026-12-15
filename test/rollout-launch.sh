#!/bin/sh
# tools/sky/rollout-launch.sh's record of launches and its refusal to add
# shards built from other sources than a run's earlier ones, in a scratch
# git repository, with a directory for the bucket and stand-ins for aws
# and sky.
set -eu
top=$PWD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail=0
no() { echo "rollout-launch: $*"; fail=1; }

mkdir -p "$tmp/bin" "$tmp/home" "$tmp/s3" "$tmp/repo/tools/sky" "$tmp/repo/src"
cat > "$tmp/bin/aws" <<'X'
#!/bin/sh
# aws s3 cp <from> <to> and aws s3 ls <prefix>, on $S3 for s3://.
set -eu
s3_path() { case $1 in s3://*) echo "$S3/${1#s3://}" ;; *) echo "$1" ;; esac; }
case $2 in
cp)
    from=$(s3_path "$3") to=$(s3_path "$4")
    [ "$from" = - ] || [ -f "$from" ] || exit 1
    mkdir -p "$(dirname "$to")"
    if [ "$from" = - ]; then cat > "$to"; else cp "$from" "$to"; fi ;;
ls)
    d=$(s3_path "$3")
    [ -d "$d" ] || exit 1
    ls "$d" | sed 's/^/2026-12-10 00:00:00 1 /' ;;
esac
X
printf '#!/bin/sh\necho "sky $*" >> "$SKYLOG"\n' > "$tmp/bin/sky"
# The server's container runs, so tools/sky/api.sh only checks that sky
# is logged in to it.
printf '#!/bin/sh\necho true\n' > "$tmp/bin/docker"
chmod +x "$tmp/bin/aws" "$tmp/bin/sky" "$tmp/bin/docker"

cd "$tmp/repo"
cp "$top/tools/sky/rollout-launch.sh" "$top/tools/sky/api.sh" tools/sky/
echo one > src/a.c
echo all: > Makefile
echo net > net.net
echo sample > sample.bm
echo 'set seed 1' > settings
printf 'net.net\nsample.bm\nsettings\n' > .gitignore
git init -q
git add -A
git -c user.name=t -c user.email=t@t commit -qm one
one=$(git rev-parse --short HEAD)

launch() {
    SKYPILOT_API_SERVER_ENDPOINT=http://fern:pw@127.0.0.1:46580 \
    HOME=$tmp/home PATH="$tmp/bin:$PATH" S3=$tmp/s3 SKYLOG=$tmp/sky.log \
        sh tools/sky/rollout-launch.sh r net.net sample.bm settings 4 "$@" 2>&1
}
remote=$tmp/s3/fern-runs/rollouts/r

out=$(launch) || no "first launch refused: $out"
[ "$(cat "$remote/commit")" = "$one" ] || no "commit is not $one"
grep -q " $one 0/4 1/4 2/4 3/4\$" "$remote/launches" ||
    no "first launch not recorded: $(cat "$remote/launches")"
[ "$(grep -c fern-rollout-r- "$tmp/sky.log")" = 4 ] || no "not 4 shards launched"

# A change outside the build's sources is no reason to refuse.
echo doc > notes
git add notes
git -c user.name=t -c user.email=t@t commit -qm notes
out=$(launch 2) || no "relaunch at the same build refused: $out"
[ "$(wc -l < "$remote/launches")" -eq 2 ] || no "relaunch not recorded"
tail -n 1 "$remote/launches" | grep -q " $(git rev-parse --short HEAD) 2/4\$" ||
    no "relaunch of shard 2 recorded as $(tail -n 1 "$remote/launches")"

# A change to src/ is.
echo two > src/a.c
git -c user.name=t -c user.email=t@t commit -qam two
out=$(launch 3) && no "relaunch from another build taken"
# Either commit launched so far had the first build.
echo "$out" | grep -q 'launched from [0-9a-f]*, whose build differs' ||
    no "refusal unexplained: $out"
echo "$out" | grep -q '^    src/a.c$' || no "differing file not named: $out"
c=$(echo "$out" | sed -n 's/.*git switch --detach //p')
git diff --quiet "$c" "$one" -- src || no "way out $c is not the first build"
[ "$(wc -l < "$remote/launches")" -eq 2 ] || no "refused launch recorded"
out=$(ANY_BUILD=1 launch 3) || no "ANY_BUILD=1 refused: $out"
echo "$out" | grep -q '^warning: ANY_BUILD=1' || no "ANY_BUILD=1 unwarned: $out"

# A run from before launches were kept: its commit file, once it has a shard.
rm -rf "$remote"
launch > /dev/null
rm "$remote/launches"
echo "$one" > "$remote/commit"
out=$(launch 1) || no "run without shards refused: $out"
[ "$(cat "$remote/commit")" = "$(git rev-parse --short HEAD)" ] ||
    no "commit of a run without shards not renewed"
rm "$remote/launches"
echo "$one" > "$remote/commit"
: > "$remote/shard-0-of-4.bm"
out=$(launch 1) && no "old run with a shard from another build taken"
echo "$out" | grep -q "launched from $one" || no "old run refusal: $out"

# A commit that is not in the repository.
echo "2026-12-10T00:00:00Z abcdef0 0/4" > "$remote/launches"
out=$(launch 1) && no "unknown commit taken"
echo "$out" | grep -q 'abcdef0, which is not here' || no "unknown commit: $out"

[ "$fail" = 0 ] && echo "rollout-launch ok"
exit "$fail"
