#!/usr/bin/env python3
"""coop_online_test.py - co-op story online, two games on this computer, headless.

    python3 tools/net/coop_online_test.py DISC_IMAGE --server MPPM_SERVER [--exe build-pc/mppm] [--out DIR]

(MPPM_SERVER: the lobby server, `cargo build --release` in server/.)

Checks:
  days      a new file is started at the file select, then three days are played, each saved in the evening.
            Both games keep the same checksums, and the host's save is the one the session ended with;
  existing  (after days) the host goes on from that save, and player 2 has another save of their own: the
            host's save moves on, with a backup of the old one, and player 2's stays as it was;
  cave      both captains go through every floor of a cave;
  sunset    the day ends with the split screen up;
  leave     player 2 leaves: the host plays on, on the whole screen.

A session runs at normal speed: about six minutes in all. Runs have their own data folder inside --out and
no sound, and on Windows a hidden desktop. Elsewhere, run it under Xvfb. Python 3 standard library only.
Exits 1 when a check fails.
"""

import argparse
import concurrent.futures
import glob
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SAVE = os.path.join("USA", "Card A", "01-GPVE-Pikmin2_SaveData.gci")


def arenas_test():
    """The runner of tools/mods/arenas_game_test.py: one game per call, its log and its checksums."""
    spec = importlib.util.spec_from_file_location("arenas_game_test",
                                                  os.path.join(REPO, "tools", "mods", "arenas_game_test.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.Test


def read(path):
    try:
        with open(path, "rb") as f:
            return f.read()
    except OSError:
        return None


def pair(test, name, target, extra=None, client_extra=None, saves=(None, None), timeout=170):
    """Runs a host and a client through the story test `target`.
    Returns (host's log, error or "", the two data folders)."""
    code_file = test.path(name + ".code")
    if os.path.exists(code_file):
        os.remove(code_file)
    data = [test.path(name + "-" + who + "-files") for who in ("host", "client")]
    for folder, save in zip(data, saves):
        shutil.rmtree(folder, ignore_errors=True)
        os.makedirs(os.path.dirname(os.path.join(folder, SAVE)))
        if save is not None:
            with open(os.path.join(folder, SAVE), "wb") as f:
                f.write(save)
    flags = ["--server", "http://127.0.0.1:%d" % test.args.port, "--net-bind", "127.0.0.1", "--ready",
             "--cvar", "game.idleDemo=false"]
    env = dict({"MPPM_STORY_TEST": target, "MPPM_STORY_TICKS": "200", "MPPM_STORY_TIMEOUT": "4000"}, **(extra or {}))
    with concurrent.futures.ThreadPoolExecutor(1) as pool:
        host = pool.submit(test.game, name + "-host", "off", flags + [
            "--host", "--slot", "0", "--expect", "2", "--code-file", code_file, "--mode", "story"], timeout,
            dict(env, RECOMPLAUNCHER_DATA=data[0]))
        while not host.done() and not (os.path.exists(code_file) and os.path.getsize(code_file)):
            time.sleep(0.25)
        if host.done():
            return host.result()[0], "the host did not open a game (exit %s)" % host.result()[1], data
        time.sleep(0.25)
        with open(code_file) as f:
            code = f.read().strip()
        _, client_code = test.game(name + "-client", "off", flags + ["--join", code, "--slot", "1"], timeout,
                                   dict(env, RECOMPLAUNCHER_DATA=data[1], **(client_extra or {})))
        text, host_code = host.result()
    result = re.search(r"mppm: story: RESULT .*", text)
    print("      %s: %s" % (name, result.group(0)[13:].strip() if result else "no result"))
    if host_code != 0 or client_code != 0:
        return text, "exit %s and %s" % (host_code, client_code), data
    ours, theirs = ([line for line in test.samples(name + "-" + who) if line.startswith("C ")] for who in ("host", "client"))
    n = min(len(ours), len(theirs))
    if n < 10 or ours[:n] != theirs[:n]:
        return text, "the two games differ (%d and %d checksums)" % (len(ours), len(theirs)), data
    return text, "", data


def days(test):
    text, error, data = pair(test, "days", "days:3", {"MPPM_STORY_COOP": "1"}, timeout=420)
    if error:
        return error
    saves = [read(os.path.join(data[0], SAVE))] + [read(p) for d in data for p in glob.glob(os.path.join(d, "net", "story-card", "*.gci"))]
    if saves[0] is None or len(saves) != 3 or len(set(saves)) != 1:
        return "the host's save and the two copies are not the same"
    if read(os.path.join(data[1], SAVE)) is not None:
        return "player 2 got a save"

    other = bytearray(saves[0])
    other[len(other) // 2] ^= 0x55
    text, error, data = pair(test, "existing", "days:1", {"MPPM_STORY_COOP": "1"}, saves=(saves[0], bytes(other)), timeout=240)
    if error:
        return "existing: " + error
    if "story: day 4 in" not in text:
        return "existing: the host's save was not the one that was played"
    if read(os.path.join(data[0], SAVE)) in (None, saves[0]):
        return "existing: the host's save did not move on"
    if read(os.path.join(data[1], SAVE)) != bytes(other):
        return "existing: player 2's save changed"
    backups = glob.glob(os.path.join(data[0], "backups", "*", "*.gci"))
    if [read(b) for b in backups] != [saves[0]]:
        return "existing: no backup of the old save"
    return ""


def leave(test):
    text, error, _ = pair(test, "leave", "area:1", {"MPPM_STORY_TICKS": "900"}, {"MPPM_NET_TEST_LEAVE_AT": "500"})
    if error:
        return error
    after = text.partition("drop slot=1")[2]
    return "" if "coop: full screen" in after else "the host's screen stayed split"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("disc")
    ap.add_argument("--server", required=True)
    ap.add_argument("--exe", default=os.path.join(REPO, "build-pc", "mppm" + (".exe" if sys.platform == "win32" else "")))
    ap.add_argument("--port", type=int, default=47232, help="port of the lobby server")
    ap.add_argument("--out", default=os.path.join(tempfile.gettempdir(), "mppm-coop-online-test"))
    parts = {
        "days": days,
        "cave": lambda test: pair(test, "cave", "cave:1:0", {"MPPM_STORY_COOP": "1"}, timeout=300)[1],
        "sunset": lambda test: pair(test, "sunset", "area:1", {"MPPM_STORY_COOP": "1", "MPPM_STORY_COOP_DO": "sunset"})[1],
        "leave": leave,
    }
    ap.add_argument("--only", choices=list(parts), help="run one part")
    args = ap.parse_args()
    args.exe, args.out = os.path.abspath(args.exe), os.path.abspath(args.out)
    os.makedirs(args.out, exist_ok=True)
    test = arenas_test()(args)
    with open(test.path("server.log"), "w") as log:
        server = subprocess.Popen([args.server, "--bind", "127.0.0.1:%d" % args.port, "--limits-scale", "20"], stdout=log,
                                  stderr=subprocess.STDOUT, creationflags=0x08000000 if sys.platform == "win32" else 0)
    time.sleep(1)
    try:
        with concurrent.futures.ThreadPoolExecutor(len(parts)) as pool:
            jobs = [pool.submit(lambda n, f: test.result(n, f(test)), name, part) for name, part in parts.items()
                    if args.only in (None, name)]
            for job in jobs:
                job.result()
    finally:
        server.terminate()
        server.wait()
    print("%d failed" % test.failed)
    return 1 if test.failed else 0


if __name__ == "__main__":
    sys.exit(main())
