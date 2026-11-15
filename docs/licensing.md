# Licensing: open question

ferngammon has no license file. This note records what a choice has to
take into account. Nothing has been decided.

## Code derived from gnubg

`calculate_half_inputs` in `src/tpd.c` is speedy's port of
`CalculateHalfInputs` from gnubg 1.08.003 `eval.c`. It is kept line for
line, and its escape tables come from gnubg's `ComputeTable0` and
`ComputeTable1`. GNU Backgammon is licensed under the GNU GPL, version 3
or later.

If that function is a derivative work of gnubg, which a line-for-line port
very likely is, then:

- Distributing fern, as source or binary, must be under GPL-3.0-or-later,
  with its notices and the source made available.
- Private use, and training runs that are never distributed, carry no
  distribution obligation.
- Nets trained by fern and benchmark files it writes are outputs, not the
  program. The GPL generally does not reach them, but this is not legal
  advice.

speedy's own license should also be checked, since the code came by way of
speedy.

## Options

1. Adopt GPL-3.0-or-later for the whole project. Add a `LICENSE` file and
   credit gnubg and speedy in `src/tpd.c` and the README.
2. Keep a permissive license for the rest. Then reimplement the
   tesauro+derived features clean-room from a written spec, not from
   gnubg's code. The gnubg goldens in `test_tpd` can still check the
   result.
3. Stay unlicensed and undistributed. That is the status quo, and it means
   others have no right to use the code.

Speedy's goldens in `test/data/` are also third-party files. Their terms
follow speedy's license.
