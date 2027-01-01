#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stands in for the ghdl command in the GHDL test scripts: translates a call to the simulator and logs the outcome.

Environment: LVD_SIM (command, one word per line), LVD_LOG (outcomes). The call returns what the script waits for even when
the outcome is not the expected one, so that the rest of the script runs too; the log keeps the truth."""
import os
import re
import shutil
import sys

import common

STD = {"87": "1993", "93": "1993", "93c": "1993", "00": "2000", "02": "2002", "08": "2008", "19": "2019"}
SKIPPED = 77


def main():
    args = sys.argv[1:]
    nvc = os.environ["LVD_SIM"].split("\n")
    log = open(os.environ["LVD_LOG"], "a", encoding="utf-8", newline="\n")
    mode = args[0] if args else ""

    def end(outcome, detail, status):
        log.write("%s | %s | %s\n" % (outcome, " ".join(args), detail))
        sys.exit(status)

    if mode in ("--version", "version"):
        print("lvdsim validation")
        sys.exit(0)
    if any(a.startswith("--has-feature") for a in args):
        sys.exit(1)
    norun = level = False
    std, work, psl, relaxed, expect, units = "1993", "work", False, False, False, []
    glob, elab, sim, libs = [], [], [], ["-L", "."]
    for a in args[1:]:
        if a.startswith("--std="):
            std = STD.get(a[6:], "2008")
            relaxed = relaxed or a[6:] == "93c"
        elif a.startswith("--work="):
            work = a[7:].lower()
        elif a.startswith("-P"):
            libs += ["-L", a[2:]]
        elif a == "-fpsl":
            psl = True
        elif a == "--expect-failure":
            expect = True
        elif a == "-frelaxed":
            relaxed = True
        elif a == "-o":
            end(common.SKIP, "option of GHDL", SKIPPED)
        elif a.startswith("--stop-time="):
            m = re.fullmatch(r"(\d+)\s*([a-z]+)", a[12:])
            sim.append("--stop-time=" + (m.group(1) + m.group(2) if m else a[12:]))
        elif a.startswith("--assert-level="):
            level = True
            sim.append("--exit-severity=" + a[15:])
        elif a == "--no-run":
            norun = True
        elif a.startswith("--ieee-asserts=disable"):
            glob.append("--ieee-warnings=off-at-0" if a.endswith("at-0") else "--ieee-warnings=off")
        elif a.startswith("--stop-delta="):
            sim.append(a)
        elif re.match(r"-g\w+=", a):
            elab += ["-g", a[2:]]
        elif a in ("-c", "-m", "-i") or a.startswith(("--vpi", "--vhpi", "--wave", "--vcd", "--fst", "--dump", "--disp", "--coverage", "-ftest-coverage", "--psl-report",
                         "--reprint", "--read-wave", "--write-wave", "--warn-reserved", "--xref", "--time-resolution", "--help", "-Wl,", "-Werror")):
            end(common.SKIP, "option of GHDL", SKIPPED)
        elif a[:1] not in ("-", "+"):
            units.append(a)
    if mode == "--remove":
        for d in (work, work + "." + STD.get("08", "")):
            if os.path.isdir(d) and os.path.exists(os.path.join(d, "_NVC_LIB")):
                shutil.rmtree(d)
        sys.exit(0)
    if mode not in ("-a", "-e", "-r", "--elab-run"):
        end(common.SKIP, "command of GHDL", SKIPPED)
    if not level:  # GHDL only stops, with a status, at severity failure
        sim.append("--exit-severity=failure")
    base = nvc + ["-H", "256m"] + glob + ["--std=" + std, "--work=" + work] + libs
    cmds = []
    if mode == "-a":
        # What must be refused is judged by the rules of the standard
        cmds.append(base + ["-a"] + (["--psl"] if psl else []) + ["--relaxed"] * (relaxed or not expect) + units)
    else:
        top = units[0] + ("-" + units[1] if len(units) > 1 else "")
        if mode != "-r" or elab:
            cmds.append(base + ["-e", "--jit"] + elab + [top])
        if mode != "-e" and not norun:
            cmds.append(base + ["-r"] + sim + [top])
    text = ""
    for c in cmds:
        status, out, err = common.execute(c, ".", 40)
        text += out + err
        sys.stdout.write(out)
        sys.stderr.write(err)
        if status:
            break
    where = "analysis" if mode == "-a" else "elaboration" if c is cmds[0] and (mode != "-r" or elab) else "run"
    if common.crashed(status, text):
        end(common.CRASH, common.first_error(text), 1)
    if status == common.TIMEOUT:
        end(common.TIMEOUT, where, 1)
    if expect:
        end(common.PASS if status else common.ACCEPTS, where, 0)
    if status:
        end(common.WRONG if where == "run" else common.REFUSES, common.first_error(text), 1)
    end(common.PASS, "", 0)


if __name__ == "__main__":
    main()
