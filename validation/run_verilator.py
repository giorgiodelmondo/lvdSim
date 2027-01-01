# SPDX-License-Identifier: GPL-3.0-or-later
"""Simulation tests of Verilator which are written only in SystemVerilog.

The description of a test is a Python script. It is read, never run: the calls with constant arguments say what is compiled.
The variables start at zero, as in Verilator.
A test passes if it prints "All Finished" and stops with $finish, and if its output is the expected one where there is a file for it."""
import ast
import os
import re
import shutil

import common
from common import CRASH, PASS, REFUSES, SKIP, TIMEOUT, WRONG

# Options which choose how Verilator works and do not change the result
NEUTRAL = re.compile(r"--?(?:binary|cc|exe|main|build|timing|stats|assert|assert-case|debug-check|no-debug-check|no-json-edit-nums|x-assign|x-initial|"
                     r"x-initial-edge|trace(?:-.*)?|no-trace-top|public.*|coverage.*|O\w*|f?no-.*|f.*|W.*|unroll-.*|inline-mult|output-.*|threads.*|savable|"
                     r"autoflush|comp-limit.*|converge-limit|reloop-limit|expand-limit|verilate-jobs|build-jobs|j|bbox-.*|report-unoptflat|prof-.*|"
                     r"skip-identical|gate-stmts|instr-count-dpi|if-depth|l2-name|no-l2name|relative-includes|MAKEFLAGS|sv|diagnostics.*|preproc-.*|"
                     r"runtime-debug|decoration|dump-.*|debugi?.*|no-order-clock-delay|quiet.*|vpi|hierarchical.*|structs-packed|waiver-.*)$")
WITH_VALUE = ("x-assign", "x-initial", "unroll-count", "unroll-stmts", "output-split", "output-split-cfuncs", "output-split-ctrace", "threads",
              "converge-limit", "reloop-limit", "expand-limit", "verilate-jobs", "build-jobs", "j", "trace-depth", "trace-threads", "trace-max-width",
              "trace-max-array", "inline-mult", "comp-limit-parens", "CFLAGS", "LDFLAGS", "MAKEFLAGS", "if-depth", "instr-count-dpi", "gate-stmts",
              "threads-dpi", "hierarchical-threads", "output-groups", "coverage-max-width", "trace-structs-depth", "hierarchical-params-file")


def constant(node):
    """Value of a constant expression, or None. The name of the test and its folder are known."""
    try:
        return ast.literal_eval(node)
    except ValueError:
        return None


def describe(path):
    """Calls of the script: {method: [keywords]} and the attributes it sets; None if it is not a plain list of calls."""
    with open(path, encoding="utf-8") as f:
        tree = ast.parse(f.read())
    calls, attrs = {}, {}
    for s in tree.body:
        if isinstance(s, ast.Expr) and isinstance(s.value, ast.Call) and isinstance(s.value.func, ast.Attribute):
            c = s.value
            kw = {k.arg: k.value for k in c.keywords}
            kw["args"] = c.args
            calls.setdefault(c.func.attr, []).append(kw)
        elif isinstance(s, ast.Assign) and isinstance(s.targets[0], ast.Attribute):
            attrs[s.targets[0].attr] = constant(s.value)
        elif isinstance(s, (ast.Import, ast.ImportFrom)) or (isinstance(s, ast.Expr) and isinstance(s.value, ast.Constant)):
            continue
        elif isinstance(s, ast.If):
            continue    # Is a tool missing? Or the variant for another simulator
        else:
            return None, None
    return calls, attrs


def options(flags):
    """Split the options into defines, parameters, top module and more files; the last value is the reason if one is not known."""
    out = dict(defines=[], params=[], files=[], top=None, plus=[])
    it = iter(" ".join(flags).split())
    for a in it:
        a = a.strip("'\"")
        name = a.lstrip("-+")
        if a.startswith("+define+"):
            out["defines"] += ["-D" + d for d in a[8:].split("+") if d]
        elif a.startswith("-D"):
            out["defines"].append(a)
        elif a.startswith("+incdir+"):
            out["files"].append("-I" + a[8:])
        elif re.match(r"-[Iy]$", a):
            out["files"].append("-I" + next(it, ""))
        elif a.startswith("-I"):
            out["files"].append(a)
        elif a.startswith("-G"):
            out["params"].append("-g" + a[2:])
        elif name in ("top-module", "top"):
            out["top"] = next(it, None)
        elif re.search(r"\.(?:v|sv|svh|vh)$", a) and a[0] not in "-+":
            out["files"].append(a)
        elif a[:1] == "-" and NEUTRAL.match(a):
            if name in WITH_VALUE:
                next(it, None)
        else:
            return out, a
    return out, None


TYPES = {"logic", "bit", "reg", "wire", "tri", "var", "integer", "int", "byte", "shortint", "longint", "string", "real", "signed", "unsigned"}


def inputs(text, top="t"):
    """The inputs of the top module which have one bit: the first is nearly always the clock."""
    found, on = [], True
    for line in text.splitlines():
        if re.match(r"\s*module\s+%s\b" % top, line):
            found, on = [], True
        elif re.match(r"\s*module\b", line):
            on = False
        m = on and re.match(r"\s*input\s*(?:logic|bit|reg|wire)?\s*([A-Za-z0-9_]+)", line)
        if m and m[1] not in TYPES:
            found.append(m[1])
        if re.match(r"\s*(?:function|task|endmodule)", line):
            on = False
    return list(dict.fromkeys(found))


def libraries(top, files):
    """Files of the modules which the sources use and do not contain: the name of the file is the one of the module."""
    known, found, todo = {os.path.splitext(os.path.basename(f))[0] for f in files}, [], list(files)
    while todo:
        with open(todo.pop(), encoding="utf-8", errors="replace") as f:
            text = re.sub(r"//[^\n]*|/\*.*?\*/", " ", f.read(), flags=re.S)
        for name in dict.fromkeys(re.findall(r"^\s*(t_\w+)\b", text, re.M)):
            path = next((p for p in (top + "/t/" + name + e for e in (".v", ".sv")) if os.path.exists(p)), None)
            if path and name not in known and not re.search(r"\b(?:module|interface)\s+%s\b" % name, text):
                known.add(name)
                found.append(path)
                todo.append(path)
    return found


SHELL = """`timescale 1ps/1ps
module top;
%s  %s %s (%s);
  initial begin
%s    #5;
    repeat (10000) begin
%s    end
    $display("validation: too many clocks");
    $finish;
  end
endmodule
"""


def shell(names, top="t", params=()):
    """Top module which drives the inputs, with a clock of 10 ps; the others stay at zero as in the C++ driver."""
    clocks = [n for n in names if n in ("clk", "fastclk")]
    body = "".join("      #5 %s = 1;\n      #5 %s = 0;\n" % (clocks[0], clocks[0]) for _ in range(1)) if clocks else "      #10;\n"
    unit = top + (" #(%s)" % ", ".join(".%s(%s)" % tuple(p[2:].split("=", 1)) for p in params) if params else "")
    return SHELL % ("".join("  bit %s = 0;\n" % n for n in names), unit, top, ", ".join(".%s(%s)" % (n, n) for n in names), "", body)


NOISE = re.compile(r"^- |^\[?\d*\]? ?-Info|^\*\* |^ {3,}\S.* at |^%(?:Warning|Error)|^\s*$|^ +(?:Always|Initial|File|Function|Task) ")


def run(src, work, opt):
    top = os.path.join(src, "test_regress").replace("\\", "/")
    nvc = common.simulator()

    def one(name):
        try:
            calls, attrs = describe(top + "/t/%s.py" % name)
        except SyntaxError:
            calls = None
        if calls is None or "compile" not in calls or "execute" not in calls or len(calls["compile"]) != 1:
            return SKIP, name, "not a plain simulation"
        c, x = calls["compile"][0], calls["execute"][0]
        scenarios = " ".join(str(constant(a)) for s in calls.get("scenarios", []) for a in s["args"])
        flags = []
        for k in ("verilator_flags2", "v_flags2", "v_flags", "verilator_flags"):
            if k in c:
                v = constant(c[k])
                if v is None:
                    return SKIP, name, "options are not constant"
                flags += v if isinstance(v, list) else [v]
        if not re.search(r"simulator|vlt", scenarios) or "fails" in c or "fails" in x:
            return SKIP, name, "not a plain simulation"
        o, unknown = options(flags)
        if unknown:
            return SKIP, name, "option " + unknown
        source = attrs.get("top_filename") or "t/%s.v" % name
        if not os.path.exists(top + "/" + source):
            source = source.replace(".v", ".sv")
        if not os.path.exists(top + "/" + source):
            return SKIP, name, "no source"
        with open(top + "/" + source, encoding="utf-8", errors="replace") as f:
            text = f.read()
        if "All Finished" not in text or re.search(r"\$c\d*\s*\(|\$c\s*\(|`verilator_config|`systemc", text) or "make_main" in c:
            return SKIP, name, "needs C++ or does not say that it is finished"
        d = os.path.join(work, "t", name)
        os.makedirs(os.path.join(d, "obj"), exist_ok=True)
        files, unit = [f if f.startswith("-") else top + "/" + f for f in o["files"]], o["top"]
        files = ["-I" + top + "/" + f[2:] if f.startswith("-I") and not os.path.isabs(f[2:]) else f for f in files]
        files += libraries(top, [top + "/" + source] + [f for f in files if f[0] != "-"])
        for ref in set(re.findall(r'"(t/[\w./-]+)"', text)):
            if os.path.isfile(top + "/" + ref):
                os.makedirs(d + "/t", exist_ok=True)
                shutil.copyfile(top + "/" + ref, d + "/" + ref)
        names, params = inputs(text, unit or "t"), o["params"]
        if re.search(r"^\s*module\s+(?:automatic\s+)?%s\b" % (unit or "t"), text, re.M):
            unit = unit or "t"
            if names:
                shell_name = "validation_top" if re.search(r"^\s*module\s+top\b", text, re.M) else "top"
                with open(d + "/top.sv", "w", encoding="utf-8", newline="\n") as f:
                    f.write(shell(names, unit, params).replace("module top;", "module %s;" % shell_name))
                files.append("./top.sv")
                params = []
                unit = shell_name
        if not unit:
            return SKIP, name, "top module not known"
        cmd = nvc + ["--work=lib", "--std=2008", "-a", "--single-unit", "--keywords=1800-2023", "--relaxed", "-I" + top + "/t", "-I" + top,
                     "-Iobj", "-DTEST_OBJ_DIR=obj", "-DTEST_DUMPFILE=obj/dump.vcd", *o["defines"], top + "/" + source, *files]
        status, out, err = common.execute(cmd, d, 60)
        log, stage, output = out + err, "analysis", ""
        if status == 0:
            plus = constant(x["all_run_flags"]) if "all_run_flags" in x else []
            plus = [p for a in plus or [] for p in a.split() if not p.startswith("+verilator+")]
            stage = "run"
            checks = ["--no-assertions"] if "--no-assert" in flags else []
            # Without --x-initial fast a test must accept any value at the start: X is tried where zero does not finish
            for init in (["--init-zero"], []):
                status, output, err = common.execute(nvc + ["--work=lib", "--std=2008", "-H", "256m", "-e", *init, *checks, "--jit", "--no-save", *params, unit,
                                                            "-r", unit, *plus], d, 60)
                log += output + err
                if status == TIMEOUT or common.crashed(status, log) or "All Finished" in output + err or "--x-initial fast" in " ".join(flags):
                    break
        with open(d + "/log.txt", "w", encoding="utf-8", newline="\n") as f:
            f.write(log)
        message = common.first_error(log)
        if common.crashed(status, log):
            return CRASH, name, message
        if status == TIMEOUT:
            return TIMEOUT, name, stage
        if stage == "analysis":
            return REFUSES, name, message
        if "All Finished" not in output + err:
            sorry = re.search(r"^\*\* (?:Error|Fatal|Warning): .*(?:sorry|not supported).*$", log, re.M)
            return (REFUSES, name, sorry[0][:160]) if sorry else (WRONG, name, message or "did not finish")
        gold = top + "/t/%s.out" % name
        if "expect_filename" in x and os.path.exists(gold):
            with open(gold, encoding="utf-8", errors="replace") as f:
                want = [l.rstrip() for l in f if not NOISE.match(l)]
            if want and want[0].startswith("$version"):    # a waveform, not the output
                return PASS, name, ""
            have = [l.rstrip() for l in output.splitlines() if not NOISE.match(l)]
            for i in range(max(len(want), len(have))):
                w, h = (y[i] if i < len(y) else "<end>" for y in (want, have))
                if w != h:
                    return WRONG, name, "line %d: want %r have %r" % (i + 1, w[:60], h[:60])
        return PASS, name, ""

    names = sorted(f[:-3] for f in os.listdir(top + "/t") if f.startswith("t_") and f.endswith(".py"))
    return common.run_all([n for n in names if re.search(opt.filter, n)], one, opt.j)
