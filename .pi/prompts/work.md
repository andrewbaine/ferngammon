---
description: Take up one ready bead and complete it per AGENTS.md
argument-hint: "[bead id, or guidance on which beads to take]"
disable-model-invocation: true
---
Take up one ready bead and complete it according to AGENTS.md. These steps
hold even if this worktree's copy of AGENTS.md is out of date.

The user's guidance on which bead to take (blank means none, so any ready
bead that suits your session): $ARGUMENTS

1. Start from current main. With a clean tree, `git merge --ff-only main`;
   if that fails, read `../main/AGENTS.md` instead of your own. Read
   AGENTS.md, then run `bd prime`. Where bd prime's generic session close
   protocol differs from AGENTS.md, AGENTS.md wins: you land on main and
   close the bead yourself.
2. Your actor is `basename "$(git rev-parse --show-toplevel)"`. Check you
   hold no bead: `bd list --status in_progress --assignee <worktree>`.
3. Know your session: its thinking effort (Claude Code's
   `$CLAUDE_EFFORT`; in Codex or Pi, what it was started with, as
   `docs/agents/beads.md` ("Choosing a bead") says how to tell; an
   effort named in the guidance wins) and whether it can read S3
   (`aws s3 ls s3://fern-runs/`).
4. Choose one bead and claim it with
   `bd update fg-xxx --claim --actor <worktree>`. See the claim succeed;
   if it fails because another agent claimed it first, take your next
   choice, without waiting or asking. Follow the guidance above:
   - If it names a bead, take that one, ready or not; if it is missing,
     closed or held by someone else, stop and tell the user. If it looks
     beyond your effort or needs S3 you lack, say so in your plan note.
   - Otherwise choose from `bd ready --unassigned`, as
     `docs/agents/beads.md` ("Choosing a bead") says: a bead your
     session suits, judged from its `effort:` and `s3` labels, its
     description and notes, and its priority, within whatever kinds
     of bead the guidance describes (narrow with `-t`, `-l`,
     `--label-any`, `-p`, `--parent`).
   - If nothing fits, stop and tell the user what you looked at and what
     kind of session would suit it. Do not create a bead to fit.

   Say in your plan note (step 5) your effort and S3 access, the
   guidance you were given, and why this bead.
5. Link the bead to your aoe session, so it can be reached from Bead Me
   Up Scotty (the token stripped from `aoe url` is a credential: never
   put it in a bead; in a sandbox the id and base come from
   `AOE_INSTANCE_ID` and `AOE_DASHBOARD_BASE`, as `docs/agents/beads.md`
   says):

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
6. Keep the notes current at the points AGENTS.md names: each measurement
   or finding, a change of approach, before each commit, and every change
   made outside git (`../runs`, S3, cloud jobs) when you make it.
7. Implement, `make test` (not for a docs-only change, as AGENTS.md
   defines it), commit with the bead's id in the message.
8. Before closing, add a summary note: what was done, the results, and
   where they live. Then land on main, close the bead, and delete its
   branch, as AGENTS.md says.
9. Report to the user, quoting the bead's notes, and end with the light
   AGENTS.md's "Ending a message" asks for. Then stop and wait.
