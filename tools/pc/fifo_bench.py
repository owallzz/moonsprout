#!/usr/bin/env python3
"""Frame time of the threaded GX FIFO processor against inline processing.

Runs one build on the story test's scenes with many Pikmin, headless (no window, no sound, ticks as
fast as the machine goes), alternating the variants so that other load on the machine hits all of
them alike, and reads the per-tick files of MPPM_FRAME_PERF (port/frame_perf.hpp).

    python tools/pc/fifo_bench.py --disc "<Pikmin 2 (USA).iso>" [--exe build-pc/mppm] [--rounds 5]
        [--scenes cave:0:0 cave:1:0] [--pikmin 198] [--ticks 600] [--out fifo-bench]
        [--variant name=/path/to/other/mppm[,ENV=value...] ...]

Without --variant it compares "thread" (the default) and "inline" (MPPM_GX_THREAD=0). Every number is
the median over the rounds of a run's median (or 95th percentile) tick, with the lowest and highest
round in brackets.
"""
import argparse
import csv
import importlib.util
import os
import platform
import statistics
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("story_matrix", os.path.join(HERE, "..", "story", "story_matrix.py"))
story = importlib.util.module_from_spec(spec)
spec.loader.exec_module(story)

COLUMNS = ["frame_us", "sim_us", "draw_us", "end_us", "begin_us", "drain_us", "fifo_us"]


def run(args, desktop, exe, extra, scene, path):
    env = dict(os.environ)
    env.update({
        "MPPM_STORY_TEST": scene, "MPPM_STORY_TICKS": str(args.ticks), "MPPM_STORY_PIKMIN": str(args.pikmin),
        "MPPM_SKIP_LAUNCHER": "1", "MPPM_FRAME_PERF": path, "RECOMPLAUNCHER_DATA": args.data,
        "SDL_AUDIODRIVER": "dummy", "SDL_XINPUT_ENABLED": "0", "SDL_JOYSTICK_RAWINPUT": "0", "SDL_JOYSTICK_HIDAPI": "0",
        "SDL_JOYSTICK_WGI": "0", "SDL_JOYSTICK_GAMEINPUT": "0", "SDL_JOYSTICK_DIRECTINPUT": "0",
    })
    env.update(extra)
    cmd = [os.path.abspath(exe), args.disc, "--headless-ticks", "--cvar", "input.backgroundInput=true",
           "--cvar", "cheat.invincibleCaptains=true", "--cvar", f"cheat.pikminLimit={max(100, min(200, args.pikmin + 2))}"]
    if desktop is not None:
        out, code = desktop.run(cmd, env, args.timeout)
    else:
        try:
            p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=args.timeout)
            out, code = p.stdout, p.returncode
        except subprocess.TimeoutExpired as e:
            out, code = e.stdout or b"", None
    with open(path + ".log", "wb") as f:
        f.write(out)
    if code != 0:
        raise SystemExit(f"{scene}: exit {code}; see {path}.log")
    rows = []
    with open(path, newline="") as f:
        for r in csv.DictReader(f):
            try:
                r = {k: float(v) for k, v in r.items()}
            except (TypeError, ValueError):
                continue  # the last line of a run can be cut short
            r["draw_us"] = r["frame_us"] - r["sim_us"] - r["end_us"] - r["begin_us"]
            rows.append(r)
    # Only ticks of play with the asked-for load: loads, movies and fades have few Pikmin alive.
    return [r for r in rows if r["pikmin"] >= args.pikmin * 0.8]


def summary(rows):
    s = {c: statistics.median(r[c] for r in rows) for c in COLUMNS}
    frames = sorted(r["frame_us"] for r in rows)
    s["p95"] = frames[int(0.95 * (len(frames) - 1))]
    s["mean"] = statistics.fmean(frames)
    s["batches"] = statistics.median(r["batches"] for r in rows)
    s["n"] = len(rows)
    return s


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--disc", default=os.environ.get("MPPM_DISC"), help="the GPVE01 disc image")
    ap.add_argument("--exe", default=os.path.join("build-pc", "mppm.exe" if platform.system() == "Windows" else "mppm"))
    ap.add_argument("--rounds", type=int, default=5)
    ap.add_argument("--scenes", nargs="+", default=["cave:0:0"])
    ap.add_argument("--pikmin", type=int, default=198)
    ap.add_argument("--ticks", type=int, default=600)
    ap.add_argument("--timeout", type=int, default=900)
    ap.add_argument("--out", default="fifo-bench", help="folder for the per-tick files and logs")
    ap.add_argument("--variant", action="append", default=[], help="name=exe[,ENV=value...]; replaces the default pair")
    ap.add_argument("--cpus", type=lambda v: int(v, 0), default=0,
                    help="Windows: affinity mask for the runs, such as 0xfff. On a CPU with several L3 caches a run "
                         "otherwise lands on either, which moves every number")
    args = ap.parse_args()
    if not args.disc:
        ap.error("--disc (or MPPM_DISC) is required")
    variants = [("thread", args.exe, {"MPPM_GX_THREAD": "1"}), ("inline", args.exe, {"MPPM_GX_THREAD": "0"})]
    if args.variant:
        variants = []
        for v in args.variant:
            name, rest = v.split("=", 1)
            exe, *envs = rest.split(",")
            variants.append((name, exe or args.exe, dict(e.split("=", 1) for e in envs)))
    out = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)
    # A folder of its own: the player's settings, saves and shader cache stay out of it, and the
    # shaders built in the first (discarded) run serve all the others.
    args.data = os.path.join(out, "data")
    os.makedirs(args.data, exist_ok=True)
    if args.cpus and platform.system() == "Windows":
        import ctypes
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k32.GetCurrentProcess.restype = ctypes.c_void_p
        k32.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        if not k32.SetProcessAffinityMask(k32.GetCurrentProcess(), args.cpus):  # the game inherits it
            raise SystemExit(f"--cpus: error {ctypes.get_last_error()}")
    desktop = story.HiddenDesktop() if platform.system() == "Windows" else None

    results = {}
    for scene in args.scenes:
        tag = scene.replace(":", "_")
        run(args, desktop, variants[0][1], variants[0][2], scene, os.path.join(out, f"{tag}-warmup.csv"))
        for i in range(args.rounds):
            order = variants if i % 2 == 0 else variants[::-1]
            for name, exe, extra in order:
                rows = run(args, desktop, exe, extra, scene, os.path.join(out, f"{tag}-{name}-{i}.csv"))
                if not rows:
                    raise SystemExit(f"{scene} {name}: no tick had {args.pikmin} Pikmin")
                s = summary(rows)
                results.setdefault((scene, name), []).append(s)
                print(f"{scene} {name} round {i + 1}: {s['frame_us'] / 1000:.2f} ms median tick over {s['n']}", flush=True)
    if desktop is not None:
        desktop.close()

    lines = ["| Scene | Variant | " + " | ".join(["frame", "frame p95", "frame mean", "sim", "draw", "end", "begin", "waits", "fifo work", "batches"]) + " |",
             "|" + "---|" * 12]
    for (scene, name), runs in results.items():
        cells = []
        for c in ["frame_us", "p95", "mean", "sim_us", "draw_us", "end_us", "begin_us", "drain_us", "fifo_us"]:
            v = [r[c] / 1000 for r in runs]
            cells.append(f"{statistics.median(v):.2f} ({min(v):.2f}-{max(v):.2f})")
        cells.append(f"{statistics.median(r['batches'] for r in runs):.0f}")
        lines.append(f"| `{scene}` | {name} | " + " | ".join(cells) + " |")
    text = "\n".join(lines) + "\n"
    with open(os.path.join(out, "summary.md"), "w", encoding="utf-8") as f:
        f.write(text)
    print("\nmilliseconds per tick, median of the rounds (lowest-highest)\n" + text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
