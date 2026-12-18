---
description: "Land the plane: finish or hand off the current bead per AGENTS.md"
argument-hint: "[anything to note, e.g. why you are stopping early]"
disable-model-invocation: true
---
Land the plane now, as AGENTS.md's "Land the plane" says, whatever you were
doing. These steps hold even if this worktree's copy of AGENTS.md is out of
date; where `bd prime`'s close protocol differs, they win.

The user's notes for this landing (blank means none): $ARGUMENTS

Your actor is `basename "$(git rev-parse --show-toplevel)"`. Find your bead
with `bd list --status in_progress --assignee <worktree>`. If the bead's
work is done, land it on main. If not, stop early: do not rush to finish
it. With no bead claimed, only steps 1 and 9 apply.

1. **File what is left.** Every follow-up, bug or idea becomes a bead,
   linked with `bd dep add` if it bears on yours. Put what you know in
   it: why it matters, what done looks like and where to start; a
   priority you would defend; `effort:low`, `effort:medium` or
   `effort:high`; and `s3` if its work reads S3 from the session. If
   your work changes how much an existing bead matters, say so on it
   and change its priority.
2. **Run the gates.** `make test`, plus `make asan` or `make tsan` where
   AGENTS.md's "Build and test" asks for them, with no new warnings. Never
   land a failure: fix it, or stop early and say why. A docs-only branch,
   as AGENTS.md defines it, runs no tests here or in step 4.
3. **Commit.** Everything goes on the bead's branch, with the bead's id in
   each message and a note on the bead for each commit. `git status` is
   clean.
4. **Land** (done work only). `git -c core.checkStat=minimal rebase main`,
   `make test`, then `git -C ../main merge --ff-only fg-xxx`, rebasing
   again if main has moved. Check that `git -C ../main status -sb` shows
   main level with origin/main. If not, `git -C ../main push origin main`.
5. **Record what git does not hold.** Runs in `../runs`, S3 files and
   cloud jobs go in the bead's notes. A job still running needs a collect
   bead.
6. **Write the closing note**: what was done, the results with their
   numbers and errors, where they live, and the commits on main. If you
   stopped early, write instead what is done and what is left.
7. **Close the bead** (done work only):
   `bd close fg-xxx --reason "landed in <commit>" --actor <worktree>`.
   If you stopped early, never close it. Keep the branch, and run
   `bd unclaim fg-xxx --actor <worktree>` if you are giving it up.
8. **Clean up.** `git switch <worktree>`, `git merge --ff-only main`, then
   `git branch -d fg-xxx` (never forced; skip this if you stopped early).
   Leave no stash of yours, no stray files and no unrecorded processes.
   `bd list --status in_progress --assignee <worktree>` shows nothing, or
   only a bead you stopped early and kept.
9. **Report.** Give the bead's id and title, what was done, the test
   results, the commits landed, any concerns, and the beads you filed
   and priorities you changed, quoting the bead's notes. Say whether the
   bead is unfinished; if so, its notes say what is left, and whoever
   takes it next resumes with `git switch fg-xxx`. Recommend no bead to
   take next and write no prompt for one: each session chooses its own
   when it starts. End with exactly one of these lines, nothing after:
   - 🟢 **Done: safe to close.** Only if steps 1 to 8 are done and you
     need nothing from the user.
   - 🔴 **Needs you:** what you need, why, and what you will do with it.

   Then stop and wait. Do not take another bead.
