#!/usr/bin/env python3
"""Story smoke matrix (docs/STORY_MATRIX.md).

Runs build-pc/mppm once per story target with MPPM_STORY_TEST set, headless, and writes a pass/fail
matrix as Markdown and JSON. Each run jumps straight to its target (an area, a cave floor by floor,
the Piklopedia, the ending), so one failure does not hide the ones after it.

    python3 tools/story/story_matrix.py --disc "<Pikmin 2 (USA).iso>" [--exe build-pc/mppm]
        [--out story-matrix] [--only cave:1:2 ...] [--ticks 900] [--timeout 900]

Exit status: 0 when every target passed, 1 otherwise.
"""
import argparse
import json
import os
import platform
import re
import subprocess
import sys
import threading
import time

# Caves per course in the USA release, in caveinfo order: Valley of Repose 3 (t_01 to t_03), Awakening
# Wood 4 (f_01 to f_04), Perplexing Pool 4 (y_01 to y_04; index 4 is the unused "test" cave), Wistful
# Wild 3 (l_01 to l_03).
CAVES_PER_COURSE = [3, 4, 4, 3]
COURSE_NAMES = ["Valley of Repose", "Awakening Wood", "Perplexing Pool", "Wistful Wild"]


def all_targets():
    out = []
    for c in range(4):
        out.append(f"area:{c}")
    for c in range(4):
        out.append(f"area:{c}:enter")
    for c, n in enumerate(CAVES_PER_COURSE):
        for k in range(n):
            out.append(f"cave:{c}:{k}")
    out += ["zukan:teki", "zukan:pellet", "ending:debt", "ending:complete"]
    return out


def describe(target):
    parts = target.split(":")
    if parts[0] == "area":
        name = COURSE_NAMES[int(parts[1])]
        return f"{name}, enter first cave" if len(parts) > 2 else name
    if parts[0] == "cave":
        return f"{COURSE_NAMES[int(parts[1])]} cave {int(parts[2]) + 1}"
    return {"zukan:teki": "Piklopedia", "zukan:pellet": "Treasure Hoard", "ending:debt": "Ending (debt paid)",
            "ending:complete": "Ending (all treasures)"}.get(target, target)


class HiddenDesktop:
    """Windows: run each mppm on a separate, invisible desktop so no game window pops up.

    The desktop lives in the user's window station, so the GPU and the game run as usual; it is
    simply never switched to. Output goes through an inherited pipe, as with subprocess.
    """

    def __init__(self):
        import ctypes
        import ctypes.wintypes as wt
        self.ct, self.wt = ctypes, wt
        self.k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        self.u32 = ctypes.WinDLL("user32", use_last_error=True)
        self.u32.CreateDesktopW.restype = wt.HANDLE
        self.u32.CreateDesktopW.argtypes = [wt.LPCWSTR, wt.LPCWSTR, ctypes.c_void_p, wt.DWORD, wt.DWORD, ctypes.c_void_p]
        self.u32.CloseDesktop.argtypes = [wt.HANDLE]
        self.k32.CreateProcessW.argtypes = [wt.LPCWSTR, wt.LPWSTR, ctypes.c_void_p, ctypes.c_void_p, wt.BOOL, wt.DWORD,
                                            ctypes.c_void_p, wt.LPCWSTR, ctypes.c_void_p, ctypes.c_void_p]
        self.k32.WaitForSingleObject.argtypes = [wt.HANDLE, wt.DWORD]
        self.k32.WaitForSingleObject.restype = wt.DWORD
        self.k32.GetExitCodeProcess.argtypes = [wt.HANDLE, ctypes.POINTER(wt.DWORD)]
        self.k32.TerminateProcess.argtypes = [wt.HANDLE, wt.UINT]
        self.k32.CloseHandle.argtypes = [wt.HANDLE]
        self.name = f"mppm-story-{os.getpid()}"
        self.launch = threading.Lock()  # see run()
        GENERIC_ALL = 0x10000000
        self.handle = self.u32.CreateDesktopW(self.name, None, None, 0, GENERIC_ALL, None)
        if not self.handle:
            raise OSError(f"CreateDesktopW failed ({ctypes.get_last_error()})")

        class STARTUPINFOW(ctypes.Structure):
            _fields_ = [("cb", wt.DWORD), ("lpReserved", wt.LPWSTR), ("lpDesktop", wt.LPWSTR), ("lpTitle", wt.LPWSTR),
                        ("dwX", wt.DWORD), ("dwY", wt.DWORD), ("dwXSize", wt.DWORD), ("dwYSize", wt.DWORD),
                        ("dwXCountChars", wt.DWORD), ("dwYCountChars", wt.DWORD), ("dwFillAttribute", wt.DWORD),
                        ("dwFlags", wt.DWORD), ("wShowWindow", wt.WORD), ("cbReserved2", wt.WORD),
                        ("lpReserved2", ctypes.c_void_p), ("hStdInput", wt.HANDLE), ("hStdOutput", wt.HANDLE),
                        ("hStdError", wt.HANDLE)]

        class PROCESS_INFORMATION(ctypes.Structure):
            _fields_ = [("hProcess", wt.HANDLE), ("hThread", wt.HANDLE), ("dwProcessId", wt.DWORD),
                        ("dwThreadId", wt.DWORD)]

        self.STARTUPINFOW, self.PROCESS_INFORMATION = STARTUPINFOW, PROCESS_INFORMATION

    def close(self):
        self.u32.CloseDesktop(self.handle)

    def run(self, cmd, env, timeout):
        """Returns (output bytes, exit code or None on timeout)."""
        import msvcrt
        ct, wt = self.ct, self.wt
        si = self.STARTUPINFOW()
        si.cb = ct.sizeof(si)
        si.lpDesktop = self.name
        si.dwFlags = 0x100  # STARTF_USESTDHANDLES
        si.hStdInput = None
        pi = self.PROCESS_INFORMATION()
        # CreateProcessW wants the block sorted by name, case-insensitively.
        block = "".join(f"{k}={v}\0" for k, v in sorted(env.items(), key=lambda kv: kv[0].upper())) + "\0"
        env_buf = ct.create_unicode_buffer(block, len(block))
        CREATE_UNICODE_ENVIRONMENT, CREATE_NO_WINDOW = 0x400, 0x08000000
        # One at a time: a process started meanwhile would inherit this pipe's write end and hold it open.
        with self.launch:
            rfd, wfd = os.pipe()
            os.set_inheritable(wfd, True)
            si.hStdOutput = si.hStdError = msvcrt.get_osfhandle(wfd)
            ok = self.k32.CreateProcessW(None, ct.create_unicode_buffer(subprocess.list2cmdline(cmd)), None, None, True,
                                         CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW, env_buf, None,
                                         ct.byref(si), ct.byref(pi))
            error = ct.get_last_error()
            os.close(wfd)
        if not ok:
            os.close(rfd)
            raise OSError(f"CreateProcessW failed ({error})")
        chunks = []
        reader = threading.Thread(target=lambda: chunks.extend(iter(lambda: os.read(rfd, 65536), b"")), daemon=True)
        reader.start()
        code = None
        if self.k32.WaitForSingleObject(pi.hProcess, int(timeout * 1000)) == 0:
            c = wt.DWORD()
            self.k32.GetExitCodeProcess(pi.hProcess, ct.byref(c))
            code = c.value
        else:
            self.k32.TerminateProcess(pi.hProcess, 1)
            self.k32.WaitForSingleObject(pi.hProcess, 10000)
        reader.join(10)
        os.close(rfd)
        self.k32.CloseHandle(pi.hThread)
        self.k32.CloseHandle(pi.hProcess)
        return b"".join(chunks), code


RESULT_RE = re.compile(r"mppm: story: RESULT (\S+) (PASS|FAIL) (.*)$")
CAVE_RE = re.compile(r"mppm: story: cave (\S+) \(([^)]*)\)")
FLOOR_RE = re.compile(r"mppm: story: floor (\d+) of (\d+) loaded")


def run_one(args, target, logdir):
    env = dict(os.environ)
    env.update({
        "MPPM_STORY_TEST": target,
        "MPPM_STORY_TICKS": str(args.ticks),
        "MPPM_SKIP_LAUNCHER": "1",  # straight to the title; the start menu would hold the run
        # Audio stays on (silent through the dummy driver): with MPPM_AUDIO=0 the sound scene's first
        # load never completes and every cave hangs in Load (PSSystem::Scene::scene1stLoadSync).
        "SDL_AUDIODRIVER": "dummy",
        # Keep physical controllers out of the run.
        "SDL_XINPUT_ENABLED": "0", "SDL_JOYSTICK_RAWINPUT": "0", "SDL_JOYSTICK_HIDAPI": "0",
        "SDL_JOYSTICK_WGI": "0", "SDL_JOYSTICK_GAMEINPUT": "0", "SDL_JOYSTICK_DIRECTINPUT": "0",
    })
    cmd = [args.exe, args.disc, "--headless-ticks", "--cvar", "input.backgroundInput=true"]
    if target.startswith("cave:"):
        # Caves test that every floor loads, not survival: the captains cannot be knocked out, and
        # each floor is played for --cave-ticks reads before the hole, so the standing Pikmin are
        # not worn down to extinction (Hole of Heroes ended early that way).
        env["MPPM_STORY_TICKS"] = str(min(args.ticks, args.cave_ticks))
        cmd += ["--cvar", "cheat.invincibleCaptains=true"]
    log_path = os.path.join(logdir, target.replace(":", "_") + ".log")
    start = time.monotonic()
    timed_out = False
    with open(log_path, "w", encoding="utf-8", errors="replace") as log:
        if args.desktop is not None:
            raw, code = args.desktop.run(cmd, env, args.timeout)
            output = raw.decode("utf-8", errors="replace")
            timed_out = code is None
        else:
            try:
                proc = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=args.timeout)
                output = proc.stdout.decode("utf-8", errors="replace")
                code = proc.returncode
            except subprocess.TimeoutExpired as e:
                output = (e.stdout or b"").decode("utf-8", errors="replace")
                code = None
                timed_out = True
        log.write(output)
    secs = time.monotonic() - start

    row = {"target": target, "what": describe(target), "seconds": round(secs, 1), "exit": code, "log": log_path}
    m = None
    for line in output.splitlines():
        r = RESULT_RE.search(line)
        if r:
            m = r
        c = CAVE_RE.search(line)
        if c:
            row["cave_id"], row["caveinfo"] = c.group(1), c.group(2)
        f = FLOOR_RE.search(line)
        if f:
            row["floors_loaded"] = int(f.group(1))
            row["floors"] = int(f.group(2))
    if m:
        row["result"] = m.group(2)
        row["detail"] = m.group(3)
    elif timed_out:
        row["result"] = "FAIL"
        row["detail"] = f"no result within {args.timeout} s (hang?); last lines: " + " | ".join(output.splitlines()[-3:])
    else:
        row["result"] = "FAIL"
        tail = [l for l in output.splitlines() if l.strip()][-4:]
        row["detail"] = f"crashed (exit {code}); last lines: " + " | ".join(tail)
    return row


def write_report(rows, out, meta):
    with open(out + ".json", "w", encoding="utf-8") as f:
        json.dump({"meta": meta, "rows": rows}, f, indent=2)
    passed = sum(1 for r in rows if r["result"] == "PASS")
    lines = [
        "# Story smoke matrix",
        "",
        f"{passed} of {len(rows)} targets passed. Build {meta.get('commit', '?')}, {meta['platform']}, {meta['date']}.",
        "",
        "| Target | What | Result | Detail | Time |",
        "|---|---|---|---|---|",
    ]
    for r in rows:
        what = r["what"] + (f" ({r['cave_id']})" if r.get("cave_id") else "")
        detail = r.get("detail", "").replace("|", "/")
        lines.append(f"| `{r['target']}` | {what} | {'✅ PASS' if r['result'] == 'PASS' else '❌ FAIL'} | {detail} | {r['seconds']} s |")
    with open(out + ".md", "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    return passed


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--disc", default=os.environ.get("MPPM_DISC"), help="the GPVE01 disc image")
    exe = os.path.join("build-pc", "mppm.exe" if platform.system() == "Windows" else "mppm")
    ap.add_argument("--exe", default=exe)
    ap.add_argument("--out", default="story-matrix", help="output prefix (.md, .json, and a _logs folder)")
    ap.add_argument("--only", nargs="*", help="run only these targets")
    ap.add_argument("--ticks", type=int, default=900, help="pad reads to play per area or floor")
    ap.add_argument("--cave-ticks", type=int, default=450, help="pad reads to play per cave floor (at most --ticks)")
    ap.add_argument("--timeout", type=int, default=900, help="seconds before a run counts as hung")
    ap.add_argument("--show", action="store_true",
                    help="Windows: show the game windows (by default each run is on a hidden desktop)")
    args = ap.parse_args()
    if not args.disc:
        ap.error("--disc (or MPPM_DISC) is required")
    args.desktop = None
    if platform.system() == "Windows" and not args.show:
        try:
            args.desktop = HiddenDesktop()
        except OSError as e:
            print(f"story_matrix: no hidden desktop ({e}); the game windows will show", flush=True)

    targets = args.only or all_targets()
    logdir = args.out + "_logs"
    os.makedirs(logdir, exist_ok=True)
    commit = subprocess.run(["git", "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    meta = {"commit": commit, "platform": f"{platform.system()} {platform.machine()}", "date": time.strftime("%Y-%m-%d"),
            "ticks": args.ticks}
    rows = []
    for t in targets:
        print(f"[{len(rows) + 1}/{len(targets)}] {t} ...", end=" ", flush=True)
        row = run_one(args, t, logdir)
        rows.append(row)
        print(f"{row['result']} ({row['seconds']} s) {row.get('detail', '')}", flush=True)
        write_report(rows, args.out, meta)
    passed = write_report(rows, args.out, meta)
    if args.desktop is not None:
        args.desktop.close()
    print(f"{passed} of {len(rows)} passed; wrote {args.out}.md and {args.out}.json")
    return 0 if passed == len(rows) else 1


if __name__ == "__main__":
    sys.exit(main())
