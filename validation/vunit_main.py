# SPDX-License-Identifier: GPL-3.0-or-later
"""Run VHDL test benches with VUnit: vunit_main.py VUNIT-FOLDER "LIBRARY=PATTERN ..." [VUnit options]."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [sys.argv[1], os.path.join(HERE, "shim", "python")]
from vunit import VUnit  # noqa: E402  pylint: disable=wrong-import-position,import-error

ui = VUnit.from_argv(argv=sys.argv[3:], vhdl_standard="2019")
ui.add_vhdl_builtins()
for item in sys.argv[2].split():
    library, _, pattern = item.partition("=")
    ui.add_library(library).add_source_files(pattern)
ui.set_sim_option("nvc.global_flags", ["-M", "1g"], allow_empty=True)
ui.main()
