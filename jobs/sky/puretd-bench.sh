#!/bin/sh
# PureTD's own benchmarks (fg-7xk.5): for each rules, hard decisions from
# self-play by PureTD's strongest net of those rules, sampled at 2-ply as
# bench-gadam was (2000 decisions), then rolled out by the same net, 1296
# games a decision with variance reduction, in 8 shards on c7i.48xlarge
# spot VMs. load weights puretd:<export> (README) makes the net fern's;
# sample.sh and rollout.sh know an export by its magic and load it so,
# after any set jacoby / cube use / gammons lines of the settings.
#
#   run              rules     net
#   puretd-jacoby    jacoby    cubeful_money 512,512,256,256 (cubeful-4l)
#   puretd-cubeful   cubeful   the same, played without jacoby
#   puretd-cubeless  cubeless  prob5 512,512,256,256 (prob5-4l)
#   puretd-dmp       dmp       dmp 512,512,256,256 (dmp-4l)
#
# Cost: PureTD's evaluation is about 2.6 times fern's 512,512 a value, so a
# shard about 30 minutes against bench-gadam's 11: about 4 VM-hours a
# rules, about $12 on spot ($35 on demand), $50 to $140 for all four, and
# the samples a few minutes on a c7i.16xlarge. Approved by the user
# 2026-12-09. Spot quota (640 vCPUs a region) runs 3 shards at once; the
# rest wait their turn.
#
#   sh jobs/sky/puretd-bench.sh sample     # the four samples
#   sh jobs/sky/puretd-bench.sh rollout cubeless   # once its sample is done
#
# Then, per run: aws s3 sync s3://fern-runs/rollouts/<run>/ ../runs/<run>/,
# merge, and score gnubg 0/1/2-ply, PureTD and fern's nets on it.
set -eu
P=../runs/puretd
what=${1:?usage: puretd-bench.sh sample|rollout [rules ...]}
shift
for r in jacoby:cubeful-4l:3710 cubeful:cubeful-4l:3720 cubeless:prob5-4l:3730 dmp:dmp-4l:3740; do
    rules=${r%%:*} rest=${r#*:}
    if [ $# -gt 0 ]; then
        case " $* " in *" $rules "*) ;; *) continue ;; esac
    fi
    net=$P/${rest%%:*}.bin seed=${r##*:}
    run=puretd-$rules
    s=$(mktemp -d)
    case $rules in
    jacoby) printf 'set cube use on\nset jacoby on\n' ;;
    cubeful) printf 'set cube use on\nset jacoby off\n' ;;
    cubeless) printf 'set cube use off\nset gammons on\n' ;;
    dmp) printf 'set cube use off\nset gammons off\n' ;;
    esac > "$s/rules"
    if [ "$what" = sample ]; then
        { cat "$s/rules"; printf 'set seed %s\nset sample ply 2\nset sample decisions 2000\n' "$seed"; } > "$s/settings"
        sh tools/sky/sample-launch.sh "$run" "$net" "$s/settings"
    else
        aws s3 cp "s3://fern-runs/samples/$run/sample.bm" "$s/sample.bm" --only-show-errors
        aws s3 cp "s3://fern-runs/samples/$run/sample.bm.games" "$s/sample.bm.games" --only-show-errors
        { cat "$s/rules"; printf 'set seed %s\nset rollout games 1296\nset rollout truncate off\nset rollout vr on\n' "$((seed + 1))"; } > "$s/settings"
        sh tools/sky/rollout-launch.sh "$run" "$net" "$s/sample.bm" "$s/settings" 8
    fi
done
