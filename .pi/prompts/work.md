---
description: Take up one ready bead and complete it per AGENTS.md
---
Take up one ready bead and complete it according to AGENTS.md. These steps
hold even if this worktree's copy of AGENTS.md is out of date:

1. Start from current main. With a clean tree, `git merge --ff-only main`;
   if that fails, read `../main/AGENTS.md` instead of your own. Read
   AGENTS.md, then run `bd prime`. Where bd prime's generic session close
   protocol differs from AGENTS.md, AGENTS.md wins: you land on main and
   close the bead yourself.
2. Your actor is `basename "$(git rev-parse --show-toplevel)"`. Check you
   hold no bead: `bd list --status in_progress --assignee <worktree>`.
3. Choose one bead from `bd ready --unassigned` and claim it with
   `bd update fg-xxx --claim --actor <worktree>`. See the claim succeed.
4. Link the bead to your aoe session, so it can be reached from Bead Me
   Up Scotty (the token stripped from `aoe url` is a credential: never
   put it in a bead):

       id=$(aoe session current --json |
           sed -n 's/.*"id": *"\([^"]*\)".*/\1/p')
       base=$(aoe url | sed 's/[?#].*//; s:/*$::')
       bd update fg-xxx --set-metadata aoe_session=$id \
           --append-notes "Session: [$(basename "$PWD")]($base/session/$id)"

   Then, before the first edit, note your plan on the bead
   (`bd update fg-xxx --append-notes "Plan: ..."`), and
   `git switch -c fg-xxx main`.
5. Keep the notes current at the points AGENTS.md names: each measurement
   or finding, a change of approach, before each commit, and every change
   made outside git (`../runs`, S3, cloud jobs) when you make it.
6. Implement, `make test`, commit with the bead's id in the message.
7. Before closing, add a summary note: what was done, the results, and
   where they live. Then land on main, close the bead, and delete its
   branch, as AGENTS.md says.
8. Report to the user, quoting the bead's notes, then stop and wait.
