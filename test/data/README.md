# Test data

## successors-golden.10-games.jsonl.gz

Every position and roll of 10 recorded games, 18,963 in all, with the legal
successors of each and the move that reaches it (429,226 moves). Copied from
the sibling project speedy, `tests/successors-golden.10-games.jsonl.gz`,
added there in b05cdee and unchanged as of cb16aa1. `test/successors.c`
checks it, and `make test` runs that check.

One JSON object per line:

    {"version":2,"game":G,"position":P,"board":[32 ints],"dice":[d1,d2],
     "successors":[{"move":"...","board":[32 ints]}, ...]}

A board is speedy's 32 cells, absolute rather than relative to the mover:
`[1]` is +1 when player 1 is on move and -1 for player 2, `[2]` player 1's
borne-off count, `[3]` player 2's bar (negative), `[4..27]` points 1 to 24 of
player 1 (player 1 positive, player 2 negative), `[28]` player 1's bar,
`[29]` player 2's borne-off count (negative). Cells 0, 30 and 31 are
speedy's metadata and are ignored. The games are cubeless.

A move gives one hop per die, never marks hits, and is empty for a pass. One
entry per move, so a board reached by two moves appears twice. A board is
compared as a set, and each move must name the play that reaches its board.

## game-seed7.plays

X's plays, one per line, for the whole game that `set seed 7` and
`new game` deal, with O moving at random. `test/smoke.sh` feeds it to `fern`
and expects X to win 1 point. Each play is the first that `moves` lists for
X's roll, so the file changes if the dice, O's choices or the order of plays
change.
