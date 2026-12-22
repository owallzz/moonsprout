#!/usr/bin/env python3
"""Pointer aim in online games: real games of mppm on this machine, one per player, over loopback.

    python3 tools/net/pointer_online_test.py --disc "<Pikmin 2 (USA).iso>" [--exe build-pc/mppm]
        [--server-exe server/target/release/mppm-server] [--out pointer-online] [--ticks 900]
        [--only both mixed ...] [--jobs 2]

Each case plays one online session through a local mppm-server, then checks that
  - every game ended normally with the same checksum log (the simulations never differed),
  - every game recorded the same inputs, with pointer aim in exactly the seats that aim,
  - an offline replay of the host's recording gives the same checksums again, and
  - a replay without the pointer bytes does not (so the checksums do see the aim).

A "live" seat aims through the real path: MPPM_POINTER_AIM_TEST stands in for the mouse, circling in
real time inside that player's part of the picture, in a window of its own size. A "synth" seat plays
netlog.py's synthetic inputs, a "synth+aim" seat plays them with pointer aim.

On Windows the games run on a hidden desktop. On Linux, run this under xvfb-run. No sound either way.
Exit status: 0 when every case passed.
"""
import argparse
import concurrent.futures
import importlib.util
import os
import shutil
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


netlog = load("netlog", os.path.join(HERE, "netlog.py"))

# With 2 seats every game shows the stock split (seat 0 on top); with 4 a game shows its own captain.
TOP, BOTTOM, FULL = "0.5,0.25,0.1", "0.5,0.75,0.1", "0.5,0.6,0.2"
CASES = {
    # name: (mode, [(kind, pointer, window) per seat])
    "both": ("battle", [("live", TOP, "960x540"), ("live", BOTTOM, "640x480")]),
    "mixed": ("battle", [("live", TOP, "1280x540"), ("synth", None, "640x480")]),
    "busy": ("battle", [("synth+aim", None, "640x480"), ("synth+aim", None, "960x540")]),
    "four": ("2v2", [("live", FULL, "960x540"), ("synth", None, "640x480"), ("synth+aim", None, "640x480"),
                     ("live", FULL, "640x480")]),
}
IMPAIR = "delay=20ms,jitter=4ms,loss=2%"


class Runner:
    def __init__(self, args):
        self.args = args
        self.desk = load("story_matrix", os.path.join(ROOT, "tools", "story", "story_matrix.py")).HiddenDesktop() if os.name == "nt" else None

    def game(self, argv, env_extra, data_dir, log_path):
        """Runs mppm to its end; returns the exit code (None = timed out)."""
        os.makedirs(data_dir, exist_ok=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith("MPPM_")}
        env.update({
            "RECOMPLAUNCHER_DATA": data_dir, "SDL_AUDIODRIVER": "dummy",
            "SDL_XINPUT_ENABLED": "0", "SDL_JOYSTICK_RAWINPUT": "0", "SDL_JOYSTICK_HIDAPI": "0",
            "SDL_JOYSTICK_WGI": "0", "SDL_JOYSTICK_GAMEINPUT": "0", "SDL_JOYSTICK_DIRECTINPUT": "0",
        })
        env.update(env_extra)
        cmd = [self.args.exe, self.args.disc, "--cvar", "game.idleDemo=false", "--cvar", "input.backgroundInput=true"] + argv
        if self.desk:
            out, code = self.desk.run(cmd, env, self.args.timeout)
        else:
            try:
                p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=self.args.timeout)
                out, code = p.stdout, p.returncode
            except subprocess.TimeoutExpired as e:
                out, code = e.stdout or b"", None
        with open(log_path, "wb") as f:
            f.write(out)
        return code


def aim_ticks(path):
    """Per port: the ticks of a recording that carry pointer aim."""
    log = netlog.read_input_log(path)
    n = [0] * netlog.SLOTS
    for t in range(log.ticks):
        for p, s in enumerate(log.record(t)):
            n[p] += s.analogB != 0
    return n, log.ticks


def strip_aim(src, dst):
    """A copy of a recording with every pointer byte cleared."""
    data = bytearray(open(src, "rb").read())
    header = struct.unpack_from("<H", data, 6)[0]
    for off in range(header, len(data) - netlog.RECORD_SIZE + 1, netlog.RECORD_SIZE):
        for p in range(netlog.SLOTS):
            data[off + p * 12 + 8] = data[off + p * 12 + 9] = 0
    with open(dst, "wb") as f:
        f.write(data)


def run_case(name, runner, url, args):
    mode, seats = CASES[name]
    d = os.path.join(args.out, name)
    problems, notes = [], []
    synth = {}
    for aim in (False, True):
        synth[aim] = os.path.join(d, "synth-aim.mpnl" if aim else "synth.mpnl")
        with open(synth[aim], "wb") as f:
            f.write(netlog.synth_bytes(20261122, 7, args.ticks, 0, players=len(seats),
                                       pointer=range(len(seats)) if aim else ()))
    path = lambda who, ext: os.path.join(d, who + ext)
    names = ["seat%d" % i for i in range(len(seats))]
    code_file = path("lobby", ".code")

    def play(i):
        kind, pointer, window = seats[i]
        argv = ["--server", url, "--net-bind", "127.0.0.1", "--name", names[i], "--ready", "--slot", str(i),
                "--checksum-log", path(names[i], ".cksum"), "--record", path(names[i], ".mpnl"),
                "--exit-after-ticks", str(args.ticks), "--net-impair", "%s,seed=%d" % (IMPAIR, i + 1)]
        if i == 0:
            argv += ["--host", "--code-file", code_file, "--mode", mode, "--stage", "0"]
        else:
            end = time.time() + 240
            while not (os.path.exists(code_file) and os.path.getsize(code_file)):
                if time.time() > end:
                    return "no lobby code"
                time.sleep(0.25)
            time.sleep(0.7 * i)  # one CreateProcess at a time: each inherits the others' open pipe ends otherwise
            argv += ["--join", open(code_file).read().strip()]
        env = {"MPPM_WINDOW": window}
        if kind == "live":
            env.update({"MPPM_POINTER_AIM": "1", "MPPM_POINTER_AIM_TEST": pointer, "MPPM_POINTER_AIM_LOG": "1"})
        else:
            argv += ["--net-input", synth[kind == "synth+aim"]]
        return runner.game(argv, env, os.path.join(d, "data-" + names[i]), path(names[i], ".log"))

    with concurrent.futures.ThreadPoolExecutor(len(seats)) as pool:
        codes = list(pool.map(play, range(len(seats))))
    for n, c in zip(names, codes):
        if c != 0:
            problems.append("%s: exit %s (see %s)" % (n, c, path(n, ".log")))
    if problems:
        return problems, notes

    ref = open(path("seat0", ".cksum"), "rb").read()
    lines = sum(1 for l in ref.splitlines() if l.startswith(b"C "))
    if lines < args.ticks // 30 * 0.9:
        problems.append("only %d checksum lines" % lines)
    for n in names[1:]:
        if open(path(n, ".cksum"), "rb").read() != ref:
            problems.append("%s.cksum differs from seat0's" % n)
    notes.append("%d checksums equal on %d games" % (lines, len(seats)))
    base = netlog.read_input_log(path("seat0", ".mpnl"))
    for n in names[1:]:
        other = netlog.read_input_log(path(n, ".mpnl"))
        if other.ticks != base.ticks or any([s.as_tuple() for s in base.record(t)] != [s.as_tuple() for s in other.record(t)]
                                            for t in range(base.ticks)):
            problems.append("%s.mpnl holds other inputs than seat0's" % n)
    n_aim, ticks = aim_ticks(path("seat0", ".mpnl"))
    notes.append("aim ticks per seat %s of %d" % (n_aim[:len(seats)], ticks))
    for i, (kind, _, _) in enumerate(seats):
        if kind == "synth" and n_aim[i] != 0:
            problems.append("Classic seat %d aimed with the pointer in %d ticks" % (i, n_aim[i]))
        if kind != "synth" and n_aim[i] < ticks // 3:
            problems.append("seat %d aimed with the pointer in only %d of %d ticks" % (i, n_aim[i], ticks))

    strip_aim(path("seat0", ".mpnl"), path("noaim", ".mpnl"))

    def replay(rec):
        return runner.game(["--replay", rec, "--checksum-verify", path("seat0", ".cksum"), "--headless-ticks"], {},
                           os.path.join(d, "data-" + ("noaim" if "noaim" in rec else "seat0")), rec + ".replay.log")

    with concurrent.futures.ThreadPoolExecutor(2) as pool:
        first = pool.submit(replay, path("seat0", ".mpnl"))
        time.sleep(1)
        second = pool.submit(replay, path("noaim", ".mpnl"))
        if first.result() != 0:
            problems.append("offline replay: exit %s, expected 0" % first.result())
        else:
            notes.append("offline replay verifies")
        if second.result() != 3:
            problems.append("replay without the aim: exit %s, expected 3 (a checksum mismatch)" % second.result())
        else:
            notes.append("replay without the aim differs")
    return problems, notes


def main():
    exe = ".exe" if os.name == "nt" else ""
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--disc", default=os.environ.get("MPPM_TEST_DISC") or os.environ.get("MPPM_DISC"))
    ap.add_argument("--exe", default=os.path.join(ROOT, "build-pc", "mppm" + exe))
    ap.add_argument("--server-exe", default=os.path.join(ROOT, "server", "target", "release", "mppm-server" + exe))
    ap.add_argument("--out", default="pointer-online", help="output folder; the folders of the cases run are replaced")
    ap.add_argument("--ticks", type=int, default=900, help="30 a second, in real time")
    ap.add_argument("--timeout", type=int, default=600, help="seconds per game")
    ap.add_argument("--only", nargs="+", choices=list(CASES), default=list(CASES))
    ap.add_argument("--jobs", type=int, default=2, help="sessions at the same time")
    args = ap.parse_args()
    for what, p in (("disc", args.disc), ("game", args.exe), ("server", args.server_exe)):
        if not p or not os.path.isfile(p):
            ap.error("%s not found: %s" % (what, p))
    args.exe, args.disc, args.out = (os.path.abspath(p) for p in (args.exe, args.disc, args.out))
    for name in args.only:
        shutil.rmtree(os.path.join(args.out, name), ignore_errors=True)
        os.makedirs(os.path.join(args.out, name))
    port_file = os.path.join(args.out, "server.port")
    if os.path.exists(port_file):
        os.remove(port_file)
    runner = Runner(args)
    failed = 0
    with open(os.path.join(args.out, "server.log"), "wb") as slog:
        server = subprocess.Popen([os.path.abspath(args.server_exe), "--bind", "127.0.0.1:0", "--port-file", port_file],
                                  stdout=slog, stderr=slog, creationflags=0x08000000 if os.name == "nt" else 0)
        try:
            for _ in range(100):
                if os.path.exists(port_file) and os.path.getsize(port_file):
                    break
                time.sleep(0.1)
            url = "http://127.0.0.1:%d" % int(open(port_file).read().split()[0])
            with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
                jobs = {n: pool.submit(run_case, n, runner, url, args) for n in args.only}
                for n, j in jobs.items():
                    problems, notes = j.result()
                    failed += bool(problems)
                    print("%s  %s: %s" % ("FAIL" if problems else "PASS", n, "; ".join(problems + notes)), flush=True)
        finally:
            server.terminate()
            server.wait()
            if runner.desk:
                runner.desk.close()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
