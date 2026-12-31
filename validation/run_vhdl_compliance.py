# SPDX-License-Identifier: GPL-3.0-or-later
"""VHDL compliance tests: one test bench for each feature that VHDL-2008 and VHDL-2019 added; they need VUnit."""
import glob
import os
import re
import sys
import xml.etree.ElementTree as ElementTree

import common
from common import CRASH, PASS, REFUSES, TIMEOUT, WRONG

NEEDS = ["vunit"]
SYSTEM = [os.path.join(os.environ.get("SystemRoot", "C:\\Windows"), "System32")] if os.name == "nt" else ["/usr/bin", "/bin"]


def run(src, work, opt):
    vunit = os.path.join(os.path.dirname(src), NEEDS[0])
    nvc = common.simulator()
    out = common.fresh(os.path.join(work, "out"))
    env = {
        "VUNIT_SIMULATOR": "nvc",
        "NVC": os.path.basename(nvc[0]),
        # Only this simulator: VUnit looks for every other in the path
        "PATH": os.pathsep.join([os.path.dirname(os.path.abspath(nvc[0]))] + SYSTEM),
        "PYTHONDONTWRITEBYTECODE": "1",
        # Read by the test bench of the environment variables
        "VHDL_TEST": "hello world",
        "TOOL_NAME": "do not use this",
    }
    if "-L" in nvc:
        env["NVC_LIBPATH"] = nvc[nvc.index("-L") + 1]
    libraries = " ".join("vhdl_%s=%s" % (s, os.path.join(src, "vhdl_" + s, "*.vhd").replace("\\", "/")) for s in ("2008", "2019"))
    status, log, _ = common.execute([sys.executable, os.path.join(common.HERE, "vunit_main.py"), vunit, libraries, "--output-path", out + "/vunit",
                                     "--xunit-xml", out + "/results.xml", "--no-color", "-k", "-p", str(opt.j)], src, 1200, env, merge=True)
    with open(out + "/log.txt", "w", encoding="utf-8", newline="\n") as f:
        f.write(log)
    if status == TIMEOUT or not os.path.exists(out + "/results.xml"):
        raise SystemExit("VUnit stopped without results, see %s/log.txt" % out)
    results = []
    for case in ElementTree.parse(out + "/results.xml").getroot().iter("testcase"):
        name = "%s.%s" % (case.get("classname"), case.get("name"))
        text = "".join(e.text or "" for e in case.iter() if e.tag in ("system-out", "failure", "error"))
        if case.find("failure") is None and case.find("error") is None and case.find("skipped") is None:
            results.append((PASS, name, ""))
        elif common.crashed(0, text):
            results.append((CRASH, name, common.first_error(text)))
        elif "cannot find unit" in text or case.find("skipped") is not None:    # an error at analysis
            results.append((REFUSES, name, "analysis"))
        else:
            results.append((WRONG, name, common.first_error(text)))
    found = {r[1].split(".")[1].lower() for r in results}
    for path in sorted(glob.glob(src + "/vhdl_20*/tb_*.vhd")):    # not read by VUnit
        with open(path, encoding="latin-1") as f:
            names = [n.lower() for n in re.findall(r"^\s*entity\s+(tb_\w+)", f.read(), re.I | re.M)]
        if names and not found & set(names):
            results.append((REFUSES, "%s.%s" % (os.path.basename(os.path.dirname(path)), names[-1]), "no result"))
    return sorted((r for r in results if common.selected(r[1], opt)), key=lambda r: r[1])
