---
description: Take up one ready bead and complete it per AGENTS.md
argument-hint: "[bead id, or guidance on which beads to take]"
disable-model-invocation: true
---
Take up one ready bead and complete it according to AGENTS.md. These steps
hold even if this worktree's copy of AGENTS.md is out of date.

The user's guidance on which bead to take (blank means none, so any ready
bead that suits your session, as step 4 says): $ARGUMENTS

1. Start from current main. With a clean tree, `git merge --ff-only main`;
   if that fails, read `../main/AGENTS.md` instead of your own. Read
   AGENTS.md, then run `bd prime`. Where bd prime's generic session close
   protocol differs from AGENTS.md, AGENTS.md wins: you land on main and
   close the bead yourself.
2. Your actor is `basename "$(git rev-parse --show-toplevel)"`. Check you
   hold no bead: `bd list --status in_progress --assignee <worktree>`.
3. Know your session before choosing. These decide which beads you may
   take, whatever the guidance below says:
   - **Effort.** Run `echo "$CLAUDE_EFFORT"`. Your level is what it
     prints, unless the guidance names one ("effort high"), which wins;
     take `xhigh` and `max` as `high`, and nothing at all as `medium`.
   - **S3.** Run `aws s3 ls s3://fern-runs/ >/dev/null 2>&1 && echo s3`.
     If it prints `s3`, your session can read S3.

   Beads carry `effort:low`, `effort:medium` or `effort:high`, and `s3`
   if the work reads S3 from the session.
4. Choose one bead and claim it with
   `bd update fg-xxx --claim --actor <worktree>`. See the claim succeed;
   if it fails because another agent claimed it first, take your next
   choice, without waiting or asking. Follow the guidance above:
   - If it names a bead, take that one, ready or not, whatever its
     labels; if it is missing, closed or held by someone else, stop and
     tell the user. If its effort label is above your level, or it needs
     S3 you lack, say so in your plan note.
   - Otherwise, choose as AGENTS.md's "Choosing a bead" says. If you can
     read S3, take a ready `s3` bead first if there is one
     (`bd ready --unassigned --label s3`); if you cannot, never take
     one (`--exclude-label s3`). Choose at your effort level
     (`--label effort:<level>`), else one level down, never up. A filter
     hides beads with no effort label, so read the whole
     `bd ready --unassigned --json` too, and judge and label those.
     Pass over epics.
   - If the guidance describes kinds of bead (a type, label, priority,
     epic or area), narrow further with what bd can filter (`-t`, `-l`,
     `--label-any`, `-p`, `--parent`), then read the candidates with
     `bd show` and judge the rest from their descriptions and notes.
   - Among those that fit, prefer the highest priority, then as
     "Choosing a bead" ranks them.
   - If nothing fits, stop and tell the user what you looked at, your
     effort and S3 access, and any ready beads above your level. Do not
     take a bead outside the guidance or your level, and do not create
     one to fit it.

   Say in your plan note (step 5) your effort and S3 access, which
   guidance you were given, and why this bead fits.
5. Link the bead to your aoe session, so it can be reached from Bead Me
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
