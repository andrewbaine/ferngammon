#!/bin/sh
# aoe host_hooks.before_start for the profile ferngammon-s3: mint one hour
# of credentials for the role ferngammon-agent-s3-read (read-only on
# s3://fern-runs) and hand only those three values to the sandbox. aoe
# takes KEY=VALUE lines from stdout and never logs it. Any failure exits
# non-zero, which aborts the sandbox's start.
set -eu
AWS=/usr/local/bin/aws
SRC=AdministratorAccess-356853385214
ROLE=arn:aws:iam::356853385214:role/ferngammon-agent-s3-read

# The source is the named profile alone, whatever the daemon's
# environment holds.
unset AWS_ACCESS_KEY_ID AWS_SECRET_ACCESS_KEY AWS_SESSION_TOKEN \
    AWS_PROFILE AWS_DEFAULT_PROFILE

name=aoe-$(printf %s "${AOE_SESSION_ID:-sandbox}" |
    tr -cd 'A-Za-z0-9_.@-' | cut -c1-40)

if ! out=$("$AWS" --profile "$SRC" sts assume-role \
        --role-arn "$ROLE" --role-session-name "$name" \
        --duration-seconds 3600 --output text \
        --query 'Credentials.[AccessKeyId,SecretAccessKey,SessionToken]'); then
    echo "ferngammon-s3-read: cannot assume $ROLE from profile $SRC;" \
        "try: aws sso login --profile $SRC" >&2
    exit 1
fi
set -- $out
if [ $# -ne 3 ] || [ -z "$3" ]; then
    echo "ferngammon-s3-read: assume-role gave no credentials" >&2
    exit 1
fi
printf 'AWS_ACCESS_KEY_ID=%s\nAWS_SECRET_ACCESS_KEY=%s\nAWS_SESSION_TOKEN=%s\n' \
    "$1" "$2" "$3"
