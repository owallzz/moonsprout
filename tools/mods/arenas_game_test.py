#!/usr/bin/env python3
"""arenas_game_test.py - play the bundled Battle arenas in the game, headless.

    python3 tools/mods/arenas_game_test.py DISC_IMAGE [--exe build-pc/mppm] [--server MPPM_SERVER]
        [--out DIR] [--jobs 4]

Checks:
  load      every arena runs 1800 ticks of synthetic input twice: two captains, a full checksum log,
            and the same log both times;
  menu      every arena and two original stages are picked on the real stage select, with the right stick
            held left as the match starts: an arena is built piece for piece, an
            original stage still becomes the random map that the stick asks for;
  stock     an original stage plays the same with the mod on and off;
  online    (needs --server, the lobby server: `cargo build --release` in server/) two games on this
            computer play every arena and their checksum logs are the same;
  mismatch  (needs --server) no match starts when only one side has the mod on, or the versions differ.

Each run has its own data folder and mods folder inside --out, no sound, and on Windows a hidden
desktop. Elsewhere, run it under Xvfb. Python 3 standard library only. Exits 1 when a check fails.
"""

import argparse
import concurrent.futures
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MOD = os.path.join(REPO, "port", "launcher", "res", "mods", "battle-arenas")
DISC_STAGES = 10
LOAD_TICKS, ONLINE_TICKS = 1800, 1500
PORT = 47230


def hidden_desktop():
    spec = importlib.util.spec_from_file_location("story_matrix", os.path.join(REPO, "tools", "story", "story_matrix.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.HiddenDesktop()


class Test:
    def __init__(self, args):
        self.args, self.failed, self.lock = args, 0, threading.Lock()
        self.desktop = hidden_desktop() if sys.platform == "win32" else None
        for name, order in (("on", "battle-arenas\n"), ("off", ""), ("old", "battle-arenas\n")):
            os.makedirs(self.path("mods-" + name), exist_ok=True)
            with open(self.path("mods-" + name, "load_order.txt"), "w") as f:
                f.write(order)
        # A copy in the mods folder is used instead of the bundled one: another version of the mod.
        old = self.path("mods-old", "battle-arenas")
        shutil.rmtree(old, ignore_errors=True)
        shutil.copytree(MOD, old)
        with open(os.path.join(old, "mod.json"), encoding="utf-8") as f:
            manifest = json.load(f)
        manifest["version"] = "0.0.1"
        with open(os.path.join(old, "mod.json"), "w", encoding="utf-8") as f:
            json.dump(manifest, f)

    def path(self, *parts):
        return os.path.join(self.args.out, *parts)

    def result(self, name, problem):
        with self.lock:
            self.failed += bool(problem)
            print("%s  %s%s" % ("FAIL" if problem else "PASS", name, ": " + problem if problem else ""), flush=True)

    def game(self, name, mods, flags, timeout=170, extra=None):
        """Runs the game; returns (log text, exit code or None after the timeout)."""
        env = {k: v for k, v in os.environ.items() if not k.startswith("MPPM_")}
        data = self.path(name + "-data")
        shutil.rmtree(data, ignore_errors=True)
        os.makedirs(data)
        env.update({"MPPM_SKIP_LAUNCHER": "1", "MPPM_VSYNC": "0", "MPPM_MODS_DIR": self.path("mods-" + mods),
                    "RECOMPLAUNCHER_DATA": data, "SDL_AUDIODRIVER": "dummy", "SDL_XINPUT_ENABLED": "0",
                    "SDL_JOYSTICK_RAWINPUT": "0", "SDL_JOYSTICK_HIDAPI": "0", "SDL_JOYSTICK_WGI": "0",
                    "SDL_JOYSTICK_GAMEINPUT": "0", "SDL_JOYSTICK_DIRECTINPUT": "0"})
        env.update(extra or {})
        cksum = self.path(name + ".cksum")
        if os.path.exists(cksum):
            os.remove(cksum)
        cmd = [self.args.exe, self.args.disc, "--checksum-log", cksum, "--cvar", "input.backgroundInput=true"] + flags
        if self.desktop is not None:
            raw, code = self.desktop.run(cmd, env, timeout)
        else:
            try:
                p = subprocess.run(cmd, env=env, timeout=timeout, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                raw, code = p.stdout, p.returncode
            except subprocess.TimeoutExpired as e:
                raw, code = e.stdout or b"", None
        text = raw.decode("utf-8", "replace")
        with open(self.path(name + ".log"), "w", encoding="utf-8") as f:
            f.write(text)
        return text, code

    def samples(self, name):
        """The checksum log without its header, which names the mods."""
        try:
            with open(self.path(name + ".cksum")) as f:
                return [line for line in f if not line.startswith("#")]
        except OSError:
            return []

    def synth(self, stage, ticks):
        log = self.path("stage%d-%d.mpnl" % (stage, ticks))
        subprocess.run([sys.executable, os.path.join(REPO, "tools", "net", "netlog.py"), "synth", "--seed", "20261221",
                        "--synth-seed", "7", "--ticks", str(ticks), "--vs-stage", str(stage), "-o", log],
                       check=True, stdout=subprocess.DEVNULL)
        return log

    def replay(self, name, stage, mods):
        text, code = self.game(name, mods, ["--replay", self.synth(stage, LOAD_TICKS), "--headless-ticks",
                                            "--exit-after-ticks", str(LOAD_TICKS)])
        if code != 0:
            return "%s: exit %s" % (name, code)
        if ("(battle-arenas@" in text) != (mods != "off"):
            return "%s: the mod is not %s" % (name, mods)
        samples = self.samples(name)
        if len(samples) < LOAD_TICKS // 30 or not any(" n=2/" in s for s in samples):
            return "%s: no full match in the checksum log" % name
        return ""

    def menu(self, name, stage, cave, layout):
        """Title, 2-P BATTLE, `stage` presses of down, start."""
        key = "menu%d" % stage
        pad = ["8:start", "11:dpdown:150", "12.5:start"]
        at = 23.0
        pad += ["%.1f:dpdown:120" % (at + 0.8 * i) for i in range(stage)]
        at += 0.8 * stage + 1.5
        pad += ["%.1f:b:150" % at, "%.1f:rightx-:8000" % (at + 0.3)]
        text, _ = self.game(key, "on", ["--cvar", "game.idleDemo=false"], at + 40,
                            {"MPPM_TEST_PAD": ";".join(pad), "MPPM_BATTLE_MAP_LOG": "1"})
        built = re.search(r"mppm: battle map: stage (\d+) cave=(\S+) layout=(\S+) pieces=\d+", text)
        problem = ""
        if built is None:
            problem = "no match started"
        elif (int(built[1]), built[2]) != (stage, cave):
            problem = "stage %s (%s) was built" % (built[1], built[2])
        elif layout is None:
            if built[3] != "random":
                problem = "the right stick held left no longer makes a random map"
        else:
            pieces = re.findall(r"battle map piece: (\S+ \S+ \S+ \S+)", text)
            with open(os.path.join(MOD, "files", "user", "Abe", "vs", layout), encoding="utf-8") as f:
                rows = [line.split("#")[0].split() for line in f]
            wanted = [" ".join(row) for row in rows if len(row) == 4]
            if built[3] != layout or self.shape(pieces) != self.shape(wanted):
                problem = "another map was built: layout %s, %d pieces, not %d" % (built[3], len(pieces), len(wanted))
        self.result("menu: " + name, problem)

    @staticmethod
    def shape(pieces):
        """The pieces, wherever the whole map was moved to."""
        rows = [(n, int(turns), int(x), int(y)) for n, turns, x, y in (piece.split() for piece in pieces)]
        left, top = min([r[2] for r in rows], default=0), min([r[3] for r in rows], default=0)
        return sorted((n, turns, x - left, y - top) for n, turns, x, y in rows)

    def twice(self, title, stage, second_mods):
        first, second = "stage%d-a" % stage, "stage%d-b" % stage
        problem = self.replay(first, stage, "on") or self.replay(second, stage, second_mods)
        if not problem and self.samples(first) != self.samples(second):
            problem = "the two runs differ"
        self.result(title, problem)

    def pair(self, name, stage, host_mods, client_mods, timeout):
        """A host and a client. Returns [(log, exit code), (log, exit code)], or None with no lobby."""
        code_file = self.path(name + ".code")
        if os.path.exists(code_file):
            os.remove(code_file)
        flags = ["--server", "http://127.0.0.1:%d" % PORT, "--net-bind", "127.0.0.1", "--ready", "--net-input",
                 self.synth(stage, ONLINE_TICKS), "--exit-after-ticks", str(ONLINE_TICKS), "--cvar", "game.idleDemo=false"]
        with concurrent.futures.ThreadPoolExecutor(1) as pool:
            host = pool.submit(self.game, name + "-host", host_mods, flags + [
                "--host", "--slot", "0", "--expect", "2", "--code-file", code_file, "--mode", "battle", "--stage",
                str(stage)], timeout)
            while not host.done() and not (os.path.exists(code_file) and os.path.getsize(code_file)):
                time.sleep(0.25)
            if host.done():
                return None
            time.sleep(0.25)
            with open(code_file) as f:
                code = f.read().strip()
            client = self.game(name + "-client", client_mods, flags + ["--join", code, "--slot", "1"], timeout)
            return [host.result(), client]

    def online(self, name, stage):
        key = "online%d" % stage
        runs = self.pair(key, stage, "on", "on", 170)
        problem = "no lobby" if runs is None else ""
        for text, code in runs or []:
            if code != 0:
                problem = "exit %s" % code
            elif "(battle-arenas@" not in text or "online start mode=battle stage=%d " % stage not in text:
                problem = "the arena was not played"
        host, client = self.samples(key + "-host"), self.samples(key + "-client")
        if not problem and (len(host) < ONLINE_TICKS // 30 or host != client):
            problem = "the two games differ"
        self.result("online: " + name, problem)

    def mismatch(self, title, host_mods, client_mods):
        runs = self.pair("mismatch-%s-%s" % (host_mods, client_mods), DISC_STAGES, host_mods, client_mods, 45)
        problem = "no lobby" if runs is None else ""
        if runs is not None:
            if any("online start" in text for text, _ in runs):
                problem = "a match started"
            elif "content differs" not in runs[0][0]:
                problem = "the host did not see that the mods differ"
        self.result("mismatch: " + title, problem)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("disc")
    ap.add_argument("--exe", default=os.path.join(REPO, "build-pc", "mppm" + (".exe" if sys.platform == "win32" else "")))
    ap.add_argument("--server")
    ap.add_argument("--out", default=os.path.join(tempfile.gettempdir(), "mppm-arenas-test"))
    ap.add_argument("--only", choices=["load", "menu", "online"], help="run one part; online includes mismatch")
    ap.add_argument("--jobs", type=int, default=4, help="games (or online pairs) at the same time")
    args = ap.parse_args()
    args.out = os.path.abspath(args.out)
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(MOD, "files", "user", "mppm", "vs", "arenas.json"), encoding="utf-8") as f:
        arenas = json.load(f)["arenas"]
    names = [a["name"] for a in arenas]
    test = Test(args)

    def run(jobs):
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            for done in [pool.submit(*job) for job in jobs]:
                done.result()

    if args.only in (None, "menu"):
        run([(test.menu, n, DISC_STAGES + i, arenas[i]["cave"], arenas[i]["layout"]) for i, n in enumerate(names)] +
            [(test.menu, "the first original stage", 0, "vs_1_otegaru.txt", None),
             (test.menu, "the second original stage", 1, "vs_5_semai.txt", None)])
    if args.only in (None, "load"):
        run([(test.twice, "load: " + n, DISC_STAGES + i, "on") for i, n in enumerate(names)] +
            [(test.twice, "stock: stage 1, mod on and off", 0, "off")])
    if args.server and args.only in (None, "online"):
        with open(test.path("server.log"), "w") as log:
            server = subprocess.Popen([args.server, "--bind", "127.0.0.1:%d" % PORT, "--limits-scale", "20"], stdout=log,
                                      stderr=subprocess.STDOUT, creationflags=0x08000000 if sys.platform == "win32" else 0)
            try:
                time.sleep(1)
                run([(test.online, n, DISC_STAGES + i) for i, n in enumerate(names)] + [
                    (test.mismatch, "only the host has the mod on", "on", "off"),
                    (test.mismatch, "only the client has the mod on", "off", "on"),
                    (test.mismatch, "different versions", "on", "old")])
            finally:
                server.terminate()
                server.wait()
    elif args.only in (None, "online"):
        print("SKIP  online and mismatch: no --server")
    print("%d failed" % test.failed)
    return 1 if test.failed else 0


if __name__ == "__main__":
    sys.exit(main())
