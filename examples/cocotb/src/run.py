"""Compiles counter.vhd with the simulator inside lvdsim and runs the tests of test_counter.py on it."""
import os
import shutil
import sys
from pathlib import Path

from cocotb_tools.runner import get_runner

here = Path(__file__).resolve().parent


def find_simulator() -> None:
    """Puts the nvc of lvdsim on PATH first, unless one is there already."""
    if shutil.which("nvc"):
        return
    vsim = shutil.which("vsim")
    if vsim is None:
        sys.exit("Put the lvdsim folder on PATH first.")
    program = Path(vsim).resolve().parent
    for root in (program / "nvc", program.parent / "nvc", program.parent / "Resources" / "nvc"):
        if (root / "lib").is_dir():
            os.environ["PATH"] = str(root / "bin") + os.pathsep + os.environ["PATH"]
            os.environ.setdefault("NVC_LIBPATH", str(root / "lib"))
            return
    sys.exit(f"No nvc next to {vsim}.")


find_simulator()
runner = get_runner("nvc")
runner.build(sources=[here / "counter.vhd"], hdl_toplevel="counter", build_dir="sim_build", always=True)
runner.test(hdl_toplevel="counter", hdl_toplevel_lang="vhdl", test_module="test_counter", parameters={"WIDTH": 4},
            build_dir="sim_build", test_dir=here)
