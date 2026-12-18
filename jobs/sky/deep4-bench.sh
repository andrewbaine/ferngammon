#!/bin/sh
# Benchmarks from the best net of each rules on 2026-12-18
# (docs/results.md), deep4's, as bench-gadam and its siblings were made
# from the 512,512 nets two generations back: 2000 hard decisions from the
# net's self-play, sampled at 2-ply, then rolled out by the same net, 1296
# games a decision with variance reduction, untruncated, in 8 shards on
# c7i.48xlarge spot VMs. The rules come from the checkpoint.
#
#   run              rules     net (in ../runs/deep4/)
#   deep4-cubeful    cubeful   cbf-wceuoo-lzxbaus1-c9988-x-s2/run/130839906.net
#   deep4-money      jacoby    jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net
#   deep4-cubeless   cubeless  cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net
#   deep4-dmp        dmp       dmp-pzppko-wgrofls2-d9988-x-s1/run/84310609.net
#
# Cost: PureTD's 512,512,256,256 nets, through the same kernels, took about
# 21 minutes a shard, so about 2.8 VM-hours a rules at about $3 an hour
# spot: $36 to $40 for all four with the samples, up to about $64 if spot
# is dear. Approved by the user 2026-12-18.
#
#   sh jobs/sky/deep4-bench.sh sample [rules ...]
#   sh jobs/sky/deep4-bench.sh rollout [rules ...]   # once its sample is done
#
# rules are cubeful, money, cubeless and dmp; none names all four. Then,
# per run: aws s3 sync s3://fern-runs/rollouts/<run>/ ../runs/<run>/,
# merge, and score gnubg 0/1/2-ply, PureTD and fern's nets on it.
set -eu
D=../runs/deep4
what=${1:-}
case $what in sample | rollout) shift ;; *)
    echo 'usage: deep4-bench.sh sample|rollout [rules ...]' >&2; exit 2 ;;
esac
for r in \
    cubeful:cbf-wceuoo-lzxbaus1-c9988-x-s2/run/130839906.net:4300 \
    money:jac-wgntlx-zijkois2-d9988-x-s1/run/105340000.net:4400 \
    cubeless:cbl-ofnpoe-rqqydws1-c998-x-s1/run/96090937.net:4500 \
    dmp:dmp-pzppko-wgrofls2-d9988-x-s1/run/84310609.net:4600; do
    rules=${r%%:*} rest=${r#*:}
    if [ $# -gt 0 ]; then
        case " $* " in *" $rules "*) ;; *) continue ;; esac
    fi
    net=$D/${rest%%:*} seed=${r##*:}
    run=deep4-$rules
    s=$(mktemp -d)
    if [ "$what" = sample ]; then
        printf 'set seed %s\nset sample ply 2\nset sample decisions 2000\n' \
            "$seed" > "$s/settings"
        sh tools/sky/sample-launch.sh "$run" "$net" "$s/settings"
    else
        printf 'set seed %s\nset rollout games 1296\nset rollout truncate off\nset rollout vr on\n' \
            "$((seed + 1))" > "$s/settings"
        sh tools/sky/rollout-launch.sh "$run" "$net" \
            "s3://fern-runs/samples/$run" "$s/settings" 8
    fi
    rm -rf "$s"
done
