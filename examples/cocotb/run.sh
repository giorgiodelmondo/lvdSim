#!/bin/sh
# Compile a VHDL counter and run its Python tests with cocotb. There is no window; --batch changes nothing.
#   ./run.sh
#   ./run.sh --help
# Needs the lvdsim folder on PATH and Python with cocotb 2 (pip install cocotb); PYTHON chooses the Python.
set -e
case "$1" in
    --help|-h) sed -n '2,5p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    --batch|"") ;;
    *) echo "Unknown argument '$1' (try --help)." >&2; exit 2 ;;
esac
cd "$(dirname "$0")"
[ -w . ] || { echo "This folder is read only. Copy the examples folder to a place where you can write and run the script there." >&2; exit 1; }
[ -n "$PYTHON" ] || PYTHON=$(command -v python3 || command -v python) || { echo "Cannot find Python on PATH." >&2; exit 1; }
"$PYTHON" -c "import cocotb_tools" 2>/dev/null || { echo "$PYTHON has no cocotb: $PYTHON -m pip install cocotb" >&2; exit 1; }
exec "$PYTHON" src/run.py
