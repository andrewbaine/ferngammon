---
name: ltp
description: Land the plane, finishing or handing off the current bead per AGENTS.md. Run only when the user invokes $ltp.
---
This is the agents' `/ltp` for Codex, which has no repository prompts.
Its text lives in one place, for Pi and Claude Code too: read
`.pi/prompts/ltp.md` at the top of this repository, skip its front
matter, and follow it as the user's request. Wherever it says
`$ARGUMENTS`, put the rest of the user's message after `$ltp`: anything
to note for the landing, or nothing.
