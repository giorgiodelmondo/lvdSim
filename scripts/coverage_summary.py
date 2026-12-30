#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Line, function and branch coverage of a build made with gcc --coverage.

usage: coverage_summary.py lvdsim|kernel BUILD_DIR [--files]

The counts of a line that is compiled into several programs are merged: it is covered when any of them ran it.
See docs/test-coverage.md for what the figures include.
"""
import collections
import concurrent.futures
import json
import os
import subprocess
import sys

GROUPS = {
    "lvdsim": [("libwave", ("libwave/src/", "libwave/include/")), ("tools", ("tools/src/",)), ("GUI", ("gui/",))],
    "kernel": [("kernel", ("src/",))],
}
# Printing of internal structures for debugging the simulator itself, and the generated scanner.
DUMP_FILES = ("mir-dump.c", "vlog-dump.c", "src/dump.c", "jit-dump.c", "vhpi-str.c", "vpi-str.c", "psl-dump.c",
              "src/lexer.c")


def relative(kind, path):
    """Path of a source from the root of its tree, None for files that do not count."""
    if path.startswith("/usr/"):
        return None
    if kind == "kernel":
        i = path.rfind("/src/")
        return path[i + 1:] if i >= 0 else path if path.startswith("src/") else None
    if "/tests/" in path or "/bench/" in path or "autogen" in path or "/_deps/" in path:
        return None
    hits = [path.rfind(top) for top in ("/libwave/src/", "/libwave/include/", "/tools/src/", "/gui/")]
    return path[max(hits) + 1:] if max(hits) >= 0 else None


def gcov(build, data):
    r = subprocess.run(["gcov", "--json-format", "--stdout", "-b", data], capture_output=True, cwd=build)
    return [json.loads(line) for line in r.stdout.decode().splitlines() if line.strip()]


def percent(hit, total):
    return "%d of %d, %.1f %%" % (hit, total, 100 * hit / total if total else 0)


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in GROUPS:
        sys.exit(__doc__)
    kind, build = sys.argv[1], os.path.abspath(sys.argv[2])
    lines, owner = collections.defaultdict(dict), collections.defaultdict(dict)
    functions, branches = collections.defaultdict(dict), collections.defaultdict(dict)
    data = [os.path.join(d, f) for d, _, names in os.walk(build) for f in names if f.endswith(".gcda")]
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        for documents in pool.map(lambda f: gcov(build, f), data):
            for x in (x for d in documents for x in d["files"]):
                p = relative(kind, x["file"])
                if p is None:
                    continue
                for line in x["lines"]:
                    n = line["line_number"]
                    lines[p][n] = max(lines[p].get(n, 0), line["count"])
                    owner[p][n] = line.get("function_name", "")
                    for k, b in enumerate(line.get("branches", [])):
                        branches[p][n, k] = max(branches[p].get((n, k), 0), b["count"])
                for f in x["functions"]:
                    functions[p][f["name"]] = max(functions[p].get(f["name"], 0), f["execution_count"])

    def report(title, chosen, keep=lambda p, n: True):
        def count(table, line_of):
            values = [v > 0 for p in chosen for k, v in table[p].items() if keep(p, line_of(k))]
            return sum(values), len(values)
        print(title)
        print("  lines:     " + percent(*count(lines, lambda k: k)))
        print("  branches:  " + percent(*count(branches, lambda k: k[0])))

    for title, tops in GROUPS[kind]:
        report(title, [p for p in lines if p.startswith(tops)])
    if kind == "kernel":
        report("kernel without the printing of internal structures",
               [p for p in lines if not p.endswith(DUMP_FILES)], lambda p, n: "dump" not in owner[p].get(n, ""))
    else:
        report("all", list(lines))
    ran = [v > 0 for p in functions for v in functions[p].values()]
    print("functions:   " + percent(sum(ran), len(ran)))
    if "--files" in sys.argv:
        for missed, p in sorted(((sum(v == 0 for v in lines[p].values()), p) for p in lines), reverse=True):
            print("%5d of %5d lines not run  %s" % (missed, len(lines[p]), p))


main()
