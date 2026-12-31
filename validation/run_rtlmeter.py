# SPDX-License-Identifier: GPL-3.0-or-later
"""RTLMeter: complete processors, accelerators and networks on chip with their programs.

A test passes if the check of the collection accepts the output and the number of clock cycles is the one given there.
Tests with more cycles than SHORT are run only with --long.
"""
import glob
import os
import re
import shutil
import subprocess
import sys
import time

import common
from common import CRASH, PASS, REFUSES, SKIP, TIMEOUT, WRONG

SHORT = 25000
SHORT_LIMIT, LONG_LIMIT = 900, 48 * 3600   # Seconds

# Designs generated from Chisel need defined registers: Verilator has only two states
CHISEL = {"RANDOMIZE_REG_INIT": 1, "RANDOMIZE_MEM_INIT": 1, "RANDOM": 0}

# Differences from the options in the descriptors
SETTINGS = {
    # Written for two states: undefined values stay forever in the parts which have no reset
    "OpenPiton": {"options": ["--init-zero"]},
    # Data crosses between two clocks made from the same one: the order of the two edges at the same time is free, so a transfer
    # may take one cycle of the slow clock more than with the simulator which gave the expected cycles
    "OpenTitan": {"options": ["--init-zero"], "tolerance": 0.01},
    # The program "phil" saves registers which nothing has written yet, and the processor then stays undefined
    "Servant": {"options": ["--init-zero"]},
    # The program "cmark_iccm" ends with a read of a memory word which nothing has written, and its error correction spreads that
    "VeeR-EH1": {"options": ["--init-zero"]},
    "Vortex": {"options": ["--init-zero"]},
    "XiangShan": {"defines": dict(CHISEL, RANDOMIZE_DELAY=0)},
    # Selects a field which its struct does not have; no configuration contains an instance of this module
    "BlackParrot": {"without": ["bp_cacc_vdp.sv"]},
}

# Memory needed by configurations which are larger than the others, in GB
MEMORY = {"XiangShan:default": 24, "XiangShan:mini": 12, "HammerBlade:16x8": 24, "OpenPiton:16x16": 32, "OpenPiton:32x32": 64,
          "OpenPiton:8x8": 12, "BlackParrot:4x4": 10, "NVDLA": 11}
DEFAULT_MEMORY = 8


def gather(key, kind, *parts):
    """Join the values of the general part of a descriptor and of the parts which override it."""
    result = kind()
    for p in parts:
        value = (p or {}).get(key)
        if value is None:
            continue
        if kind is dict:
            result.update(value)
        elif kind is list:
            result += [str(v) for v in value]
        else:
            result = value
    return result


def descriptors(src):
    try:
        import yaml
    except ImportError:
        raise SystemExit("this collection needs the Python package PyYAML")
    for path in sorted(glob.glob(os.path.join(src, "designs", "*", "descriptor.yaml"))):
        with open(path, encoding="utf-8") as f:
            yield os.path.basename(os.path.dirname(path)), os.path.dirname(path), yaml.safe_load(f)


def configurations(src):
    """Every configuration with its sources and its tests."""
    found = []
    for design, folder, d in descriptors(src):
        if design == "Example":
            continue
        root, execute = d.get("compile") or {}, d.get("execute") or {}
        for conf, cd in (d.get("configurations") or {"default": {}}).items():
            cd = cd or {}
            special, cx = cd.get("compile") or {}, cd.get("execute") or {}
            here = lambda names: [os.path.join(folder, n) for n in names]
            c = dict(name="%s:%s" % (design, conf), design=design,
                     sources=here(gather("verilogSourceFiles", list, root, special)),
                     includes=here(gather("verilogIncludeFiles", list, root, special)),
                     defines=gather("verilogDefines", dict, root, special),
                     cpp=here(gather("cppSourceFiles", list, root, special)),
                     cpp_includes=here(gather("cppIncludeFiles", list, root, special)),
                     cpp_defines=gather("cppDefines", dict, root, special),
                     top=gather("topModule", str, root, special), clock=gather("mainClock", str, root, special),
                     args=gather("verilatorArgs", list, root, special), tests=[])
            settings = SETTINGS.get(design, {})
            # The sources are prepared for one simulator and choose by this name what the others may not support
            c["defines"].update({"VERILATOR": "1", "VERILATOR_TIMING": "1"}, **settings.get("defines", {}))
            c["options"], c["tolerance"] = settings.get("options", []), settings.get("tolerance", 0)
            c["sources"] = [f for f in c["sources"] if os.path.basename(f) not in settings.get("without", [])]
            general, own = execute.get("tests") or {}, cx.get("tests") or {}
            for t in list(general) + [n for n in own if n not in general]:
                parts = [execute.get("common"), general.get(t), cx.get("common"), own.get(t)]
                cycles = gather("expectedCycles", int, *parts)
                if not cycles and t not in own:
                    continue    # Not a test of this configuration
                hook = gather("postHook", str, *parts)
                c["tests"].append(dict(name="%s:%s" % (c["name"], t), args=gather("args", list, *parts),
                                       files=here(gather("files", list, *parts)), cycles=cycles or None,
                                       hook=os.path.join(folder, hook) if hook else None))
            found.append(c)
    return found


def packages_first(files):
    """Move the sources of a package in front of the first source which uses it, and keep the order otherwise."""
    texts, owner = {}, {}
    for name in files:
        with open(name, encoding="utf-8", errors="replace") as f:
            texts[name] = re.sub(r"//[^\n]*|/\*.*?\*/", " ", f.read(), flags=re.S)
        for package in re.findall(r"^\s*package\s+(?:automatic\s+|static\s+)?(\w+)\s*;", texts[name], re.M):
            owner.setdefault(package, name)
    done, order = set(), []

    def visit(name):
        if name in done:
            return
        done.add(name)
        for package in re.findall(r"\b(\w+)\s*::", texts[name]):
            if package in owner:
                visit(owner[package])
        order.append(name)

    for name in files:
        visit(name)
    return order


def compile_cpp(c, d):
    """Build the functions in C++ as a shared library; return its path."""
    lib = os.path.join(d, "dpi.dll" if os.name == "nt" else "dpi.so").replace("\\", "/")
    cxx = os.environ.get("LVDSIM_VALIDATION_CXX", "C:/msys64/mingw64/bin/g++.exe" if os.name == "nt" else "g++")
    cmd = [cxx, "-O2", "-std=gnu++17", "-shared", "-w", "-o", lib, "-I" + os.path.join(common.ROOT, "kernel", "nvc", "src", "vpi")]
    cmd += ["-static", "-I" + os.path.join(common.HERE, "shim"), "-include", "windows_files.h"] if os.name == "nt" else ["-fPIC"]
    cmd += ["-D%s=%s" % kv for kv in c["cpp_defines"].items()]
    cmd += sorted({"-I" + os.path.dirname(f) for f in c["cpp_includes"] + c["cpp"]}) + c["cpp"]
    status, _, err = common.execute(cmd, d, 600)
    if status != 0:
        raise SystemExit("%s: cannot compile the C++ part: %s" % (c["name"], err[:1500]))
    return lib


def analyse(c, src, d):
    """Analyse the sources of a configuration; return the options for the simulation and the error if there was one."""
    nvc = common.simulator()
    listing = os.path.join(d, "files.txt")
    first, generics, it = [], list(c["options"]), iter(c["args"])
    for a in it:
        if a == "--timescale":
            with open(os.path.join(d, "timescale.v"), "w", encoding="utf-8", newline="\n") as f:
                f.write("`timescale %s\n" % next(it))
            first.append(os.path.join(d, "timescale.v"))
        elif a.startswith("-G"):
            generics.append("-g" + a[2:])
    with open(listing, "w", encoding="utf-8", newline="\n") as f:
        for name in first + packages_first(c["sources"]) + [os.path.join(src, "rtl", "__rtlmeter_utils.sv")]:
            f.write('"%s"\n' % name.replace("\\", "/") if " " in name else name.replace("\\", "/") + "\n")
    defines = dict(c["defines"], __RTLMETER_MAIN_CLOCK=c["clock"])
    cmd = nvc + ["--work=lib", "--std=2008", "-M", "16g", "-a", "--single-unit", "--keywords=1800-2017", "--relaxed"]
    cmd += ["-D%s=%s" % kv if kv[1] is not None and kv[1] != "" else "-D%s" % kv[0] for kv in defines.items()]
    cmd += ["-I" + p.replace("\\", "/") for p in sorted({os.path.dirname(f) for f in c["includes"]} | {os.path.join(src, "rtl")})]
    status, out, err = common.execute(cmd + ["@files.txt"], d, 1800)
    if status != 0:
        return None, (CRASH if common.crashed(status, err) else TIMEOUT if status == TIMEOUT else REFUSES, common.first_error(err))
    options = ["--dpi-lib=" + compile_cpp(c, d)] if c["cpp"] else []
    return (generics, options), None


def simulate(c, t, d, memory, limit, prepared):
    generics, options = prepared
    for f in t["files"]:
        shutil.copyfile(f, os.path.join(d, os.path.basename(f)))
    os.makedirs(os.path.join(d, "_execute"), exist_ok=True)
    cmd = common.simulator() + ["--work=" + os.path.join(d, "..", "lib").replace("\\", "/"), "--std=2008", "-M", "%dg" % memory, "-H", "1g",
                                "-e", "--jit", "--no-save", *generics, c["top"], "-r", "--stats", *options, c["top"], *t["args"]]
    start = time.monotonic()
    status, peak = common.execute_watched(cmd, d, limit, memory, os.path.join(d, "_execute", "stdout.log"))
    detail = dict(seconds=round(time.monotonic() - start, 1), memory=round(peak / 1024, 1))
    with open(os.path.join(d, "_execute", "stdout.log"), "rb") as f:
        f.seek(max(0, os.path.getsize(f.name) - 4000000))
        text = f.read().decode("utf-8", "replace")
    m = re.search(r"\*\* Note: setup:(\d+)ms run:(\d+)ms", text)
    if m:
        detail.update(setup=int(m[1]) / 1000, run=int(m[2]) / 1000)
    count = os.path.join(d, "_rtlmeter_cycles.txt")
    if os.path.exists(count):
        with open(count, encoding="ascii") as f:
            detail["cycles"] = int(f.read().strip() or 0)
    if status in (TIMEOUT, "MEMORY"):
        return TIMEOUT, "stopped at the limit of %s" % ("%d GB" % memory if status == "MEMORY" else "%d s" % limit), detail
    if common.crashed(status, text):
        return CRASH, common.first_error(text), detail
    if t["hook"]:
        tool = common.bash() if t["hook"].endswith(".bash") else sys.executable
        if subprocess.run([tool, t["hook"].replace("\\", "/")], cwd=d, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                          stderr=subprocess.DEVNULL).returncode != 0:
            return WRONG, "the check of the test failed: " + (common.first_error(text) or text.strip()[-120:].replace("\n", " ")), detail
    # The counter may or may not see a clock which rises at time zero
    if t["cycles"] and abs(detail.get("cycles", 0) - t["cycles"]) > max(1, c["tolerance"] * t["cycles"]):
        return WRONG, "%s cycles, expected %d" % (detail.get("cycles"), t["cycles"]), detail
    return PASS, "", detail


def run(src, work, args):
    store = common.Store(work, args)
    slots = common.MemorySlots(args.memory)

    def one(c):
        """All tests of a configuration."""
        results, todo = [], []
        for t in c["tests"]:
            long = not t["cycles"] or t["cycles"] > SHORT
            if not common.selected(t["name"], args) or (long and not args.long):
                results.append((SKIP, t["name"], ""))
            elif store.known(t["name"]):
                results.append(store.known(t["name"]))
            else:
                todo.append(t)
        if not todo:
            return results
        memory = max([v for k, v in MEMORY.items() if c["name"].startswith(k)] or [DEFAULT_MEMORY])
        if memory > args.memory:
            return results + [(SKIP, t["name"], "needs %d GB, see --memory" % memory) for t in todo]
        d = common.fresh(os.path.join(work, "t", c["name"].replace(":", ".")))
        with slots.take(memory):
            start = time.monotonic()
            prepared, error = analyse(c, src, d)
            analysis = round(time.monotonic() - start, 1)
        for t in todo:
            if error:
                results.append((error[0], t["name"], error[1]))
                continue
            run_dir = os.path.join(d, t["name"].rpartition(":")[2].replace("/", "_"))
            os.makedirs(run_dir)
            with slots.take(memory):
                limit = args.limit or (LONG_LIMIT if not t["cycles"] or t["cycles"] > SHORT else SHORT_LIMIT)
                outcome, text, detail = simulate(c, t, run_dir, memory, limit, prepared)
            detail["analysis"] = analysis
            results.append(store.add(outcome, t["name"], text, detail))
        return results

    configs = configurations(src)
    results = [r for part in common.in_parallel(configs, one, args.j) for r in part]
    return sorted(results, key=lambda r: r[1])
