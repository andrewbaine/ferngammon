# Licensing: open question

ferngammon has no license file. This note records what a choice has to
take into account. Nothing has been decided.

## Code derived from gnubg: removed

fern's only code derived from GNU Backgammon (GPL-3.0-or-later) was in
the retired tesauro+derived encoding. `calculate_half_inputs` was speedy's
line-for-line port of `CalculateHalfInputs` from gnubg 1.08.003 `eval.c`,
and its escape tables came from gnubg's `ComputeTable0` and
`ComputeTable1`. The encoding was removed in November 2026, and with it
that code and its gnubg-computed test values. Nothing left in the source
is derived from gnubg's code, as far as this review found.

Bringing tesauro+derived back by porting gnubg's code would bring back the
GPL question: distributing fern would then likely have to be under
GPL-3.0-or-later. A clean-room implementation from a written description
of the features would not. Note that gnubg's value tables are part of what
was ported.

## What remains to check

- **speedy.** `src/encode.c` ports speedy's `TesauroEncoder`, and
  `test/data/successors-golden.10-games.jsonl.gz` is copied from speedy.
  Their terms follow speedy's license.
- **gnubg behaviour.** The game at the prompt copies gnubg's commands,
  messages and board text, and position IDs use gnubg's format. Matching an
  interface and a file format is generally not copying code, but this is
  not legal advice.

- **Reference engines in `match`.** `src/gnubg.c` runs the gnubg
  program and talks to it over its documented external player socket; it
  copies none of gnubg's code and links nothing of it, which is the usual
  line between using a GPL program and being derived from it.
  `src/puretd.c` reimplements PureTD's encoding and 0-ply decisions from
  its MIT-licensed source; MIT asks that its copyright notice go with
  copies of substantial portions, so keep the attribution if this is
  ever distributed. `src/pubeval.c` holds Tesauro's pubeval weights,
  posted to rec.games.backgammon in 1993 "as a public service" with no
  license; they are widely redistributed, but that is not a grant.

## Options

1. Choose a license for the project (permissive or GPL) and add a
   `LICENSE` file, once speedy's terms are known.
2. Stay unlicensed and undistributed, as now. Others then have no right to
   use the code.
