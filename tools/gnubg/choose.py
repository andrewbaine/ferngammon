# gnubg's choice on every decision of a fern benchmark (docs/rollouts.md),
# for tools/gnubg/score.py to score. It runs inside gnubg, as
# `gnubg -t -q -r -p choose.py`, which passes no arguments, so it takes them
# from the environment:
#
#   BENCH    the benchmark, fernbm 1 or 2
#   OUT      where the choices go
#   PLIES    gnubg's evaluation depth: 0, 1, 2, ...
#   SHARD    this shard, 0 to NSHARDS - 1: it takes records SHARD,
#   NSHARDS  SHARD + NSHARDS, ... so shards run side by side
#
# A line per record, counted from 0 as `score` counts them:
#
#   <record> m <position ID of the play>
#   <record> c <nd|dt|dp> <take|drop> <no double> <double, take>
#
# gnubg plays under the benchmark's rules. cubeful is a money session with
# cubeful evaluation, no Jacoby rule and no beavers. cubeless is the same
# without the cube. dmp is a 1-point match, where gammons and the cube count
# nothing. jacoby is a money session with the Jacoby rule. The cube is given
# at 1 wherever the record says it lies: a record does not hold its level,
# and gnubg's money equities per unit of the cube do not depend on it.
import gnubg
import os

bench = os.environ["BENCH"]
out = os.environ["OUT"]
plies = int(os.environ["PLIES"])
shard = int(os.environ["SHARD"])
nshards = int(os.environ["NSHARDS"])

rules = None
records = []
with open(bench) as f:
    for line in f:
        if line.startswith("net.rules"):
            rules = line.split()[1]
        if line[:2] in ("c ", "m "):
            records.append(line.split())
if rules not in ("cubeful", "cubeless", "dmp", "jacoby"):
    raise SystemExit("%s: no net.rules this knows: %s" % (bench, rules))

cubeful = rules in ("cubeful", "jacoby")
gnubg.command("set jacoby %s" % ("on" if rules == "jacoby" else "off"))
gnubg.command("set beavers off")
context = gnubg.evalcontext(1 if cubeful else 0, plies, 1, 1, 0.0)


def cube_info(cube):
    """The cube of a record's cube field, with the mover, gnubg's player 1,
    on roll."""
    if rules == "dmp":
        return gnubg.cubeinfo(1, -1, 1, 1, (0, 0), 1, 0)
    owner = {"c": -1, "m": 1, "o": 0}[cube]
    return gnubg.cubeinfo(1, owner, 1, 0, (0, 0), 0, 0)


def after(board, move):
    """The board after the mover plays move, from the side of the opponent,
    who is then on roll: the board a candidate's position ID describes."""
    opp, me = [list(side) for side in board]
    move = tuple(move) + (0,) * (8 - len(move))
    for k in range(0, 8, 2):
        src, dst = move[k], move[k + 1]
        if src == 0 and dst == 0:
            continue
        me[src - 1] -= 1
        if dst > 0:
            me[dst - 1] += 1
            hit = 24 - dst  # the same point, from the opponent's side
            if opp[hit] == 1:
                opp[hit] = 0
                opp[24] += 1
    return (me, opp)


with open(out, "w") as w:
    for i, r in enumerate(records):
        if i % nshards != shard:
            continue
        board = gnubg.positionfromid(r[1])
        cube = cube_info(r[2])
        if r[0] == "m":
            dice = (int(r[3][0]), int(r[3][1]))
            move = gnubg.findbestmove(board, cube, context, dice)
            w.write("%d m %s\n" % (i, gnubg.positionid(after(board, move))))
        else:
            e = gnubg.cfevaluate(board, cube, context)
            nd, dt = e[1], e[2]
            takes = dt < 1
            action = ("dt" if takes else "dp") if min(dt, 1.0) > nd else "nd"
            w.write("%d c %s %s %.6f %.6f\n"
                    % (i, action, "take" if takes else "drop", nd, dt))
