# What SkyPilot may do in AWS

The SkyPilot API server runs on the Mac and every aoe sandbox can reach
it, so whatever AWS credentials it holds, any agent holds. These policies
keep that to what fern's jobs need: EC2 in the two regions the jobs use,
the two run buckets, and handing the cluster role to the machines it
launches.

| File                      | Attached to                                  |
|---------------------------|----------------------------------------------|
| `skypilot-policy.json`    | IAM user `skypilot-server`, inline `skypilot` |
| `cluster-s3-policy.json`  | Role `skypilot-v1`, inline `fern-run-buckets` |

`skypilot-server` is the server's identity: an access key in
`~/.aws/credentials` under the profile `skypilot-server`, which the
server's container (`docker/sky-server/compose.yaml`) mounts read-only
and selects with `AWS_PROFILE`. A key does not expire as an SSO session
does, so the server can collect a run that outlasts the user's login.

`skypilot-v1` is the role SkyPilot gives every cluster, the jobs
controller included, which launches jobs' clusters with it. SkyPilot made
it with `AmazonEC2FullAccess` and `AmazonS3FullAccess`; the second is
replaced by `cluster-s3-policy.json`. EC2 stays full, since the
controller needs it to launch and recover clusters.

The server's `~/.sky/config.yaml` (`~/.sky-server` on the Mac) sets
`aws.remote_identity: SERVICE_ACCOUNT`. Without
it SkyPilot copies `~/.aws/credentials`, the key included, to every
cluster it launches when the server uses a key rather than SSO.

Both may also list the account's bucket names (`s3:ListAllMyBuckets`),
not their contents: `sky check`, which the jobs controller runs before
every job, counts AWS storage as broken without it.

Both policies deny deleting the buckets and changing who may reach them.
EC2 is limited by `aws:RequestedRegion`, so a job with `infra: aws` and no
region fails over only within us-east-1 and us-east-2 (us-west-2 has no
default VPC for SkyPilot anyway).

To change a policy, edit it here and put it again, as the administrator
(`AWS_PROFILE` set to that profile: the Mac's default identity has no
IAM):

    aws iam put-user-policy --user-name skypilot-server \
        --policy-name skypilot \
        --policy-document file://tools/sky/iam/skypilot-policy.json
    aws iam put-role-policy --role-name skypilot-v1 \
        --policy-name fern-run-buckets \
        --policy-document file://tools/sky/iam/cluster-s3-policy.json
