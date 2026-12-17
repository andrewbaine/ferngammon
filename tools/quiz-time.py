"""Times the quiz's judging: how long fern takes over each of a human's
decisions at each depth, and the wait left when a game ends.

    python3 -I tools/quiz-time.py <net> [--ply 0,1,2] [--games 10]
                                  [--decisions 0] [--think 0] [--seed 1]
                                  [--fern build/fern]

It plays whole games through fern gui as a human would: the net's best play
by hint, rolling without ever doubling and taking every double, with think
seconds before each choice. With think 0 the judge is behind from the first
choice on, so the time of a game over its decisions is the time of one, and
the last wait is the longest it could be. With --decisions, a game is
resigned after that many, for the depths at which a whole one takes hours.
Nothing but the standard library.
"""
import argparse
import json
import re
import socket
import statistics
import subprocess
import time
import urllib.request


def play(url, ply, games, limit, think, seed):
    def send(line):
        req = urllib.request.Request(url + "command", line.encode())
        with urllib.request.urlopen(req) as r:
            return json.load(r)

    def text(r):
        return "".join(f["text"] for f in r["frames"]) + r["text"]

    for line in ("set seed %d" % seed, "set quiz doubtful",
                 "set quiz ply %d" % ply):
        send(line)
    each, waits = [], []
    for _ in range(games):
        r = send("new game")
        start, spent, decisions = time.monotonic(), 0.0, 0
        while True:
            board = r["board"]
            if limit and decisions >= limit and board["phase"] != "doubled":
                line, counts = "resign backgammon", 0
            elif board.get("resign"):
                line, counts = "accept", 0
            elif board["phase"] == "rolled":
                hint = text(send("hint 2"))
                line = re.search(r"1\. Cube\w+ 0-ply +(.*?) +Eq\.", hint)[1]
                counts = "\n    2. " in hint
            elif board["phase"] == "doubled":
                line, counts = "take", 1
            else:
                line, counts = "roll", 1
            if think and counts:
                time.sleep(think)
                spent += think
            decisions += counts
            before = time.monotonic()
            r = send(line)
            if "The score (after" in text(r):
                end = time.monotonic()
                break
        each.append((end - start - spent) / decisions)
        waits.append(end - before)
    return each, waits


def main():
    p = argparse.ArgumentParser()
    p.add_argument("net")
    p.add_argument("--ply", default="0,1,2")
    p.add_argument("--games", type=int, default=10)
    p.add_argument("--decisions", type=int, default=0)
    p.add_argument("--think", type=float, default=0)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--fern", default="build/fern")
    a = p.parse_args()
    fern = subprocess.Popen([a.fern], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, text=True, bufsize=1)
    try:
        # fern buffers what it says to a pipe, so it cannot tell its port in
        # time: pick a free one here.
        with socket.socket() as s:
            s.bind(("127.0.0.1", 0))
            port = s.getsockname()[1]
        fern.stdin.write("load weights %s\ngui %d\n" % (a.net, port))
        url = "http://127.0.0.1:%d/" % port
        for _ in range(100):
            try:
                urllib.request.urlopen(url + "state").close()
                break
            except OSError:
                time.sleep(0.1)
        print("ply  games  s/decision (median, least, most)"
              "    last wait s (median, most)")
        for ply in (int(x) for x in a.ply.split(",")):
            each, waits = play(url, ply, a.games, a.decisions,
                               a.think, a.seed)
            print("%3d  %5d  %10.4f %8.4f %8.4f         %10.3f %8.3f" %
                  (ply, a.games, statistics.median(each), min(each),
                   max(each), statistics.median(waits), max(waits)),
                  flush=True)
    finally:
        fern.kill()


if __name__ == "__main__":
    main()
