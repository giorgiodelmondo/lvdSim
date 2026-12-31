# SPDX-License-Identifier: GPL-3.0-or-later
"""Shared parts of the validation runners: start the simulator, sort the outcome of a test, compare with the expected list."""
import collections
import json
import os
import re
import shlex
import shutil
import signal
import subprocess
import threading
import time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

# Outcomes. WRONG and CRASH are what the validation looks for; REFUSES lists a language gap, ACCEPTS a missing check.
PASS, WRONG, CRASH, TIMEOUT, REFUSES, ACCEPTS, SKIP = "PASS", "WRONG", "CRASH", "TIMEOUT", "REFUSES", "ACCEPTS", "SKIP"

CRASH_RE = re.compile(
    r"\*\*\* Caught signal|EXCEPTION_|Internal error|internal error|Assertion failed|Assertion .* failed|cannot (?:lower|handle) |"
    r"should not reach|stack smashing|AddressSanitizer|corrupted|vcode dump|\[0x[0-9a-f]+\] .*fatal_trace"
)


def simulator():
    """Command of the simulator: LVDSIM_VALIDATION_NVC, or the kernel build tree."""
    cmd = os.environ.get("LVDSIM_VALIDATION_NVC")
    if cmd:
        return shlex.split(cmd)
    build = os.path.join(ROOT, "kernel", "nvc", "build")
    exe = os.path.join(build, "bin", "nvc.exe" if os.name == "nt" else "nvc")
    return [exe, "-L", os.path.join(build, "lib")]


def environment(extra=None):
    """The kernel built with MSYS2 needs the libraries of its compiler."""
    env = dict(os.environ, NVC_COLORS="never", NVC_MAX_THREADS=os.environ.get("NVC_MAX_THREADS", "2"), **(extra or {}))
    if os.name == "nt" and os.path.isdir("C:/msys64/mingw64/bin"):
        env["PATH"] = "C:\\msys64\\mingw64\\bin;" + env["PATH"]
    return env


def execute(cmd, cwd, timeout, env=None, merge=False):
    """Run a command; return (exit status or TIMEOUT, stdout, stderr). A test which hangs is stopped with its children."""
    group = {"start_new_session": True} if os.name != "nt" else {}
    with subprocess.Popen(cmd, cwd=cwd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT if merge else subprocess.PIPE, env=environment(env), **group) as p:
        try:
            out, err = p.communicate(timeout=timeout)
            status = p.returncode
        except subprocess.TimeoutExpired:
            if os.name == "nt":
                p.kill()
            else:
                os.killpg(p.pid, signal.SIGKILL)
            out, err = p.communicate()
            status = TIMEOUT
    text = lambda b: (b or b"").decode("utf-8", "replace").replace("\r\n", "\n")
    return status, text(out), text(err)


def resident(pid):
    """Memory used by a process in MB, 0 if this is not known."""
    if os.name != "nt":
        try:
            with open("/proc/%d/statm" % pid, encoding="ascii") as f:
                return int(f.read().split()[1]) * os.sysconf("SC_PAGE_SIZE") >> 20
        except (OSError, IndexError):
            return 0
    import ctypes
    from ctypes import wintypes

    class Counters(ctypes.Structure):
        _fields_ = [("cb", wintypes.DWORD), ("faults", wintypes.DWORD)] + [
            (n, ctypes.c_size_t) for n in ("peak", "working", "ppaged", "paged", "pnonpaged", "nonpaged", "pagefile", "ppagefile")]

    kernel = ctypes.WinDLL("kernel32")
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel.K32GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.POINTER(Counters), wintypes.DWORD]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    handle = kernel.OpenProcess(0x1000, False, pid)     # PROCESS_QUERY_LIMITED_INFORMATION
    if not handle:
        return 0
    c = Counters(cb=ctypes.sizeof(Counters))
    good = kernel.K32GetProcessMemoryInfo(handle, ctypes.byref(c), c.cb)
    kernel.CloseHandle(handle)
    return c.working >> 20 if good else 0


def execute_watched(cmd, cwd, timeout, memory, log):
    """Run a long command with the output in a file; stop it if it takes more than TIMEOUT seconds or MEMORY GB.

    Return (exit status, TIMEOUT or "MEMORY"; most memory seen in MB)."""
    group = {"start_new_session": True} if os.name != "nt" else {}
    peak, start = 0, time.monotonic()
    with open(log, "wb") as f, subprocess.Popen(cmd, cwd=cwd, stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT,
                                                env=environment(), **group) as p:
        while True:
            try:
                return p.wait(0.5), peak
            except subprocess.TimeoutExpired:
                peak = max(peak, resident(p.pid))
            why = TIMEOUT if time.monotonic() - start > timeout else "MEMORY" if peak > memory * 1024 else None
            if why:
                p.kill() if os.name == "nt" else os.killpg(p.pid, signal.SIGKILL)
                p.wait()
                return why, peak


def total_memory():
    """Memory of this computer in GB."""
    if os.name != "nt":
        return os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES") >> 30
    import ctypes

    class Status(ctypes.Structure):
        _fields_ = [("length", ctypes.c_ulong), ("load", ctypes.c_ulong)] + [
            (n, ctypes.c_ulonglong) for n in ("total", "free", "tpage", "fpage", "tvirtual", "fvirtual", "extended")]

    s = Status(length=ctypes.sizeof(Status))
    ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(s))
    return s.total >> 30


class MemorySlots:
    """Share the memory of the computer between the tests which run at the same time."""

    def __init__(self, total):
        self.free, self.total, self.change = total, total, threading.Condition()

    def take(self, size):
        return _Slot(self, min(size, self.total))


class _Slot:
    def __init__(self, owner, size):
        self.owner, self.size = owner, size

    def __enter__(self):
        with self.owner.change:
            self.owner.change.wait_for(lambda: self.owner.free >= self.size)
            self.owner.free -= self.size

    def __exit__(self, *_):
        with self.owner.change:
            self.owner.free += self.size
            self.owner.change.notify_all()


class Store:
    """Results of the tests which take a long time, one file for each, so that --resume can go on after an interruption."""

    def __init__(self, work, args):
        self.folder, self.resume = os.path.join(work, "results"), args.resume
        self.lock = threading.Lock()
        os.makedirs(self.folder, exist_ok=True)
        exe = simulator()[0]
        self.version = "%d-%d" % (os.path.getsize(exe), os.path.getmtime(exe)) if os.path.exists(exe) else exe

    def path(self, name):
        return os.path.join(self.folder, re.sub(r"[^\w.-]", "_", name) + ".json")

    def known(self, name):
        """The result of a test which was already run with this simulator."""
        if not self.resume or not os.path.exists(self.path(name)):
            return None
        with open(self.path(name), encoding="utf-8") as f:
            r = json.load(f)
        return (r["outcome"], name, r["text"], r["detail"]) if r["version"] == self.version else None

    def add(self, outcome, name, text, detail):
        with open(self.path(name) + ".new", "w", encoding="utf-8") as f:
            json.dump(dict(outcome=outcome, text=text, detail=detail, version=self.version), f)
        os.replace(self.path(name) + ".new", self.path(name))
        with self.lock:
            print("  %-8s %-46s %s" % (outcome, name, describe(detail)), flush=True)
        return outcome, name, text, detail


def describe(d):
    run = d.get("run")
    speed = "%8.2f kHz" % (d["cycles"] / run / 1000) if d.get("cycles") and run else " " * 12
    return "%11s cycles %9.1f s %s %6.1f GB" % (d.get("cycles", "-"), d.get("seconds", 0), speed, d.get("memory", 0))


def selected(name, args):
    return not args.filter or re.search(args.filter, name) is not None


def fresh(folder):
    """An empty folder for a test: the files are only those written there by an earlier run."""
    if os.path.exists(folder):
        shutil.rmtree(folder)
    os.makedirs(folder)
    return folder


def bash():
    """On Windows the first bash in the path may be the one of WSL."""
    if os.name == "nt":
        git_exe = shutil.which("git")
        if git_exe:
            exe = os.path.join(os.path.dirname(os.path.dirname(git_exe)), "bin", "bash.exe")
            if os.path.exists(exe):
                return exe
    return shutil.which("bash") or "bash"


def in_parallel(items, one, jobs):
    with ThreadPoolExecutor(jobs) as pool:
        return list(pool.map(one, items))


def crashed(status, text):
    if isinstance(status, int) and (status < 0 or status > 128):
        return True
    return bool(CRASH_RE.search(text))


def first_error(text):
    m = re.search(r"^\*\* (?:Error|Fatal|Failure):.*$", text, re.M)
    return m.group(0)[:160] if m else ""


def run_all(tests, one, jobs):
    """Run one(test) -> (outcome, name, detail) for every test."""
    with ThreadPoolExecutor(jobs) as pool:
        return sorted(pool.map(one, tests), key=lambda r: r[1])


def report(name, results, work, partial, update):
    """Write the results, compare them with validation/expected/NAME.txt; return True if nothing got worse or changed."""
    count = collections.Counter(r[0] for r in results)
    with open(os.path.join(work, name + ".txt"), "w", encoding="utf-8", newline="\n") as f:
        for r in results:
            f.write(" | ".join(r[:3]) + (" | " + describe(r[3]) if len(r) > 3 else "") + "\n")
    path = os.path.join(HERE, "expected", name + ".txt")
    known = {}
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            for line in f:
                if line.strip() and not line.startswith("#"):
                    parts = [p.strip() for p in line.split("|")]
                    known[parts[1]] = parts[0]
    changed = [r for r in results if r[0] != known.get(r[1], PASS) and r[0] != SKIP]
    if update and not partial:
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write("# Tests of this collection which do not pass; every other test has to pass.\n")
            for r in results:
                if r[0] not in (PASS, SKIP):
                    f.write("%s | %s\n" % (r[0], r[1]))
        changed = []
    print("%-16s %s" % (name, "  ".join("%s %d" % (k, count[k]) for k in (PASS, WRONG, CRASH, TIMEOUT, REFUSES, ACCEPTS, SKIP) if count[k])))
    for r in changed[:40]:
        print("    %s (expected %s): %s %s" % (r[0], known.get(r[1], PASS), r[1], r[2]))
    if len(changed) > 40:
        print("    ... %d more in %s" % (len(changed) - 40, os.path.join(work, name + ".txt")))
    return not changed
