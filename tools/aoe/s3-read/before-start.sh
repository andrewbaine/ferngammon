#!/bin/sh
# aoe host_hooks.before_start for the profile ferngammon-s3: mint twelve
# hours of credentials for the role ferngammon-agent-s3-read (read-only
# on s3://fern-runs) and hand only those three values to the sandbox. aoe
# takes KEY=VALUE lines from stdout and never logs it. Any failure exits
# non-zero, which aborts the sandbox's start.
set -eu
AWS=/usr/local/bin/aws
KEY=$HOME/.aoe-hooks/ferngammon-s3.credentials
ROLE=arn:aws:iam::356853385214:role/ferngammon-agent-s3-read

# The source is the key of the IAM user ferngammon-agent-s3 alone, whatever
# the daemon's environment or ~/.aws holds. It must be a user: a role that
# assumes a role, as an SSO login does, gets an hour at most.
unset AWS_ACCESS_KEY_ID AWS_SECRET_ACCESS_KEY AWS_SESSION_TOKEN \
    AWS_PROFILE AWS_DEFAULT_PROFILE
export AWS_SHARED_CREDENTIALS_FILE="$KEY" AWS_CONFIG_FILE=/dev/null
if [ ! -r "$KEY" ]; then
    echo "ferngammon-s3-read: cannot read $KEY" >&2
    exit 1
fi

name=aoe-$(printf %s "${AOE_SESSION_ID:-sandbox}" |
    tr -cd 'A-Za-z0-9_.@-' | cut -c1-40)

if ! out=$("$AWS" --region us-east-2 sts assume-role \
        --role-arn "$ROLE" --role-session-name "$name" \
        --duration-seconds 43200 --output text \
        --query 'Credentials.[AccessKeyId,SecretAccessKey,SessionToken]'); then
    echo "ferngammon-s3-read: cannot assume $ROLE with the key" \
        "in $KEY" >&2
    exit 1
fi
set -- $out
if [ $# -ne 3 ] || [ -z "$3" ]; then
    echo "ferngammon-s3-read: assume-role gave no credentials" >&2
    exit 1
fi
printf 'AWS_ACCESS_KEY_ID=%s\nAWS_SECRET_ACCESS_KEY=%s\nAWS_SESSION_TOKEN=%s\n' \
    "$1" "$2" "$3"
