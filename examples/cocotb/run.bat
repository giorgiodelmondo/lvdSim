@echo off
rem Compile a VHDL counter and run its Python tests with cocotb. There is no window; --batch changes nothing.
rem Needs the lvdsim folder on PATH and Python with cocotb 2 (pip install cocotb); PYTHON chooses the Python.
if "%~1"=="--help" goto help
if "%~1"=="/?" goto help
cd /d "%~dp0"
(break > .lvdsim_write_test) 2>nul || (echo This folder is read only. Copy the examples folder to a place where you can write and run the script there. 1>&2 & exit /b 1)
del .lvdsim_write_test
if not defined PYTHON set "PYTHON=python"
"%PYTHON%" -c "import cocotb_tools" 2>nul || (echo "%PYTHON%" is not there or has no cocotb: python -m pip install cocotb 1>&2 & exit /b 1)
"%PYTHON%" src\run.py
exit /b %errorlevel%
:help
echo Compile a VHDL counter and run its Python tests with cocotb. There is no window.
echo Needs the lvdsim folder on PATH and Python with cocotb 2 ^(pip install cocotb^); PYTHON chooses the Python.
exit /b 0
