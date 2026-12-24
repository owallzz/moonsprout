#!/usr/bin/env python3
"""vs_match_test.py - what happens in and after a 2-Player Battle, in the game, headless.

    python3 tools/net/vs_match_test.py DISC_IMAGE [--exe build-pc/mppm] [--server MPPM_SERVER] [--out DIR]

Checks:
  fights    red and blue Pikmin put side by side fight until one dies (MPPM_VS_FIGHT_TEST): almost every
            fight that ends has killed someone, and one team is worn down within a minute;
  repeat    a --vs-stage run still starts the same match again, as the recorded logs expect;
  2v2       after an online match of 2 against 2, player 1 picks another stage too;
  battle, challenge  (need --server, the lobby server: `cargo build --release` in server/) two games
            on this computer play online matches that end after a few seconds (MPPM_VS_END_TEST). After
            each one the select screen comes up and player 1 picks another stage or course. Both games
            stay the same, and the recording plays back with the same checksums;
  heave     a Heave match for 4 captains: the marble goes to the team with more Pikmin on it, turns around
            when the other team gets more, and the time limit ends a match;
  heave-online  (needs --server) an online Heave match that Blue wins by two rounds. Both games stay
             the same, and the recording plays back with the same checksums;
  bounty    a Bounty Swap match for 4 captains: an enemy carried home attacks the other team, and at the
            time limit the team with more Pikmin wins;
  bounty-online  (needs --server) the same between two games, which stay the same, and the recording;
  quit      (needs --server) player 1 quits on that screen instead, and both games leave.

The parts run at the same time and take about two minutes.

Runs have their own data folder inside --out and no sound, and on Windows a hidden desktop. Elsewhere,
run it under Xvfb. Python 3 standard library only. Exits 1 when a check fails.
"""

import argparse
import concurrent.futures
import glob
import importlib.util
import os
import re
import subprocess
import sys
import tempfile
import time

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FIGHT_TICKS = 2400
END_TICKS = "120"


def arenas_test():
    """The runner of tools/mods/arenas_game_test.py: one game per call, its log and its checksums."""
    spec = importlib.util.spec_from_file_location("arenas_game_test",
                                                  os.path.join(REPO, "tools", "mods", "arenas_game_test.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.Test


def fights(test):
    text, code = test.game("fights", "off", ["--vs-stage", "0", "--seed", "7", "--headless-ticks", "--exit-after-ticks",
                                             str(FIGHT_TICKS)],
                           extra={"MPPM_VS_FIGHT_TEST": "1", "MPPM_VS_HANDICAP": "10"})
    over = [(int(t), int(k)) for t, k in re.findall(r"mppm: fight: over ticks=(\d+) killed=(\d+)", text)]
    counts = [tuple(map(int, m)) for m in re.findall(r"mppm: fight: t=(\d+) red=(\d+) blue=(\d+)", text)]
    if code != 0 or not counts:
        return "exit %s, %d counts" % (code, len(counts))
    lengths = sorted(t for t, killed in over if killed)
    start, minute = counts[0], [c for c in counts if c[0] <= 1800][-1]
    print("      %d fights ended, %d with a death, median %s ticks; red %d -> %d, blue %d -> %d in a minute" % (
        len(over), len(lengths), lengths[len(lengths) // 2] if lengths else "-", start[1], minute[1], start[2], minute[2]))
    if len(lengths) < 0.8 * max(1, len(over)):
        return "%d of %d fights ended without a death" % (len(over) - len(lengths), len(over))
    if min(minute[1:]) > min(start[1:]) // 2:
        return "both teams still have most of their Pikmin after a minute"
    return ""


def repeat(test):
    text, code = test.game("repeat", "off", ["--vs-stage", "0", "--seed", "7", "--headless-ticks", "--exit-after-ticks", "3000"],
                           extra={"MPPM_VS_END_TEST": "150",
                                  "MPPM_TEST_PAD": ";".join("%.1f:b:150" % (5 + i) for i in range(100))})
    stages = re.findall(r"match on stage (\d+) ended", text)
    if code != 0 or len(stages) < 2 or set(stages) != {"0"}:
        return "exit %s, matches ended on stages %s" % (code, stages)
    return ""


def presses(cycle):
    """The inputs of `cycle` over and over, from the time the game reaches the lobby. "b" is the game's A,
    held longer because that hurries the Challenge result along."""
    steps = [(12 + 0.8 * i, cycle[i % len(cycle)]) for i in range(200)]
    return ";".join("%.1f:%s:%d" % (at, name, 600 if name == "b" else 150) for at, name in steps)


def pair(test, name, mode, stage, pad, extra, ticks, end=END_TICKS):
    """A host with a controller and a client without one. Returns [(log, exit code), (log, exit code)]."""
    code_file = test.path(name + ".code")
    if os.path.exists(code_file):
        os.remove(code_file)
    flags = ["--server", "http://127.0.0.1:%d" % test.args.port, "--net-bind", "127.0.0.1", "--ready", "--exit-after-ticks",
             str(ticks), "--cvar", "game.idleDemo=false"]
    if end:
        extra = dict(extra, MPPM_VS_END_TEST=end)
    with concurrent.futures.ThreadPoolExecutor(1) as pool:
        host = pool.submit(test.game, name + "-host", "off", flags + [
            "--host", "--slot", "0", "--expect", "2", "--code-file", code_file, "--mode", mode, "--stage", str(stage)], 170,
            dict(extra, MPPM_TEST_PAD=presses(pad)))
        while not host.done() and not (os.path.exists(code_file) and os.path.getsize(code_file)):
            time.sleep(0.25)
        if host.done():
            return [host.result(), ("", None)]
        time.sleep(0.25)
        with open(code_file) as f:
            code = f.read().strip()
        client = test.game(name + "-client", "off", flags + ["--join", code, "--slot", "1"], 170, extra)
        return [host.result(), client]


def select(test, mode, stage, pad, ticks):
    """Matches on more than one stage, the same ones in both games, then the recording."""
    runs = pair(test, mode, mode, stage, pad, {}, ticks)
    stages = [re.findall(r"match on stage (\d+) ended", text) for text, _ in runs]
    print("      %s: matches ended on stages %s" % (mode, ", ".join(stages[0])))
    if any(code != 0 for _, code in runs):
        return "exit %s" % [code for _, code in runs]
    if stages[0] != stages[1] or len(set(stages[0])) < 2:
        return "stages %s" % stages
    if any("select screen between matches" not in text for text, _ in runs):
        return "the select screen did not come up"
    host_log, client_log = test.samples(mode + "-host"), test.samples(mode + "-client")
    if len(host_log) < ticks // 30 or host_log != client_log:
        return "the two games differ"
    # The end-of-match test must be on here too: it changes the match.
    return replay(test, mode, {"MPPM_VS_END_TEST": END_TICKS})


def replay(test, name, extra):
    """The host's recording, played back against its checksums."""
    logs = glob.glob(os.path.join(test.path(name + "-host-data"), "**", "net", "sessions", "*.mpnl"), recursive=True)
    if not logs:
        return "no recording"
    _, code = test.game(name + "-replay", "off", ["--replay", logs[0], "--headless-ticks", "--checksum-verify",
                                                  test.path(name + "-host.cksum")], extra=extra)
    return "" if code == 0 else "the recording plays back differently (exit %s)" % code


def heave(test):
    """Red alone, then both with Blue ahead; the clock is short, so the match ends on distance or rounds."""
    flags = ["--vs-stage", "0", "--vs-rules", "heave", "--vs-players", "4", "--seed", "7", "--headless-ticks",
             "--exit-after-ticks"]
    text, code = test.game("heave", "off", flags + ["2400"], extra={"MPPM_HEAVE_TEST": "4:0+0:10", "MPPM_HEAVE_TICKS": "1500"})
    tugs = [float(t) for t in re.findall(r"heave test: t=\d+ .* tug=(\S+)", text)]
    wins = re.findall(r"mppm: heave: (\w+) wins \((\w+)", text)
    print("      heave: tug %s, wins %s" % (" ".join("%.2f" % t for t in tugs[:8]), wins))
    if code != 0 or len(tugs) < 4:
        return "exit %s, %d positions" % (code, len(tugs))
    if max(tugs[:3]) < 0.01 or min(tugs) > -0.1:
        return "the marble did not go to the heavier team"
    return "" if wins and wins[0][0] == "blue" else "the time limit did not end the match"


def heave_online(test):
    """Blue wins two rounds on the smallest map, then the match."""
    extra = {"MPPM_HEAVE_TEST": "0:10;0:10"}
    runs = pair(test, "heave", "heave", 1, ["dpup"], extra, 3000, None)
    rounds = [re.findall(r"heave: next round, (\d-\d)", text) for text, _ in runs]
    print("      heave: rounds %s" % ", ".join(rounds[0]))
    if any(code != 0 for _, code in runs):
        return "exit %s" % [code for _, code in runs]
    if rounds[0] != rounds[1] or rounds[0][:1] != ["0-1"]:
        return "rounds %s" % rounds
    if any("select screen between matches" not in text for text, _ in runs):
        return "the match did not end"
    if test.samples("heave-host") != test.samples("heave-client"):
        return "the two games differ"
    return replay(test, "heave", extra)


def bounty_result(text):
    delivered = re.findall(r"mppm: bounty: (red|blue) delivered (\w+)", text)
    hatched = re.findall(r"mppm: bounty: [\w -]+ at (red|blue)", text)
    wins = re.findall(r"mppm: bounty: (\w+) wins, pikmin (\d+)-(\d+)", text)
    print("      bounty: %s; hatched at %s; %s" % (", ".join(" ".join(d) for d in delivered), " ".join(hatched), wins))
    if not delivered or not hatched:
        return "nothing was sent"
    if any(team == target for (team, _), target in zip(delivered, hatched)):
        return "an enemy went to the team that sent it"
    if not wins or (int(wins[0][1]) > int(wins[0][2])) != (wins[0][0] == "red"):
        return "the time limit did not end the match for the team with more Pikmin"
    return ""


BOUNTY = {"MPPM_BOUNTY_TEST": "BB-", "MPPM_BOUNTY_TICKS": "1500"}


def bounty(test):
    text, code = test.game("bounty", "off", ["--vs-stage", "1", "--vs-rules", "bounty", "--vs-players", "4", "--seed", "5",
                                             "--headless-ticks", "--exit-after-ticks", "2400"], extra=BOUNTY)
    return bounty_result(text) if code == 0 else "exit %s" % code


def bounty_online(test):
    runs = pair(test, "bounty", "bounty", 1, ["dpup"], BOUNTY, 2400, None)
    if any(code != 0 for _, code in runs):
        return "exit %s" % [code for _, code in runs]
    if test.samples("bounty-host") != test.samples("bounty-client"):
        return "the two games differ"
    return bounty_result(runs[0][0]) or replay(test, "bounty", BOUNTY)


def four_players(test):
    """2 against 2, with the three other players simulated inside one game."""
    text, code = test.game("2v2", "off", ["--net-test-bots", "3", "--mode", "2v2", "--stage", "2", "--exit-after-ticks",
                                          "1800", "--cvar", "game.idleDemo=false"], 170,
                           {"MPPM_VS_END_TEST": END_TICKS, "MPPM_TEST_PAD": presses(["dpdown", "dpdown", "dpdown", "b"])})
    stages = re.findall(r"match on stage (\d+) ended", text)
    print("      2v2: matches ended on stages %s" % ", ".join(stages))
    return "" if code == 0 and len(set(stages)) >= 2 else "exit %s, stages %s" % (code, stages)


def leave(test):
    """Player 1 presses B on the select screen and says yes: both games leave by themselves."""
    # The screen may open between B and A, and A then starts another match: the long gap after A makes
    # that the exception, and there is time for several tries. The run ends as soon as one works.
    pad = ["a", "dpleft", "b"] + ["leftshoulder"] * 4
    runs = pair(test, "quit", "battle", 2, pad, {"MPPM_NET_TEST_MENU_QUIT": "1"}, 2700)
    for text, code in runs:
        if code != 0 or "quit between matches" not in text:
            return "exit %s, quit %s" % (code, "quit between matches" in text)
    return ""


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("disc")
    ap.add_argument("--exe", default=os.path.join(REPO, "build-pc", "mppm" + (".exe" if sys.platform == "win32" else "")))
    ap.add_argument("--server")
    ap.add_argument("--port", type=int, default=47231, help="port of the lobby server")
    ap.add_argument("--out", default=os.path.join(tempfile.gettempdir(), "mppm-vs-match-test"))
    ap.add_argument("--only", choices=["fights", "repeat", "2v2", "battle", "challenge", "quit", "heave", "heave-online", "bounty",
                                       "bounty-online"], help="run one part")
    args = ap.parse_args()
    args.exe, args.out = os.path.abspath(args.exe), os.path.abspath(args.out)
    os.makedirs(args.out, exist_ok=True)
    test = arenas_test()(args)
    parts = {"fights": lambda: fights(test), "repeat": lambda: repeat(test), "2v2": lambda: four_players(test),
             "heave": lambda: heave(test), "bounty": lambda: bounty(test)}
    online = {"battle": lambda: select(test, "battle", 2, ["dpdown", "dpdown", "dpdown", "b"], 1800),
              "challenge": lambda: select(test, "challenge", 0, ["dpright", "dpright", "b", "b"], 2700),
              "heave-online": lambda: heave_online(test),
              "bounty-online": lambda: bounty_online(test),
              "quit": lambda: leave(test)}
    server = None
    if args.server:
        parts.update(online)
        with open(test.path("server.log"), "w") as log:
            server = subprocess.Popen([args.server, "--bind", "127.0.0.1:%d" % args.port, "--limits-scale", "20"], stdout=log,
                                      stderr=subprocess.STDOUT, creationflags=0x08000000 if sys.platform == "win32" else 0)
        time.sleep(1)
    else:
        print("SKIP  %s: no --server" % ", ".join(online))
    try:
        with concurrent.futures.ThreadPoolExecutor(len(parts)) as pool:
            jobs = [pool.submit(lambda n, f: test.result(n, f()), name, part) for name, part in parts.items()
                    if args.only in (None, name)]
            for job in jobs:
                job.result()
    finally:
        if server is not None:
            server.terminate()
            server.wait()
    print("%d failed" % test.failed)
    return 1 if test.failed else 0


if __name__ == "__main__":
    sys.exit(main())
