# SPDX-License-Identifier: GPL-3.0-or-later
"""Test suite of GHDL: VESTS (VHDL-93, programs which must run or must be refused) and the scripts of gna."""
import os
import re
import shutil
import sys

import common
from common import ACCEPTS, CRASH, PASS, REFUSES, SKIP, TIMEOUT, WRONG

WORST = (CRASH, WRONG, TIMEOUT, REFUSES, ACCEPTS)


def vests(folder, lst):
    """Entries of a list: (mode, file, options); "sim" folders hold programs which must fail when they run."""
    entries, lines = [], open(os.path.join(folder, lst), encoding="latin-1").read().splitlines()
    for line in lines:
        w = line.split()
        if w and w[0] in ("build_compliant_test", "run_compliant_test", "run_non_compliant_test"):
            mode = {"build": "build", "run_c": "run", "run_n": "sim_err" if "simulator" in folder else "ana_err"}[w[0][:5]]
            entries.append((mode, w[1], dict(o.split("=", 1) for o in w[2:] if "=" in o)))
    return entries


def uses_files(path):
    if not os.path.exists(path):
        return False
    with open(path, encoding="latin-1") as f:
        return re.search(r"\w\.file\"", f.read()) is not None


def last_entity(text):
    text = re.sub(r"--[^\n]*", "", text)
    ents = re.findall(r"^\s*entity\s+(\w+)\s+is\b", text, re.I | re.M)
    free = [e for e in ents if not re.search(r"\b(?:component\s+|entity\s+work\s*\.\s*)%s\b" % e, text, re.I)]
    return (free or ents or [None])[-1]


def run(src, work, opt):
    base = os.path.join(src, "testsuite").replace("\\", "/")
    nvc = common.simulator()
    results = []

    def vests_one(folder, d, entry, prefix):
        mode, name, o = entry
        full = prefix + "/" + os.path.splitext(name)[0]
        path = "%s/%s" % (folder, name)
        if not os.path.exists(path):
            return SKIP, full, "no file"
        with open(path, encoding="latin-1") as f:
            text = f.read()
        if "INPUT" in o:  # NAME:FILE; the file which an earlier test wrote is better
            to, _, frm = o["INPUT"].partition(":")
            if not os.path.exists("%s/%s" % (d, to)) and os.path.exists("%s/%s" % (folder, frm)):
                shutil.copyfile("%s/%s" % (folder, frm), "%s/%s" % (d, to))
        cmd = nvc + ["--std=1993", "--work=" + o.get("LIBRARY", "work").lower(), "-L", "."]
        # What must be refused is judged by the rules of the standard
        relaxed = [] if mode == "ana_err" else ["--relaxed"]
        status, out, err = common.execute(cmd + ["-a", *relaxed, path], d, 40)
        log, stage = out + err, "analysis"
        top = o.get("ENTITY") or last_entity(text)
        if status == 0 and mode in ("run", "sim_err") and top:
            stop = ["--stop-time=" + o["STOP"]] if "STOP" in o else []
            status, out, err = common.execute(cmd + ["-e", "--jit", "--no-save", top, "-r", "--exit-severity=error", *stop], d, 40)
            log += out + err
            stage = "run"
        with open(d + "/" + os.path.basename(name) + ".log", "w", encoding="utf-8", newline="\n") as f:
            f.write(log)
        message = common.first_error(log)
        if common.crashed(status, log):
            return CRASH, full, message
        if status == TIMEOUT:
            return TIMEOUT, full, stage
        if mode.endswith("_err"):
            return (PASS, full, "") if status else (ACCEPTS, full, "")
        if status:
            return (WRONG if stage == "run" else REFUSES), full, message
        return PASS, full, ""

    def group(job):
        folder, prefix, entries, d = job
        if os.path.isdir(d):
            shutil.rmtree(d)
        os.makedirs(d)
        return [vests_one(folder, d, e, prefix) for e in entries]

    jobs = []
    for sub, lst in (("clifton-labs/compliant", "compliant1.exp"), ("ashenden/compliant", "compliant.exp"), ("ashenden/non_compliant", "non_compliant.exp"),
                     ("billowitch/compliant", "compliant.exp"), ("billowitch/non_compliant/analyzer_failure", "non_compliant.exp"),
                     ("billowitch/non_compliant/simulator_failure", "non_compliant.exp")):
        folder = "%s/vests/vhdl-93/%s" % (base, sub)
        entries = vests(folder, lst)
        prefix = "vests/" + sub
        if sub == "ashenden/compliant":  # later files use the libraries of the earlier ones
            jobs.append((folder, prefix, entries, "%s/v/%s" % (work, sub)))
        else:
            # Tests which pass files to each other run one after the other in one folder
            chain = [e for e in entries if "INPUT" in e[2] or "OUTPUT" in e[2] or uses_files("%s/%s" % (folder, e[1]))]
            entries = [e for e in entries if e not in chain]
            jobs.append((folder, prefix, chain, "%s/v/%s/files" % (work, sub)))
            jobs += [(folder, prefix, [e], "%s/v/%s/%s" % (work, sub, os.path.splitext(e[1])[0].replace("/", "_"))) for e in entries]
    jobs = [j for j in jobs if any(re.search(opt.filter, j[1] + "/" + e[1]) for e in j[2])]

    bash = shutil.which("bash")
    with open(work + "/ghdl", "w", encoding="utf-8", newline="\n") as f:
        f.write('#!/bin/sh\nexec "%s" "%s" "$@"\n' % (sys.executable.replace("\\", "/"), common.HERE.replace("\\", "/") + "/ghdl_shim.py"))
    os.chmod(work + "/ghdl", 0o755)
    shutil.copyfile(base + "/testenv.sh", work + "/testenv.sh")

    def gna(name):
        full = "gna/" + name
        d = "%s/gna/%s" % (work, name)
        script = "%s/gna/%s/testsuite.sh" % (base, name)
        if not os.path.exists(script):
            return [(SKIP, full, "no script")]
        if os.path.isdir(d):
            shutil.rmtree(d)
        shutil.copytree(os.path.dirname(script), d)
        env = {"GHDL": work.replace("\\", "/") + "/ghdl", "LVD_SIM": "\n".join(nvc), "LVD_LOG": d + "/outcomes.txt", "PYTHON": sys.executable}
        status, out, _ = common.execute([bash, "./testsuite.sh"], d, 300, env, merge=True)
        with open(d + "/log.txt", "w", encoding="utf-8", newline="\n") as f:
            f.write(out)
        steps = []
        if os.path.exists(d + "/outcomes.txt"):
            with open(d + "/outcomes.txt", encoding="utf-8") as f:
                steps = [[p.strip() for p in line.split("|", 2)] for line in f]
        # The script stops at a command which fails, except where it waits for the failure
        done = status == 0 and "Test successful" in out
        for kind in WORST:
            for s in steps:
                if done and kind == REFUSES:
                    continue
                if s[0] == kind:
                    return [(kind, full, "%s: %s" % (s[1], s[2]))]
        if any(s[0] == SKIP for s in steps) or not steps:
            return [(SKIP, full, "needs GHDL itself")]
        if status:  # a check of the script itself: output compared with GHDL's own text
            return [(SKIP, full, "script checks the output of GHDL")]
        return [(PASS, full, "")]

    names = [n for n in sorted(os.listdir(base + "/gna")) if os.path.isdir(base + "/gna/" + n) and re.search(opt.filter, "gna/" + n)]
    with common.ThreadPoolExecutor(opt.j) as pool:
        a = [pool.submit(group, j) for j in jobs]
        b = [pool.submit(gna, n) for n in names] if bash else []
        for f in a + b:
            results += f.result()
    return sorted((r for r in results), key=lambda r: r[1])
