# Reading s3://fern-runs from an aoe sandbox

A sandbox mounts no AWS credentials. Sessions of the aoe profile
`ferngammon-s3` are given one hour of the role `ferngammon-agent-s3-read`
when their container starts, so `aws s3 ls`, `cp` and `sync` from
`s3://fern-runs` work in them as they are written. Other profiles get
nothing.

| File                | Where it goes                                         |
|---------------------|-------------------------------------------------------|
| `trust-policy.json` | Role `ferngammon-agent-s3-read`, who may assume it    |
| `read-policy.json`  | The role's inline policy `fern-runs-read`             |
| `before-start.sh`   | `~/.aoe-hooks/ferngammon-s3-read.sh` on the Mac, 0700 |

The role may list `fern-runs` and get its objects, and nothing else: no
write or delete, no other bucket, not the list of bucket names, no IAM or
EC2. The bucket is encrypted with S3's own keys, so reading needs no KMS
permission. Only the Mac's SSO administrator role may assume it, and a
session of it lasts an hour at most.

The hook is aoe's `host_hooks.before_start`, which runs on the Mac
before a sandbox's container is created or restarted. It assumes the
role with the named profile `AdministratorAccess-356853385214` and
prints three `KEY=VALUE` lines, which aoe makes the container's
`AWS_ACCESS_KEY_ID`, `AWS_SECRET_ACCESS_KEY` and `AWS_SESSION_TOKEN`
without logging them. The SSO session, `~/.aws` and the administrator's
credentials stay on the Mac. If it cannot get credentials it exits 1 and
aoe refuses to start the sandbox: `aws sso login --profile
AdministratorAccess-356853385214`, then start it again.

The installed hook lives outside every directory a sandbox mounts. A
sandbox mounts all of `ferngammon/` for writing, so aoe must never be
pointed at this copy: an agent could change what the Mac runs.

## Setting it up

Once per account:

    aws iam create-role --role-name ferngammon-agent-s3-read \
        --max-session-duration 3600 \
        --assume-role-policy-document file://tools/aoe/s3-read/trust-policy.json
    aws iam put-role-policy --role-name ferngammon-agent-s3-read \
        --policy-name fern-runs-read \
        --policy-document file://tools/aoe/s3-read/read-policy.json

Once per Mac:

    mkdir -m 700 ~/.aoe-hooks
    install -m 700 tools/aoe/s3-read/before-start.sh \
        ~/.aoe-hooks/ferngammon-s3-read.sh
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
they do not refresh while it runs. Start the collector when its jobs are
ready to collect, not before:

    aoe add -p ferngammon-s3 --sandbox ...

In it, `aws sts get-caller-identity` names
`assumed-role/ferngammon-agent-s3-read/aoe-<session id>`. After an hour
every `aws` command fails with `ExpiredToken`. `aoe session restart`
does not help: it keeps the container and so its credentials (checked
with aoe 1.28.0 on 2026-12-16). Start a new session for a new hour, and
keep a collection to what an hour can copy. The role's session name is
in CloudTrail, so a read can be traced to its sandbox.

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
