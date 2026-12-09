#!/usr/bin/env python3
"""gnubg's loss on a fern benchmark, scored as fern's `score` scores a net.

    tools/gnubg/score.py <bench> <choices> [<details>]

<choices> is tools/gnubg/choose.py's output, every record's. With
<details>, the file `score <bench> <details>` writes for a net, it also
gives gnubg's loss less the net's on each kind, paired decision by
decision: negative is gnubg the better. It gives the same for the move
decisions where neither missed, which a miss's charge does not bias: the
benchmark's own net never misses, and a miss is charged the record's worst
loss, which understates it.

The scoring is src/score.c's (docs/rollouts.md, "Scoring"):

- a move loses the record's loss for gnubg's play, 0 for the best; a play
  that is not among the candidates is charged the record's worst loss and
  counted as a miss;
- double or not loses the right action's value less gnubg's, by the
  rollout's equities, a double valued as the opponent answering it rightly;
- take or drop is scored where the sampler doubled;
- each decision counts as often as sampling met it.

The errors are over whole games, from <bench>.games, as `score` gives them
with that file; without it, each record is its own unit.
"""
import math
import os
import sys

KINDS = ("move", "double", "take", "all")


def records(bench):
    with open(bench) as f:
        return [line.split() for line in f if line[:2] in ("c ", "m ")]


def gnubg_choices(path, n):
    """Record i's choice: ("m", id) or ("c", nd|dt|dp, take|drop)."""
    got = {}
    with open(path) as f:
        for line in f:
            w = line.split()
            got[int(w[0])] = tuple(w[1:4]) if w[1] == "c" else tuple(w[1:3])
    missing = [i for i in range(n) if i not in got]
    if missing:
        sys.exit("%s: no choice for %d records, the first %d"
                 % (path, len(missing), missing[0]))
    return got


def net_choices(path, n):
    """The same from a net's `score` details: <record> <kind> <choice> ..."""
    got = {}
    with open(path) as f:
        for line in f:
            w = line.split()
            i = int(w[0])
            if w[1] == "move":
                got[i] = ("m", w[2])
            elif w[1] == "double":
                got[i] = ("c", w[2], "take")
            elif w[1] == "take":
                got[i] = ("c", got[i][1], w[2])
    if len(got) != n:
        sys.exit("%s: details of %d records, the benchmark has %d"
                 % (path, len(got), n))
    return got


def losses(recs, choice):
    """Each record's [move, double, take] loss, None where not scored, and
    whether its play was a miss and its choices the best."""
    out = []
    for i, r in enumerate(recs):
        c = choice[i]
        loss, best, miss = [None] * 3, [False] * 3, False
        if r[0] == "m":
            # m <id> <cube> <dice> <weight> <legal> <best> <eq> <se>
            #   [<cand> <loss> <se>]...
            cands = [r[6]] + r[9::3]
            cand_loss = [0.0] + [float(x) for x in r[10::3]]
            if c[1] in cands:
                k = cands.index(c[1])
                loss[0], best[0] = cand_loss[k], k == 0
            else:
                loss[0], miss = max(cand_loss), True
        else:
            # c <id> <cube> <weight> <action> <nd> <nd-se> <dt> ...
            action, nd, dt = r[4], float(r[5]), float(r[7])
            offered = min(dt, 1.0)
            doubles = c[1] != "nd"
            loss[1] = max(nd, offered) - (offered if doubles else nd)
            best[1] = doubles == (offered > nd)
            if action != "nd":
                takes = c[2] == "take"
                loss[2] = max(-dt, -1.0) - (-dt if takes else -1.0)
                best[2] = takes == (dt < 1)
        out.append((loss, best, miss))
    return out


def units(bench, recs):
    """(record, unit) for each time a decision was met: games from
    <bench>.games, else each record once at its weight."""
    games = bench + ".games"
    if os.path.exists(games):
        with open(games) as f:
            return [tuple(map(int, line.split())) for line in f], True
    return [(i, i) for i in range(len(recs))], False


def cluster(pairs, n_units):
    """The ratio mean over clusters and its error, as src/score.c."""
    t, n = [0.0] * n_units, [0.0] * n_units
    for u, x, w in pairs:
        t[u] += w * x
        n[u] += w
    st, sn = sum(t), sum(n)
    if sn == 0:
        return 0.0, 0.0, 0
    m = st / sn
    sq = sum((t[u] - m * n[u]) ** 2 for u in range(n_units))
    se = math.sqrt(n_units / (n_units - 1) * sq) / sn if n_units > 1 else 0
    return m, se, sn


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit("usage: score.py <bench> <choices> [<details>]")
    bench, path = sys.argv[1], sys.argv[2]
    recs = records(bench)
    g = losses(recs, gnubg_choices(path, len(recs)))
    met, by_game = units(bench, recs)
    n_units = max(u for _, u in met) + 1
    weight = (lambda i: 1) if by_game else (lambda i: int(recs[i][3 if
              recs[i][0] == "c" else 4]))

    def kind_pairs(k, x):
        for i, u in met:
            for j in range(3):
                if (k == 3 or k == j) and g[i][0][j] is not None:
                    yield u, x(i, j), weight(i)

    for k, name in enumerate(KINDS):
        m, se, n = cluster(kind_pairs(k, lambda i, j: g[i][0][j]), n_units)
        if n == 0:
            continue
        best = sum(x * w for _, x, w in kind_pairs(
            k, lambda i, j: float(g[i][1][j])))
        miss = sum(x * w for _, x, w in kind_pairs(
            k, lambda i, j: float(j == 0 and g[i][2])))
        print("%-6s %6d decisions  loss %.4f +/- %.4f  best %5.1f%%  "
              "missed %d" % (name, n, m, se, 100 * best / n, miss))

    if len(sys.argv) == 4:
        f = losses(recs, net_choices(sys.argv[3], len(recs)))
        print("gnubg less the net, paired:")
        for k, name in enumerate(KINDS):
            m, se, n = cluster(kind_pairs(
                k, lambda i, j: g[i][0][j] - f[i][0][j]), n_units)
            if n:
                print("%-6s %+.4f +/- %.4f" % (name, m, se))

        def hits(x):
            for i, u in met:
                if g[i][0][0] is not None and not g[i][2] and not f[i][2]:
                    yield u, x(i), weight(i)

        m, se, n = cluster(hits(lambda i: g[i][0][0] - f[i][0][0]), n_units)
        mg, _, _ = cluster(hits(lambda i: g[i][0][0]), n_units)
        mf, _, _ = cluster(hits(lambda i: f[i][0][0]), n_units)
        print("move   %+.4f +/- %.4f  where neither missed, %d decisions: "
              "gnubg %.4f, the net %.4f" % (m, se, n, mg, mf))

        def charged(c):
            for i, u in met:
                if c[i][0][0] is not None:
                    yield u, c[i][0][0] if c[i][2] else 0.0, weight(i)

        cg, _, _ = cluster(charged(g), n_units)
        cf, _, _ = cluster(charged(f), n_units)
        print("misses charged, per move decision: gnubg %.4f, the net %.4f"
              % (cg, cf))


main()
