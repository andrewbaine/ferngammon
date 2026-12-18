---
name: work
description: Take up one ready bead and complete it per AGENTS.md. Run only when the user invokes $work.
---
This is the agents' `/work` for Codex, which has no repository prompts.
Its text lives in one place, for Pi and Claude Code too: read
`.pi/prompts/work.md` at the top of this repository, skip its front
matter, and follow it as the user's request. Wherever it says
`$ARGUMENTS`, put the rest of the user's message after `$work`: a bead
id, or guidance on which beads to take, or nothing.
