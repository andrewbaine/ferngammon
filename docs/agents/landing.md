# Landing: branch, rebase, merge, clean up

The git commands behind AGENTS.md's "Your worktree" and "Land the
plane", what to do when they go wrong, and a whole landing worked
through. AGENTS.md holds the rules; read this before your first landing
in a session.

## A bead's branch

Every bead gets a branch named after its id, made from main inside your
worktree:

    git switch -c fg-xxx main         # git switch fg-xxx to resume one

Before your first bead, with a clean tree, bring the worktree up to main
(`git merge --ff-only main`) and reread AGENTS.md if it changed. Switch
branches only from a clean tree whose branch has landed or is left for
later.

## Landing on main

Rebase onto main, run the tests there (unless the branch is docs only,
as AGENTS.md's "Build and test" defines it), and fast-forward main:

    git -c core.checkStat=minimal rebase main
    make test
    git -C ../main merge --ff-only fg-xxx
    git -C ../main status -sb | head -1     # ## main...origin/main

The merge pushes main to origin by itself (`tools/hooks/post-merge`),
since aoe starts new worktrees from origin/main. If it warns that the
push failed, or `status -sb` shows main ahead of origin, push by hand:
`git -C ../main push origin main`.

If the merge fails, main has moved on: rebase again, test again, and
retry.

### The rebase stops on a clean tree

The `-c core.checkStat=minimal` is for the sandboxes. On their mount of
the Mac's disk a file's times lose their last digits soon after git
writes it, so a plain rebase of commits that touch the same file stops
between picks with "local changes would be overwritten", though the
tree is clean. That is not a conflict, and the rebase is only half
done:

    git update-index -q --refresh
    git -c core.checkStat=minimal rebase --continue

Before testing or landing, see that `git status` reports no rebase in
progress.

## Cleaning up

Once the bead's work has all landed and the bead is closed, switch back
to the worktree's own branch, bring it up to main (git will not delete
the branch you are on), and delete the bead's branch:

    git switch <worktree>
    git merge --ff-only main
    git branch -d fg-xxx                    # refuses an unlanded branch

In a sandbox `git branch -d` prints `error: could not write config file
.../.bare/config: Device or resource busy` and a warning, then `Deleted
branch`: the config is mounted read-only there, the branch is gone, and
nothing needs fixing.

Then check that nothing of yours is left:

    git status --short; git stash list
    bd list --status in_progress --assignee <worktree>

## Stopping early

A bead left unfinished stays on its branch, where the next agent can
find it: commit what you have on its branch (it need not land), note
what is done and what is left
with `bd update fg-xxx --append-notes`, and `bd unclaim fg-xxx --actor
<worktree>` if you are giving it up. Keep the branch. Whoever takes it
next resumes with `git switch fg-xxx` in their own worktree.

## An example landing

The ids and hashes are made up. The bead was fg-q7d, "hint shows the
cube decision's equities", and the work is committed.

    $ bd create --title "hint --json has no cube equities" --type bug \
        --priority 3 --labels effort:low --description "Plain hint
        prints the no-double, double/take and double/pass equities
        (cube_line in src/main.c); hint --json should carry the same
        three numbers. Done: they are in the JSON, with a check in
        test/smoke.sh."
    ✓ Created issue: fg-r2k — hint --json has no cube equities
    $ bd dep add fg-r2k fg-q7d
    $ make test
    ...
    sky-api ok
    $ git -c core.checkStat=minimal rebase main
    Successfully rebased and updated refs/heads/fg-q7d.
    $ make test
    ...
    sky-api ok
    $ git -C ../main merge --ff-only fg-q7d
    Updating 81c0d2a..4be19c0
    Fast-forward
     README.md      |  4 ++++
     src/main.c     | 31 +++++++++++++++++++++++--------
     test/smoke.sh  |  6 ++++++
    $ git -C ../main status -sb | head -1
    ## main...origin/main
    $ bd update fg-q7d --append-notes "Done: hint prints no-double,
        double/take and double/pass equities under the play list.
        make test passes. Landed in 4be19c0. Follow-up fg-r2k."
    $ bd close fg-q7d --reason "landed in 4be19c0" --actor land-the-plane
    $ git switch land-the-plane
    Switched to branch 'land-the-plane'
    $ git merge --ff-only main
    Updating 81c0d2a..4be19c0
    Fast-forward
    ...
    $ git branch -d fg-q7d
    Deleted branch fg-q7d (was 4be19c0).
    $ git status --short; git stash list
    $ bd list --status in_progress --assignee land-the-plane
    No issues found.

And the report:

> **fg-q7d, "hint shows the cube decision's equities"**, is closed.
> `hint` now prints the no-double, double/take and double/pass equities
> under the play list, at the ply it is set to. `make test` passes. It
> landed on main as 4be19c0, which is pushed. Bead notes: "Done: hint
> prints no-double, double/take and double/pass equities under the play
> list. make test passes. Landed in 4be19c0. Follow-up fg-r2k."
>
> I filed fg-r2k (P3): `hint --json` has no cube equities yet. Its
> description says where the equities come from and what done looks
> like.
>
> 🟢 **Done: safe to close.**
