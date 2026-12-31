# SPDX-License-Identifier: GPL-3.0-or-later
"""Run tests of the validation with Verilator and Icarus Verilog too, and put the times side by side.

The other simulators are only used if they are installed: LVDSIM_VALIDATION_VERILATOR and LVDSIM_VALIDATION_ICARUS may give their folder.
On Windows they are looked for in the default WSL distribution. Not every simulator accepts every design; the reason is in the logs.
"""
import json
import os
import re
import shlex

import common
import run_rtlmeter
from common import PASS

TOOLS = ("verilator", "icarus")

# Prints one line for each step: name, exit status, seconds, memory in kB
STEP = r"""
step() {
  name=$1; shift
  if [ -x /usr/bin/time ]; then timeout -k 5 $LIMIT /usr/bin/time -q -o $name.time -f '%e %M' "$@" > $name.log 2>&1 < /dev/null; rc=$?
  else t0=$(date +%s.%N); timeout -k 5 $LIMIT "$@" > $name.log 2>&1 < /dev/null; rc=$?
    echo "$(date +%s.%N) $t0" | awk '{ printf "%.2f 0\n", $1 - $2 }' > $name.time; fi
  echo "STEP $name $rc $(tail -n 1 $name.time)"
  return $rc
}
"""


def there(path):
    """The name of a file for the shell which starts the other simulators."""
    path = os.path.abspath(path).replace("\\", "/")
    return "/mnt/%s%s" % (path[0].lower(), path[2:]) if os.name == "nt" else path


def shell(script, folder, name, limit):
    """Run a script in the shell of Linux; return its steps as {name: (status, seconds, GB)} and the counted cycles as {"cyclesN": number}."""
    path = os.path.join(folder, name + ".sh")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("LIMIT=%d\n" % limit + STEP + script)
    cmd = ["wsl.exe", "--", "bash", there(path)] if os.name == "nt" else ["bash", path]
    status, out, err = common.execute(cmd, folder, limit * 3 + 60)
    steps = {m[1]: (int(m[2]), float(m[3]), int(m[4]) / 1048576) for m in re.finditer(r"^STEP (\w+) (\d+) ([\d.]+) (\d+)", out.replace("\0", ""), re.M)}
    steps.update({"cycles" + m[1]: int(m[2]) for m in re.finditer(r"^CYCLES (\d+) (\d+)", out.replace("\0", ""), re.M)})
    return steps, status


def program(tool, name):
    folder = os.environ.get("LVDSIM_VALIDATION_" + tool.upper())
    return shlex.quote(folder.rstrip("/") + "/" + name) if folder else name


def available(work):
    """The simulators which can be started, with their versions."""
    script = "V=$(%s --version 2>/dev/null | head -n 1); echo \"verilator|$V\"\n" % program("verilator", "verilator")
    script += "V=$(%s -V 2>/dev/null | head -n 1); echo \"icarus|$V\"\n" % program("icarus", "iverilog")
    path = os.path.join(work, "tools.sh")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(script)
    cmd = ["wsl.exe", "--", "bash", there(path)] if os.name == "nt" else ["bash", path]
    try:
        _, out, _ = common.execute(cmd, work, 60)
    except OSError:
        return {}
    pairs = [line.split("|", 1) for line in out.replace("\0", "").splitlines() if "|" in line]
    return {name: version.strip() for name, version in pairs if version.strip()}


def build_folder(work_there):
    """Files of the other simulators go to a file system of Linux, which is much faster than a mounted one."""
    return "B=${TMPDIR:-/tmp}/lvdsim-compare-%d/%s\nmkdir -p $B && cd $B || exit 9\n" % (os.getpid(), work_there)


def script_verilator(c, src, tests, jobs):
    q = shlex.quote
    cmd = [program("verilator", "verilator"), "--cc", "--exe", "--main", "--timing", "--build", "-j", str(jobs), "-O3", "-Wno-fatal", "--prefix",
           "Vsim", "--top-module", c["top"], "-CFLAGS", "-O2"]
    cmd += [q("+define+%s=%s" % (k, "" if v is None else v)) for k, v in dict(c["defines"], __RTLMETER_MAIN_CLOCK=c["clock"]).items()]
    cmd += [q("+incdir+" + there(p)) for p in sorted({os.path.dirname(f) for f in c["includes"]} | {os.path.join(src, "rtl")})]
    for p in sorted({os.path.dirname(f) for f in c["cpp_includes"]}):
        cmd += ["-CFLAGS", q("-I" + there(p))]
    for k, v in c["cpp_defines"].items():
        cmd += ["-CFLAGS", q("-D%s=%s" % (k, v))]
    warnings = [q(a) for a in c["args"] if a.startswith("-Wno-")]
    cmd += [q(a) for a in c["args"] if not a.startswith("-Wno-")] + ["$W"]
    cmd += [q(there(f)) for f in run_rtlmeter.packages_first(c["sources"]) + [os.path.join(src, "rtl", "__rtlmeter_utils.sv")] + c["cpp"]]
    # A warning which this version does not know is an error
    text = "echo 'module empty; endmodule' > empty.v; W=\n"
    text += "for a in %s; do %s --lint-only $a empty.v > /dev/null 2>&1 && W=\"$W $a\"; done\n" % (" ".join(warnings), program("verilator", "verilator"))
    text += "step build " + " ".join(cmd) + " || { tail -n 5 build.log; exit; }\n"
    return text + run_steps(tests, "../obj_dir/Vsim")


def script_icarus(c, src, tests):
    q = shlex.quote
    cmd = [program("icarus", "iverilog"), "-g2012", "-gno-assertions", "-o", "sim.vvp", "-s", c["top"], "-s", "__rtlmeter_utils"]
    cmd += [q("-D%s=%s" % (k, "" if v is None else v)) for k, v in dict(c["defines"], __RTLMETER_MAIN_CLOCK=c["clock"]).items()]
    cmd += [q("-I" + there(p)) for p in sorted({os.path.dirname(f) for f in c["includes"]} | {os.path.join(src, "rtl")})]
    cmd += [q(there(f)) for f in run_rtlmeter.packages_first(c["sources"])] + ["utils.sv"]
    # The name of the top level is found without $root too, which this simulator does not accept in an event control
    text = "sed 's/[$]root[.]//' %s > utils.sv\n" % q(there(os.path.join(src, "rtl", "__rtlmeter_utils.sv")))
    return text + "step build " + " ".join(cmd) + " || { tail -n 5 build.log; exit; }\n" + run_steps(tests, program("icarus", "vvp") + " -n ../sim.vvp")


def run_steps(tests, command):
    text = ""
    for i, t in enumerate(tests):
        copy = "".join("cp %s . ; " % shlex.quote(there(f)) for f in t["files"])
        args = " ".join(shlex.quote(a) for a in t["args"])
        text += "mkdir -p r%d && cd r%d && { %sstep run%d %s %s; echo \"CYCLES %d $(cat _rtlmeter_cycles.txt 2>/dev/null)\"; cd ..; }\n" % (
            i, i, copy, i, command, args, i)
    return text


def compare(src, work, opt):
    """Every test which passed here and was selected; the results of this simulator are those of the last validation."""
    found = available(work)
    print("other simulators: " + (", ".join(found.values()) or "none"), flush=True)
    store = os.path.join(work, "results")
    lines = []
    for c in run_rtlmeter.configurations(src):
        tests, own = [], []
        for t in c["tests"]:
            path = os.path.join(store, re.sub(r"[^\w.-]", "_", t["name"]) + ".json")
            long = not t["cycles"] or t["cycles"] > run_rtlmeter.SHORT
            if common.selected(t["name"], opt) and (opt.long or not long) and os.path.exists(path):
                with open(path, encoding="utf-8") as f:
                    result = json.load(f)
                if result["outcome"] == PASS:
                    tests.append(t)
                    own.append(result["detail"])
        if not tests:
            continue
        folder = common.fresh(os.path.join(work, "compare", c["name"].replace(":", ".")))
        columns = {}
        for tool in [x for x in TOOLS if x in found]:
            script = build_folder("%s-%s" % (re.sub(r"\W", "_", c["name"]), tool))
            script += script_verilator(c, src, tests, opt.j) if tool == "verilator" else script_icarus(c, src, tests)
            script += "cp build.log %s 2>/dev/null\n" % shlex.quote(there(os.path.join(folder, tool + ".build.log")))
            columns[tool], _ = shell("set +e\n" + script.replace("exit; }", "cp build.log %s; exit; }" % shlex.quote(
                there(os.path.join(folder, tool + ".build.log")))), folder, tool, opt.limit or 3600)
        for i, (t, d) in enumerate(zip(tests, own)):
            line = "%-40s %10s | %8.1f %8.1f %5.1f" % (t["name"], d.get("cycles", "-"), d.get("analysis", 0) + d.get("setup", 0), d.get("run", 0), d.get("memory", 0))
            for tool in TOOLS:
                line += " | " + cell(columns.get(tool), i, d.get("cycles", 0), c["tolerance"])
            print("  " + line, flush=True)
            lines.append(line)
    head = "%-40s %10s | %-23s | %-23s | %-23s" % ("test", "cycles", "lvdsim", "verilator", "icarus")
    sub = "%-51s | %8s %8s %5s | %8s %8s %5s | %8s %8s %5s" % (("",) + ("build s", "run s", "GB") * 3)
    with open(os.path.join(work, "compare.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join([head, sub] + lines) + "\n")
    print("table in " + os.path.join(work, "compare.txt"))
    return True


def cell(steps, number, cycles, tolerance):
    if steps is None:
        return "%-23s" % "not installed"
    build = steps.get("build")
    if not build or build[0] == 124:
        return "%-23s" % "build stopped"
    if build[0]:
        return "%-23s" % "not accepted"
    run = steps.get("run%d" % number)
    if not run or run[0]:
        return "%8.1f %-14s" % (build[1], "too long" if run and run[0] == 124 else "failed")
    # Icarus Verilog does not write the number of cycles
    if abs(steps.get("cycles%d" % number, cycles) - cycles) > max(1, tolerance * cycles):
        return "%8.1f %-14s" % (build[1], "other result")
    # The memory is only known where the program "time" is installed
    return "%8.1f %8.1f %5s" % (build[1], run[1], "%.1f" % run[2] if run[2] else "-")
