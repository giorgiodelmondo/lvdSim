# SPDX-License-Identifier: GPL-3.0-or-later
"""Test suite of Icarus Verilog: the lists regress-vvp (JSON descriptions), regress-vlg and regress-sv."""
import json
import os
import re
import shutil

import common
from common import ACCEPTS, CRASH, PASS, REFUSES, SKIP, TIMEOUT, WRONG

# Options which ask for something outside the language: the synthesiser, Verilog-AMS, translation to other formats
FOREIGN = ("-S", "-gverilog-ams", "-gicarus-misc", "-gxtypes", "-tvlog95", "-E", "-tsizer")
KEYWORDS = {"-g1995": "1364-1995", "-g2001": "1364-2001", "-g2001-noconfig": "1364-2001-noconfig", "-g2005": "1364-2005",
            "-g2005-sv": "1800-2005", "-g2009": "1800-2009", "-g2012": "1800-2012", "-g2017": "1800-2017", "-g2023": "1800-2023"}


def read_list(path):
    """Lines of a list file, a backslash joins two of them; the first entry of a name wins."""
    with open(path, encoding="utf-8") as f:
        text = f.read().replace("\\\n", " ")
    seen = {}
    for line in text.splitlines():
        fields = line.split("#")[0].split()
        if len(fields) >= 2 and ":" not in fields[0]:
            seen.setdefault(fields[0], fields)
    return seen


def tests(src):
    top = os.path.join(src, "ivtest")
    found = {}
    for name, fields in read_list(os.path.join(top, "regress-vvp.list")).items():
        with open(os.path.join(top, fields[1]), encoding="utf-8") as f:
            d = json.load(f)
        gold = d.get("gold")
        found[name] = dict(name=name, kind=d["type"], source="ivltests/" + d["source"], args=d.get("iverilog-args", []),
                           plus=d.get("vvp-args-extended", []), gold="gold/%s-vvp-stdout.gold" % gold if gold else None,
                           vpi=bool(d.get("vpi-sources")), diff=None, unordered=False)
    for lst in ("regress-vlg.list", "regress-sv.list"):
        for name, fields in read_list(os.path.join(top, lst)).items():
            if name in found or len(fields) < 3:
                continue
            kind, *args = fields[1].split(",")
            t = dict(name=name, kind=kind, source="%s/%s.v" % (fields[2], name), args=[a for a in args if a and a[0] != "+"],
                     plus=[a for a in args if a.startswith("+")], gold=None, vpi=False, diff=None, unordered=False)
            for extra in fields[3:]:
                key, _, value = extra.partition("=")
                if key == "gold" or key == "unordered":
                    t["gold"], t["unordered"] = "gold/" + value, key == "unordered"
                elif key == "diff":
                    t["diff"] = value.split(":")
                elif not value:
                    t["args"] += ["-s", key]
            found[name] = t
    return list(found.values())


def included(text, folders):
    """The text with the files it includes."""
    def read(m):
        for d in folders:
            if os.path.isfile(d + "/" + m[1]):
                with open(d + "/" + m[1], encoding="latin-1") as f:
                    return included(f.read(), folders)
        return m[0]
    return re.sub(r'^\s*`include\s+"([^"]+)"', read, text, flags=re.M)


def nested(text):
    """Names of the modules which are declared inside another one."""
    depth, found = 0, set()
    for m in re.finditer(r"\b(?:(endmodule|endprogram)\b|(?<!extern )(?:module|macromodule|program)\s+(?:automatic\s+|static\s+)?(\w+))", text):
        if m[1]:
            depth -= 1
        else:
            if depth > 0:
                found.add(m[2])
            depth += 1
    return found if depth == 0 else set()


def roots(text):
    """Modules which no other module instantiates, as Icarus picks its top level modules."""
    text = re.sub(r"//[^\n]*|/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r'"(?:\\.|[^"\\\n])*"', '""', text)
    mods = re.findall(r"^\s*(?:\(\*.*?\*\)\s*)*(?:module|macromodule|program)\s+(?:automatic\s+|static\s+)?(\w+|\\\S+)", text, re.M)
    used = {m for m in mods if re.search(r"(?<![\w$.])%s(?:\s*#\s*(?:\(|\d)|\s+\w+\s*(?:\[[^;]*?\]\s*)*\(|\s+\\\S+\s*\()" % re.escape(m),
                                         re.sub(r"\b(?:module|macromodule|program|endmodule\s*:)\s+(?:automatic\s+|static\s+)?%s\b" % re.escape(m), " ", text))}
    used |= nested(text)
    # A module with a parameter without default is no top level module, 1800 6.20.1
    used |= {m for m in mods if re.search(r"\bmodule\s+%s\s*#\s*\(\s*parameter\s+\w+\s*[,)]" % re.escape(m), text)}
    return [m + " " * m.startswith("\\") for m in dict.fromkeys(mods) if m not in used]


def library(folder, text):
    """Files of a library folder which hold the modules that the text uses."""
    found, todo = [], [text]
    while todo:
        for name in dict.fromkeys(re.findall(r"^\s*(\w+)\b", todo.pop(), re.M)):
            path = "%s/%s.v" % (folder, name)
            if os.path.isfile(path) and path not in found:
                found.append(path)
                with open(path, encoding="latin-1") as f:
                    todo.append(f.read())
    return found


# Messages of the two simulators themselves; only the output of the test is compared
NOISE = re.compile(r"\$finish(?:\(\d\))? called at|\$stop(?:\(\d\))? called at|^(?:VCD|LXT2?|FST) (?:info|warning|Error)|^\*\* |^\s+(?:File|Procedure|Always procedure|Initial procedure|Task|Function) |"
                   r"^(?:SDF )?(?:WARNING|ERROR|SORRY|INFO|FATAL): |^\s+: |^(?:\./)?(?:ivltests|contrib)/\S+:\d+:? *(?:vvp.tgt )?(?:sorry|warning|error|:)", re.I)


def lines(text):
    """Output without the messages of the simulators themselves."""
    return [l.rstrip().replace("validation_wrapper.", "") for l in text.splitlines() if not NOISE.search(l)]


def run(src, work, opt):
    top = os.path.join(src, "ivtest").replace("\\", "/")
    nvc = common.simulator()

    def one(t):
        name = t["name"]
        path = top + "/" + t["source"]
        if t["kind"] == "NI" or t["vpi"] or any(a in FOREIGN or a.startswith("-f") for a in t["args"]) or not os.path.exists(path):
            return SKIP, name, "not for us"
        d = os.path.join(work, "t", name)
        os.makedirs(d, exist_ok=True)
        # The tests read and write files below their own folder, so each gets the names it expects
        for sub in ("work", "log", os.path.dirname(t["source"])):
            os.makedirs(os.path.join(d, sub), exist_ok=True)
        shutil.copyfile(path, os.path.join(d, t["source"]))
        with open(path, encoding="latin-1") as f:
            text = f.read()
        for ref in set(re.findall(r'"(?:\./)?((?:ivltests|contrib)/[\w./-]+)"', text)):
            if os.path.isfile(top + "/" + ref):
                shutil.copyfile(top + "/" + ref, os.path.join(d, ref))
        # Without an option Icarus reads Verilog-2005 with the type logic
        opts, extra, more, tops, vers = [], [], [], [], "1800-2005" if re.search(r"^\s*logic\b", text, re.M) else "1364-2005"
        args = iter(t["args"])
        for a in args:
            if a in KEYWORDS:
                vers = KEYWORDS[a]
            elif a == "-s":
                tops.append(next(args))
            elif a.startswith("-s"):
                tops.append(a[2:])
            elif a.startswith(("-D", "-I")):
                opts.append(a.replace("-I", "-I" + top + "/") if a[1] == "I" else a)
            elif a.startswith("-y"):
                lib = top + "/" + a[2:]
                more += [f for f in library(lib, text) if f != path]
            elif re.search(r"\.s?v$", a) and a[0] != "-":
                more.append(top + "/" + a)
            elif a.startswith("-P"):
                extra += ["-g", a[2:].split(".", 1)[-1]]
        if "-gspecify" not in t["args"]:
            extra_e = ["--no-specify"]
        else:
            extra_e = []
        if "-gno-assertions" in t["args"]:
            extra_e.append("--no-assertions")
        unit = [] if "-u" in t["args"] else ["--single-unit"]
        cmd = nvc + ["--work=lib", "--std=2008", "-a", "--keywords=" + vers, "-I" + top + "/ivltests", "-I" + top, *unit, *opts, "./" + t["source"], *more]
        # A design with several top modules gets a wrapper
        tops = tops or roots(included(text, [top, top + "/ivltests"]))
        if len(tops) > 1:
            with open(d + "/wrap.sv", "w", encoding="latin-1", newline="\n") as f:
                f.write("module validation_wrapper;\n" + "".join("  %s %s ();\n" % (m, m) for m in tops) + "endmodule\n")
            cmd.append(d + "/wrap.sv")
            tops = ["validation_wrapper"]
        status, out, err = common.execute(cmd, d, 60)
        log = out + err
        text_out = ""
        if status == 0 and tops:
            status, out, err = common.execute(nvc + ["--work=lib", "--std=2008", "-e", *extra_e, *extra, tops[0]], d, 60)
            log += out + err
        stage = "analysis" if not tops or status else "run"
        # Some errors are found when the design is loaded
        if status == 0 and tops and t["kind"] not in ("CO", "CN"):
            plus = [p for p in t["plus"] if p[0] == "+"]
            status, text_out, err = common.execute(nvc + ["--work=lib", "--std=2008", "-r", "--stop-delta=1000000", tops[0], *plus], d, 10 if t["kind"] == "CE" else 60)
            log += text_out + err
        with open(d + "/log.txt", "w", encoding="utf-8", newline="\n") as f:
            f.write(log)
        message = common.first_error(log)
        if common.crashed(status, log):
            return CRASH, name, message
        if status == TIMEOUT:
            return (ACCEPTS, name, "") if stage == "run" and t["kind"] == "CE" else (TIMEOUT, name, stage)
        if t["kind"] == "CE":
            return (PASS, name, "") if status else (ACCEPTS, name, "")
        if stage == "analysis" and status:
            return REFUSES, name, message
        if t["kind"] in ("CO", "CN"):
            return PASS, name, ""
        if t["kind"] == "RE":
            return (PASS, name, "") if status else (WRONG, name, "no error at run time")
        if t["diff"]:
            a, b = (os.path.join(d, p) if os.path.exists(os.path.join(d, p)) else os.path.join(top, p) for p in t["diff"][:2])
            try:
                with open(a, "rb") as f, open(b, "rb") as g:
                    skip = int(t["diff"][2]) if len(t["diff"]) > 2 and t["diff"][2] else 0
                    same = f.read().splitlines()[skip:] == g.read().splitlines()[skip:]
            except OSError as e:
                return WRONG, name, "file not written: " + os.path.basename(str(e.filename))
            return (PASS, name, "") if same else (WRONG, name, "written file differs")
        if t["gold"]:
            gold = top + "/" + t["gold"]
            want = lines(open(gold, encoding="latin-1").read()) if os.path.exists(gold) else []
            have = lines(text_out)
            if t["unordered"]:
                want, have = sorted(want), sorted(have)
            if want == have:
                return PASS, name, ""
            for i in range(max(len(want), len(have))):
                w, h = (x[i] if i < len(x) else "<end>" for x in (want, have))
                if w != h:
                    return WRONG, name, "line %d: want %r have %r" % (i + 1, w[:60], h[:60])
        if re.search(r"^\s*PASSED\s*$", text_out, re.M | re.I):
            return PASS, name, ""
        return (PASS if t["kind"] == "EF" else WRONG), name, message or "no PASSED"

    todo = [t for t in tests(src) if re.search(opt.filter, t["name"])]
    return common.run_all(todo, one, opt.j)
