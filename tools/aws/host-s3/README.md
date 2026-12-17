# The Mac's default AWS identity

A shell on the Mac, and so an agent run there outside a sandbox, has the
role `fern-host-s3` unless it asks for another. The role may list
`s3://fern-runs` and read and write its objects, which is what the
collect and score scripts in `tools/sky/` need. It may not delete
objects, reach another bucket, or touch IAM or EC2.

| File                     | Where it goes                                       |
|--------------------------|-----------------------------------------------------|
| `trust-policy.json`      | Role `fern-host-s3`: the SSO administrator may assume it |
| `read-write-policy.json` | The role's inline policy `fern-runs-read-write`     |

This stops accidents, not intent. The administrator's profile is still
in `~/.aws/config`, so while its SSO login lasts anything on the Mac can
name it. Only a sandbox, which mounts no `~/.aws`, is kept from it.

`aws` assumes the role by itself with the SSO login, and renews it while
the login lasts. Log in by naming the administrator, since the default
profile has no SSO settings of its own:

    aws sso login --profile AdministratorAccess-356853385214

Administration names it too: `aws --profile
AdministratorAccess-356853385214 iam ...`.

## Setting it up

Once per account:

    export AWS_PROFILE=AdministratorAccess-356853385214
    aws iam create-role --role-name fern-host-s3 \
        --assume-role-policy-document file://tools/aws/host-s3/trust-policy.json
    aws iam put-role-policy --role-name fern-host-s3 \
        --policy-name fern-runs-read-write \
        --policy-document file://tools/aws/host-s3/read-write-policy.json
    unset AWS_PROFILE

Once per Mac, in `~/.aws/config`, beside the administrator's profile:

    [default]
    region = us-east-2
    role_arn = arn:aws:iam::356853385214:role/fern-host-s3
    source_profile = AdministratorAccess-356853385214

No shell startup file may export `AWS_PROFILE` or `AWS_DEFAULT_PROFILE`:
either would override it.

Checked on 2026-12-17 in a fresh login shell: listing, putting and
getting in `fern-runs` worked; deleting there, listing
`speedy-checkpoints`, `iam list-users` and `ec2 describe-instances` were
refused.
