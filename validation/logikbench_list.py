# SPDX-License-Identifier: GPL-3.0-or-later
"""List the designs of LogikBench as JSON: files, macros, parameters and top module of each.

The collection describes its designs with classes for a build tool which is not needed here: this program has the few functions that
they use. It runs in a process of its own, with the folder of the collection as argument."""
import contextlib
import glob
import importlib
import importlib.abc
import importlib.machinery
import json
import os
import sys
import types


class Design:
    def __init__(self, name):
        self.name, self.roots, self.sets = name, {}, {}
        self.root = self.fileset = None

    def get(self, fileset):
        fileset = fileset or self.fileset or "rtl"
        return self.sets.setdefault(fileset, {"files": [], "dirs": [], "defines": [], "params": {}, "top": None, "depends": []})

    def locate(self, item, dataroot):
        folder = self.roots.get(dataroot or self.root) or next(iter(self.roots.values()), "")
        return os.path.join(folder, item).replace("\\", "/")

    def set_dataroot(self, name, path, *_, **__):
        self.roots[name] = path

    @contextlib.contextmanager
    def active_dataroot(self, name):
        old, self.root = self.root, name
        yield
        self.root = old

    @contextlib.contextmanager
    def active_fileset(self, name):
        old, self.fileset = self.fileset, name
        yield
        self.fileset = old

    def add_file(self, item, fileset=None, dataroot=None, **_):
        for i in item if isinstance(item, (list, tuple)) else [item]:
            self.get(fileset)["files"].append(self.locate(i, dataroot))

    def add_idir(self, item, fileset=None, dataroot=None, **_):
        for i in item if isinstance(item, (list, tuple)) else [item]:
            self.get(fileset)["dirs"].append(self.locate(i, dataroot))

    def add_define(self, item, fileset=None, **_):
        self.get(fileset)["defines"].append(item)

    def set_param(self, name, value, fileset=None, **_):
        self.get(fileset)["params"][name] = str(value)

    def set_topmodule(self, name, fileset=None, **_):
        self.get(fileset)["top"] = name

    def add_depfileset(self, design, depfileset=None, fileset=None, **_):
        self.get(fileset)["depends"].append((design, depfileset or "rtl"))


class Missing(Design):
    """A design of a library which is not part of the collection."""

    def __init__(self, *_, **__):
        super().__init__("missing")


class Library(importlib.abc.MetaPathFinder, importlib.abc.Loader):
    """Every module of the library of cells which some of the designs use."""

    def find_spec(self, name, path, target=None):
        return importlib.machinery.ModuleSpec(name, self, is_package=True) if name.split(".")[0] == "lambdalib" else None

    def create_module(self, spec):
        return None

    def exec_module(self, module):
        module.__getattr__ = lambda name: Missing


def flatten(design, fileset, out):
    if isinstance(design, Missing):
        out["missing"] = True
    s = design.get(fileset)
    for other, name in s["depends"]:
        flatten(other, name, out)
    for key in ("files", "dirs", "defines"):
        out[key] += [i for i in s[key] if i not in out[key]]
    return out


def main(root):
    sys.path.insert(0, root)
    tool = types.ModuleType("siliconcompiler")
    tool.Design = Design
    tool.__getattr__ = lambda name: Design
    sys.modules["siliconcompiler"] = tool
    sys.meta_path.insert(0, Library())
    base = os.path.join(root, "logikbench", "benchmarks")
    for name, path in (("logikbench", os.path.join(root, "logikbench")), ("logikbench.benchmarks", base)):
        package = types.ModuleType(name)    # without the code of the application
        package.__path__ = [path]
        sys.modules[name] = package
    designs = []
    for path in sorted(glob.glob(os.path.join(base, "*", "*", "*.py"))):
        folder, file = os.path.split(path)
        group, name = folder.replace("\\", "/").split("/")[-2:]
        if file != name + ".py":
            continue
        entry = {"name": group + "/" + name, "error": ""}
        designs.append(entry)
        try:
            module = importlib.import_module("logikbench.benchmarks.%s.%s.%s" % (group, name, name))
            found = [c for c in vars(module).values() if isinstance(c, type) and issubclass(c, Design) and c.__module__ == module.__name__]
            design = found[-1]()
        except Exception as e:  # pylint: disable=broad-except
            entry["error"] = "%s: %s" % (type(e).__name__, e)
            continue
        for fileset in ("rtl", "testbench"):
            if fileset in design.sets:
                entry[fileset] = flatten(design, fileset, {"files": [], "dirs": [], "defines": [], "missing": False})
                entry[fileset].update(top=design.sets[fileset]["top"], params=design.sets[fileset]["params"])
    json.dump(designs, sys.stdout, indent=1)


if __name__ == "__main__":
    main(os.path.abspath(sys.argv[1]))
