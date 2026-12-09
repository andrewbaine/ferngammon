# Run names, sourced by tools/sky/launch.sh and test/names.sh.
#
# A run launched with an id (ARM_ID) is named for what it is and where it
# came from:
#
#   <rules>-<id>-<parent>-<op><shape>-<backup>-s<k>
#   cbf-dkpbla-qocrihs1-d999-x-s1
#
#   rules   dmp, cbl (cubeless), cbf (cubeful) or jac (jacoby, money)
#   id      six lowercase letters, the arm's, shared by its seeds; its row
#           in jobs/runs.tsv says what the arm is
#   parent  the run it starts from, its id and seed (qocrihs1), or root
#   op      d (deepened: a layer added before the output, as wide as the
#           last or narrower), w (widened), c (continued, the shape kept, the rules
#           perhaps changed) or n (new, from random weights)
#   shape   one hex digit a hidden layer, its width's log 2: 77 is
#           128,128, 99 512,512, 999 512,512,512, AA 1024,1024; a width
#           not a power of 2 is spelled out, as w208x176
#   backup  a letter a phase, in order: s sampled, x sextet, b bellman;
#           b with the train ply after it when that is not 0: xb1 is
#           sextet, then bellman at 1-ply
#   s<k>    the seed, last, so that ${name%-s*} is the arm's runs
#
# Arms without an id keep the names of before: <arm>-<shape>-s<k>, and
# runs before 2026-12-05 <arm>-s<k>.

# The code of a shape, as "9988" for 512,512,256,256.
width_code() {
    code=
    for x in $(echo "$1" | tr ',' ' '); do
        d=0 v=1
        while [ "$v" -lt "$x" ]; do v=$((v * 2)); d=$((d + 1)); done
        if [ "$v" -ne "$x" ] || [ "$d" -gt 15 ]; then
            echo "w$(echo "$1" | tr ',' 'x')"
            return
        fi
        code=$code$(printf '%X' "$d")
    done
    echo "$code"
}

# The code of fern's rules; empty is fern's default, cubeless.
rules_code() {
    case $1 in
    dmp) echo dmp ;;
    cubeless | '') echo cbl ;;
    cubeful) echo cbf ;;
    jacoby) echo jac ;;
    *) return 1 ;;
    esac
}

# The backups of "backup:seconds ..." phases, a letter each, and the run's
# train ply, a digit after each b when it is not 0 (fern trains above
# 0-ply only by bellman).
backup_code() {
    code= ply=${2:-0}
    [ "$ply" = 0 ] && ply=
    for p in $1; do
        case ${p%%:*} in
        sampled) code=${code}s ;;
        sextet) code=${code}x ;;
        bellman) code=${code}b$ply ;;
        *) return 1 ;;
        esac
    done
    echo "$code"
}

# The op of a run from its parent (or "root") and its GROW commands, as
# "deepen=2": d, w, c or n. Deepening and widening together is refused:
# a name has one op.
op_code() {
    parent=$1 grow=$2
    if [ "$parent" = root ]; then
        [ -z "$grow" ] || return 1
        echo n
        return
    fi
    case $grow in
    '') echo c ;;
    deepen=*) case $grow in *+*) return 1 ;; esac; echo d ;;
    widen=*) case $grow in *+*) return 1 ;; esac; echo w ;;
    *) return 1 ;;
    esac
}

# The name of a run: rules id parent op shape backup seed, as codes.
run_name() {
    echo "$1-$2-$3-$4$5-$6-s$7"
}
