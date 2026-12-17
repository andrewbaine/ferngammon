# Reading s3://fern-runs from an aoe sandbox

A sandbox mounts no AWS credentials. Sessions of the aoe profile
`ferngammon-s3` are given twelve hours of the role
`ferngammon-agent-s3-read` when their container starts, so `aws s3 ls`,
`cp` and `sync` from `s3://fern-runs` work in them as they are written.
Other profiles get nothing.

| File                | Where it goes                                         |
|---------------------|-------------------------------------------------------|
| `trust-policy.json` | Role `ferngammon-agent-s3-read`, who may assume it    |
| `read-policy.json`  | The role's inline policy `fern-runs-read`             |
| `before-start.sh`   | `~/.aoe-hooks/ferngammon-s3-read.sh` on the Mac, 0700 |

The role may list `fern-runs` and get its objects, and nothing else: no
write or delete, no other bucket, not the list of bucket names, no IAM or
EC2. The bucket is encrypted with S3's own keys, so reading needs no KMS
permission. Two principals may assume it: the IAM user
`ferngammon-agent-s3`, for twelve hours at most, and the Mac's SSO
administrator role, for one, since AWS caps a role assumed from another
role at an hour. The user has no policy of its own, so its key is good for
assuming this role and nothing else.

The hook is aoe's `host_hooks.before_start`, which runs on the Mac
before a sandbox's container is created or restarted. It assumes the
role with the user's key, in `~/.aoe-hooks/ferngammon-s3.credentials`,
and prints three `KEY=VALUE` lines, which aoe makes the container's
`AWS_ACCESS_KEY_ID`, `AWS_SECRET_ACCESS_KEY` and `AWS_SESSION_TOKEN`
without logging them. The user's key, the SSO session and `~/.aws` stay
on the Mac, and no SSO login is needed. If it cannot get credentials it
exits 1 and aoe refuses to start the sandbox.

The key does not expire. It is kept out of `~/.aws/credentials` because
the SkyPilot server's container mounts that file.

The installed hook lives outside every directory a sandbox mounts. A
sandbox mounts all of `ferngammon/` for writing, so aoe must never be
pointed at this copy: an agent could change what the Mac runs.

## Setting it up

Once per account, as the administrator (`aws sso login`, and
`AWS_PROFILE` set to the administrator's profile). The user comes first:
a trust policy cannot name one that does not exist.

    aws iam create-user --user-name ferngammon-agent-s3
    aws iam create-role --role-name ferngammon-agent-s3-read \
        --max-session-duration 43200 \
        --assume-role-policy-document file://tools/aoe/s3-read/trust-policy.json
    aws iam put-role-policy --role-name ferngammon-agent-s3-read \
        --policy-name fern-runs-read \
        --policy-document file://tools/aoe/s3-read/read-policy.json

Once per Mac:

    mkdir -m 700 ~/.aoe-hooks
    install -m 700 tools/aoe/s3-read/before-start.sh \
        ~/.aoe-hooks/ferngammon-s3-read.sh
    (umask 077; aws iam create-access-key \
        --user-name ferngammon-agent-s3 --output text \
        --query 'AccessKey.[AccessKeyId,SecretAccessKey]' |
        awk '{ print "[default]"
               print "aws_access_key_id = " $1
               print "aws_secret_access_key = " $2 }' \
        > ~/.aoe-hooks/ferngammon-s3.credentials)
    aoe profile create ferngammon-s3

Then `~/.agent-of-empires/profiles/ferngammon-s3/config.toml`, mode 600,
is the `ferngammon` profile's file with `"AWS_DEFAULT_REGION=us-east-2"`
added to `[sandbox] environment`, and:

    [host_hooks]
    before_start = ["/Users/<you>/.aoe-hooks/ferngammon-s3-read.sh"]

aoe honours `host_hooks` only in the global and profile configs, never
in a repository's.

## Starting a collector

The credentials are the container's environment, set when it starts, and
they do not refresh while it runs. A collector has twelve hours from
then, so start it when its jobs are ready to collect, not before:

    aoe add -p ferngammon-s3 --sandbox ...

In it, `aws sts get-caller-identity` names
`assumed-role/ferngammon-agent-s3-read/aoe-<session id>`. After twelve
hours every `aws` command fails with `ExpiredToken`. `aoe session restart`
does not help: it keeps the container and so its credentials (checked
with aoe 1.28.0 on 2026-12-16). For longer, start a new session. The
role's session name is in CloudTrail, so a read can be traced to its
sandbox.

## Checking the policy

Without writing anything, one resource to a call:

    aws iam simulate-principal-policy \
        --policy-source-arn arn:aws:iam::356853385214:role/ferngammon-agent-s3-read \
        --action-names s3:GetObject s3:PutObject s3:DeleteObject \
        --resource-arns arn:aws:s3:::fern-runs/x

On 2026-12-16 it allowed `s3:ListBucket` on `fern-runs` and
`s3:GetObject` on its objects, and denied put, delete, ACL, tagging and
version actions there, every bucket-level change, list and get on two
other buckets, `s3:ListAllMyBuckets`, and IAM, EC2, STS and KMS actions.
