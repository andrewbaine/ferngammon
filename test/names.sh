#!/bin/sh
# Run names (tools/sky/names.sh) and launch.sh's checks of them against
# jobs/runs.tsv, by dry runs of experiments in a scratch directory.
set -eu
. tools/sky/names.sh
fail=0
is() {
    if [ "$2" = "$3" ]; then :; else
        echo "names: $1: got '$2', want '$3'"; fail=1
    fi
}
is "shape 512,512,512" "$(width_code 512,512,512)" 999
is "shape 1024,1024" "$(width_code 1024,1024)" AA
is "shape 208,176" "$(width_code 208,176)" w208x176
is "rules jacoby" "$(rules_code jacoby)" jac
is "rules default" "$(rules_code '')" cbl
is "backup phases" "$(backup_code 'sampled:100 sextet:200 bellman:50')" sxb
is "backup at 1-ply" "$(backup_code 'sextet:100 bellman:50' 1)" xb1
is "backup at 0-ply" "$(backup_code 'bellman:50' 0)" b
is "op root" "$(op_code root '')" n
is "op continue" "$(op_code qocrihs1 '')" c
is "op deepen" "$(op_code qocrihs1 deepen=2)" d
is "op deepen narrower" "$(op_code qocrihs1 deepen=2=256)" d
is "shape 512,512,256" "$(width_code 512,512,256)" 998
is "op widen" "$(op_code qocrihs1 widen=512,512)" w
op_code qocrihs1 'widen=512+deepen=1' > /dev/null 2>&1 &&
    { echo "names: deepen and widen together were taken"; fail=1; }
op_code root deepen=1 > /dev/null 2>&1 &&
    { echo "names: a grown net from root was taken"; fail=1; }
backup_code 'lambda:10' > /dev/null 2>&1 &&
    { echo "names: an unknown backup was taken"; fail=1; }
# A backup of s beside the seed: the arm is still all but the seed.
n=$(run_name cbf dkpbla qocrihs1 d 999 s 2)
is "name" "$n" cbf-dkpbla-qocrihs1-d999-s-s2
is "arm of a name" "${n%-s*}" cbf-dkpbla-qocrihs1-d999-s
is "seed of a name" "${n##*-s}" 2

# launch.sh, dry, on a scratch experiment and registry.
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/jobs/sky" "$tmp/tools/sky"
cp tools/sky/launch.sh tools/sky/names.sh "$tmp/tools/sky/"
T=$(printf '\t')
cat > "$tmp/jobs/runs.tsv" <<ROWS
# id${T}exp${T}stem${T}rules${T}hidden${T}parent${T}what
qocrih${T}optsplit2${T}gadam${T}cbf${T}512,512${T}bexiwhs1${T}a parent
dkpbla${T}deep3${T}cbf-dkpbla-qocrihs1-d999-x${T}cbf${T}512,512,512${T}qocrihs1${T}deepened
zfjgzs${T}deep3${T}cbf-zfjgzs-qocrihs1-c99-x${T}cbf${T}512,512${T}qocrihs1${T}continued
ROWS
exp() {
    cat > "$tmp/jobs/sky/x.sh" <<X
EXP=deep3
HIDDEN=512,512
RULES=cubeful
FROM=optsplit2/gadam-s1/run/35879906.net
ARM_ID="d:dkpbla c:zfjgzs"
ARM_PARENT="d:qocrihs1 c:qocrihs1"
ARM_HIDDEN="d:512,512,512"
ARM_GROW="d:$1"
RUNS="
d-s1 1 sextet:100
c-s1 1 sextet:100
"
X
    (cd "$tmp" && PATH="$tmp/bin:$PATH" DRY=1 sh tools/sky/launch.sh jobs/sky/x.sh 2>&1)
}
mkdir -p "$tmp/bin"
printf '#!/bin/sh\n' > "$tmp/bin/sky"
chmod +x "$tmp/bin/sky"
out=$(exp deepen=2)
echo "$out" | grep -q 'launching deep3/cbf-dkpbla-qocrihs1-d999-x-s1:' ||
    { echo "names: deepened arm misnamed: $out"; fail=1; }
echo "$out" | grep -q 'launching deep3/cbf-zfjgzs-qocrihs1-c99-x-s1:' ||
    { echo "names: continued arm misnamed: $out"; fail=1; }
out=$(exp deepen=2=512)
echo "$out" | grep -q 'launching deep3/cbf-dkpbla-qocrihs1-d999-x-s1:.* by deepen=2=512' ||
    { echo "names: deepen with a width refused: $out"; fail=1; }
out=$(exp deepen=1=256) && { echo "names: deepen=1=256 of 2 layers was taken"; fail=1; }
out=$(exp deepen=1) && { echo "names: deepen=1 of 2 layers was taken"; fail=1; }
echo "$out" | grep -q 'd deepens after the last hidden layer: deepen=2' ||
    { echo "names: wrong message for deepen=1: $out"; fail=1; }
sed -i.bak 's/cbf-dkpbla-qocrihs1-d999-x/cbf-dkpbla-qocrihs1-d999-b/' "$tmp/jobs/runs.tsv"
out=$(exp deepen=2) && { echo "names: a stem not in the registry was taken"; fail=1; }
echo "$out" | grep -q "dkpbla's stem is not cbf-dkpbla-qocrihs1-d999-x" ||
    { echo "names: wrong message for a bad stem: $out"; fail=1; }
mv "$tmp/jobs/runs.tsv.bak" "$tmp/jobs/runs.tsv"
echo "zfjgzs${T}deep3${T}x${T}cbf${T}512,512${T}root${T}again" >> "$tmp/jobs/runs.tsv"
out=$(exp deepen=2) && { echo "names: an id used twice was taken"; fail=1; }
echo "$out" | grep -q 'ids used twice: zfjgzs' ||
    { echo "names: wrong message for a repeated id: $out"; fail=1; }
[ "$fail" -eq 0 ] && echo "names ok"
exit "$fail"
