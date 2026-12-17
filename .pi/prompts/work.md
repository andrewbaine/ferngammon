---
description: Take up one ready bead and complete it per AGENTS.md
argument-hint: "[bead id, or guidance on which beads to take]"
disable-model-invocation: true
---
Take up one ready bead and complete it according to AGENTS.md. These steps
hold even if this worktree's copy of AGENTS.md is out of date.

The user's guidance on which bead to take (blank means none, so any ready
bead): $ARGUMENTS

1. Start from current main. With a clean tree, `git merge --ff-only main`;
   if that fails, read `../main/AGENTS.md` instead of your own. Read
   AGENTS.md, then run `bd prime`. Where bd prime's generic session close
   protocol differs from AGENTS.md, AGENTS.md wins: you land on main and
   close the bead yourself.
2. Your actor is `basename "$(git rev-parse --show-toplevel)"`. Check you
   hold no bead: `bd list --status in_progress --assignee <worktree>`.
3. Choose one bead and claim it with
   `bd update fg-xxx --claim --actor <worktree>`. See the claim succeed.
   Follow the guidance above:
   - If it names a bead, take that one, ready or not; if it is missing,
     closed or held by someone else, stop and tell the user.
   - If it describes kinds of bead (a type, label, priority, epic, area,
     or difficulty such as "easy bug fixes" or "hard problems"), narrow
     `bd ready --unassigned` with what bd can filter (`-t`, `-l`,
     `--label-any`, `-p`, `--parent`), then read the candidates with
     `bd show` and judge the rest, difficulty included, from their
     descriptions and notes. Prefer the highest priority among those
     that fit.
   - If nothing fits, stop and tell the user what you looked at. Do not
     take a bead outside the guidance, and do not create one to fit it.
   - With no guidance, choose any bead from `bd ready --unassigned`.

   Say in your plan note (step 4) which guidance you were given and why
   this bead fits it.
4. Link the bead to your aoe session, so it can be reached from Bead Me
   Up Scotty (the token stripped from `aoe url` is a credential: never
   put it in a bead; in a sandbox the id and base come from
   `AOE_INSTANCE_ID` and `AOE_DASHBOARD_BASE`, as AGENTS.md says):

       id=$AOE_INSTANCE_ID
       [ -n "$id" ] || id=$(aoe session current --json |
           sed -n 's/.*"id": *"\([^"]*\)".*/\1/p')
       base=${AOE_DASHBOARD_BASE:-$(aoe url)}
       base=$(printf '%s\n' "$base" | sed 's/[?#].*//; s:/*$::')
       [ -n "$id" ] && [ -n "$base" ] &&
       bd update fg-xxx --set-metadata aoe_session=$id \
           --append-notes "Session: [$(basename "$PWD")]($base/session/$id)"

   Then, before the first edit, note your plan on the bead
   (`bd update fg-xxx --append-notes "Plan: ..."`), and
   `git switch -c fg-xxx main`.
5. Keep the notes current at the points AGENTS.md names: each measurement
   or finding, a change of approach, before each commit, and every change
   made outside git (`../runs`, S3, cloud jobs) when you make it.
6. Implement, `make test` (not for a docs-only change, as AGENTS.md
   defines it), commit with the bead's id in the message.
7. Before closing, add a summary note: what was done, the results, and
   where they live. Then land on main, close the bead, and delete its
   branch, as AGENTS.md says.
8. Report to the user, quoting the bead's notes, then stop and wait.
