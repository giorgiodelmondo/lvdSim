#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Validation of the simulator with public test collections.

  validate.py fetch [name...]          download each collection at the commit in collections.txt and apply our patches
  validate.py run [options] [name...]  run the collections and compare with validation/expected
  validate.py compare [options]        run the tests of rtlmeter which passed with Verilator and Icarus too and compare the times

The sources are never stored in this repository: they stay in the folder given with --dir (default build/validation).
"""
import argparse
import importlib
import os
import subprocess
import sys

import common


def collections():
    table = {}
    with open(os.path.join(common.HERE, "collections.txt"), encoding="utf-8") as f:
        for line in f:
            if line.strip() and not line.startswith("#"):
                name, url, commit, parts = [p.strip() for p in line.split("|")]
                table[name] = (url, commit, parts.split())
    return table


def git(folder, *args):
    subprocess.run(["git", "-C", folder, "-c", "core.autocrlf=false", *args], check=True, stdin=subprocess.DEVNULL)


def fetch(base, name, url, commit, parts):
    """Get one commit without history. The stamp holds the commit and the patches, so a change of either is noticed."""
    dest = os.path.join(base, "src", name)
    folder = os.path.join(common.HERE, "patches", name)
    patches = [os.path.join(folder, p) for p in sorted(os.listdir(folder))] if os.path.isdir(folder) else []
    want = commit + "".join("\n%s %d" % (os.path.basename(p), os.path.getsize(p)) for p in patches)
    stamp = os.path.join(base, "src", name + ".stamp")
    if os.path.exists(stamp):
        with open(stamp, encoding="utf-8") as f:
            if f.read() == want:
                return dest
        raise SystemExit("%s holds another commit or other patches: move it aside and fetch again" % dest)
    if os.path.exists(dest):
        raise SystemExit("%s exists but was not fetched completely: move it aside and fetch again" % dest)
    print("fetching %s at %s" % (name, commit[:12]), flush=True)
    os.makedirs(dest)
    git(dest, "init", "-q")
    git(dest, "config", "core.autocrlf", "false")
    git(dest, "remote", "add", "origin", url)
    if parts:
        git(dest, "sparse-checkout", "set", *parts)
    git(dest, "fetch", "-q", "--depth", "1", "--filter=blob:none", "origin", commit)
    git(dest, "checkout", "-q", "FETCH_HEAD")
    for p in patches:
        git(dest, "apply", p)
    with open(stamp, "w", encoding="utf-8", newline="\n") as f:
        f.write(want)
    return dest


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("action", choices=["fetch", "run", "compare"])
    ap.add_argument("names", nargs="*")
    ap.add_argument("--dir", default=os.environ.get("LVDSIM_VALIDATION_DIR", os.path.join(common.ROOT, "build", "validation")))
    ap.add_argument("--filter", default="", help="regular expression on the test names")
    ap.add_argument("--long", action="store_true", help="include the long tests")
    ap.add_argument("--update", action="store_true", help="store the results as the expected ones")
    ap.add_argument("--resume", action="store_true", help="keep the results of the long tests already run with this simulator")
    ap.add_argument("--limit", type=int, default=0, help="seconds for one test in place of the usual limit")
    ap.add_argument("--memory", type=int, default=max(8, common.total_memory() * 3 // 4), help="GB for all the tests running together")
    ap.add_argument("-j", type=int, default=max(1, (os.cpu_count() or 4) // 2))
    args = ap.parse_args()
    base = os.path.abspath(args.dir)
    table = collections()
    runners = [n for n in table if os.path.exists(os.path.join(common.HERE, "run_" + n.replace("-", "_") + ".py"))]
    names = args.names or (list(table) if args.action == "fetch" else runners)
    for n in names:
        if n not in table:
            raise SystemExit("unknown collection %s; known: %s" % (n, " ".join(table)))
    if args.action == "compare":
        import compare
        src = fetch(base, "rtlmeter", *table["rtlmeter"])
        return 0 if compare.compare(src, os.path.join(base, "work", "rtlmeter"), args) else 1
    good = True
    for n in names:
        src = fetch(base, n, *table[n])
        if args.action == "run":
            work = os.path.join(base, "work", n)
            os.makedirs(work, exist_ok=True)
            runner = importlib.import_module("run_" + n.replace("-", "_"))
            for other in getattr(runner, "NEEDS", []):
                fetch(base, other, *table[other])
            results = runner.run(src, work, args)
            good &= common.report(n, results, work, bool(args.filter), args.update)
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main())
