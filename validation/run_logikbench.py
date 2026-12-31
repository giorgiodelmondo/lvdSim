# SPDX-License-Identifier: GPL-3.0-or-later
"""LogikBench: 250 designs for synthesis. Those with a testbench are simulated, the others are elaborated and started."""
import json
import os
import subprocess
import sys

import common
from common import CRASH, PASS, REFUSES, SKIP, TIMEOUT, WRONG


def run(src, work, opt):
    text = subprocess.run([sys.executable, os.path.join(common.HERE, "logikbench_list.py"), src], check=True, capture_output=True,
                          stdin=subprocess.DEVNULL).stdout
    designs = [d for d in json.loads(text) if common.selected(d["name"], opt)]
    nvc = common.simulator()
    slots = common.MemorySlots(opt.memory)

    def one(d):
        name = d["name"]
        if d["error"] or "rtl" not in d:
            return SKIP, name, d["error"] or "no source"
        rtl, bench = d["rtl"], d.get("testbench")
        if rtl["missing"]:
            return SKIP, name, "needs a library of cells"
        sets = [rtl] + ([bench] if bench else [])
        files = [f for s in sets for f in s["files"]]
        lost = [f for f in files if not os.path.exists(f)]
        if lost:
            return SKIP, name, "no file " + os.path.basename(lost[0])
        folder = common.fresh(os.path.join(work, "t", name.replace("/", "_")))
        cmd = nvc + ["--std=2008", "--work=lib", "-M", "8g", "-H", "512m"]
        flags = ["-D" + x for s in sets for x in s["defines"]] + ["-I" + x for s in sets for x in s["dirs"]]
        flags += ["-I" + x for x in dict.fromkeys(os.path.dirname(f) for f in files)]
        large = name.startswith("large/")
        limit = opt.limit or (600 if large else 120)
        with slots.take(8 if large else 2):
            with open(os.path.join(folder, "files.txt"), "w", encoding="utf-8", newline="\n") as f:
                f.write("".join(x + "\n" for x in files))
            status, out, err = common.execute(cmd + ["-a", "--relaxed", "--single-unit", *flags, "-f", "files.txt"], folder, limit)
            log, stage = out + err, "analysis"
            if status == 0:
                top = (bench or rtl)["top"]
                params = ["-g%s=%s" % p for p in (bench or rtl)["params"].items()]
                stop = [] if bench else ["--stop-time=1ns"]
                status, out, err = common.execute(cmd + ["-e", "--jit", "--no-save", *params, top, "-r", *stop], folder, limit)
                log, stage = log + out + err, "run"
        with open(os.path.join(folder, "log.txt"), "w", encoding="utf-8", newline="\n") as f:
            f.write(log)
        message = common.first_error(log)
        if common.crashed(status, log):
            return CRASH, name, message
        if status == TIMEOUT:
            return TIMEOUT, name, stage
        if status and (stage == "analysis" or "(init)" in message):
            return REFUSES, name, message
        if status or (bench and ("PASS" not in log or "FAIL" in log)):
            return WRONG, name, message or next((line for line in log.splitlines() if "FAIL" in line), "no result")[:160]
        return PASS, name, "simulated" if bench else "elaborated"

    return common.run_all(designs, one, opt.j)
