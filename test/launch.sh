#!/bin/sh
# tools/sky/launch.sh when sky jobs launch fails: the other runs are still
# launched, the failed ones are named at the end with the command that
# launches them again, and it exits 1. And launch.sh given a name that is
# not a run of the experiment: it launches nothing and exits 1. In a
# scratch git repository, with stand-ins for sky and docker.
set -eu
top=$PWD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail=0
no() { echo "launch: $*"; fail=1; }

mkdir -p "$tmp/bin" "$tmp/home" "$tmp/repo/tools/sky" "$tmp/repo/jobs/sky"
# sky jobs launch -y -d -n <job> ... logs the job, and fails if it is one
# of $FAIL.
cat > "$tmp/bin/sky" <<'X2'
#!/bin/sh
echo "$6" >> "$SKYLOG"
for j in $FAIL; do
    [ "$j" != "$6" ] || { echo "ApiServerConnectionError" >&2; exit 1; }
done
X2
printf '#!/bin/sh\necho true\n' > "$tmp/bin/docker"
chmod +x "$tmp/bin/sky" "$tmp/bin/docker"

cd "$tmp/repo"
cp "$top/tools/sky/launch.sh" "$top/tools/sky/names.sh" \
    "$top/tools/sky/api.sh" tools/sky/
echo '# id' > jobs/runs.tsv
cat > jobs/sky/x.sh <<'X2'
EXP=x
HIDDEN=128,128
RUNS="
a-s1 1 sextet:100
b-s1 1 sextet:100
c-s1 1 sextet:100
"
X2
git init -q
git add -A
git -c user.name=t -c user.email=t@t commit -qm one

# launch <jobs that fail> [run ...]: launch.sh's output; the jobs asked of
# sky are in sky.log.
launch() {
    FAIL=$1
    shift
    : > "$tmp/sky.log"
    SKYPILOT_API_SERVER_ENDPOINT=http://fern:pw@127.0.0.1:46580 \
    HOME=$tmp/home PATH="$tmp/bin:$PATH" SKYLOG=$tmp/sky.log FAIL=$FAIL \
        sh tools/sky/launch.sh jobs/sky/x.sh "$@" 2>&1
}
asked() { tr '\n' ' ' < "$tmp/sky.log"; }
all="fern-x-a-77-s1 fern-x-b-77-s1 fern-x-c-77-s1 "

out=$(launch "") || no "no failure: exits non-zero: $out"
[ "$(asked)" = "$all" ] || no "no failure: launched $(asked)"
echo "$out" | grep -q 'failed' && no "no failure: one reported: $out"

out=$(launch fern-x-b-77-s1) && no "middle run failed: exits 0"
[ "$(asked)" = "$all" ] || no "middle run failed: launched $(asked)"
[ "$(echo "$out" | tail -n 4)" = "sky jobs launch failed for:
    x/b-77-s1
launch again those that sky jobs queue does not show:
    tools/sky/launch.sh jobs/sky/x.sh b-s1" ] ||
    no "middle run failed: reported as: $out"

out=$(launch "fern-x-a-77-s1 fern-x-c-77-s1") && no "two failed: exits 0"
[ "$(asked)" = "$all" ] || no "two failed: launched $(asked)"
echo "$out" | grep -q '^    x/a-77-s1$' || no "two failed: a unnamed: $out"
echo "$out" | grep -q '^    x/c-77-s1$' || no "two failed: c unnamed: $out"
[ "$(echo "$out" | tail -n 1)" = \
    "    tools/sky/launch.sh jobs/sky/x.sh a-s1 c-s1" ] ||
    no "two failed: wrong command: $out"

# The command it gives launches the failed runs and no others.
out=$(launch "" a-s1 c-s1) || no "launched again: exits non-zero: $out"
[ "$(asked)" = "fern-x-a-77-s1 fern-x-c-77-s1 " ] ||
    no "launched again: launched $(asked)"

# refused <what> <unknown name> [run ...]: nothing is launched, with DRY=1
# or without, and the unknown name is given.
refused() {
    what=$1 name=$2
    shift 2
    for DRY in "" 1; do
        export DRY
        out=$(launch "" "$@") && no "$what, DRY=$DRY: exits 0"
        [ -z "$(asked)" ] || no "$what, DRY=$DRY: launched $(asked)"
        [ "$(echo "$out" | grep 'has no run')" = \
            "jobs/sky/x.sh has no run '$name'" ] ||
            no "$what, DRY=$DRY: reported as: $out"
        echo "$out" | grep -q '^launching' &&
            no "$what, DRY=$DRY: said to launch: $out"
    done
    unset DRY
}
refused "unknown name" nosuch-s1 nosuch-s1
refused "one mistyped" b-s2 a-s1 b-s2 c-s1
refused "name with its shape code" a-77-s1 a-77-s1
refused "name as a pattern" '.-s1' '.-s1'

[ "$fail" = 0 ] && echo "launch ok"
exit "$fail"
