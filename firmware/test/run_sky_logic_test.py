"""Compile and run the pure solar-math test with the installed MSVC toolchain."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "tests" / "worker_clock_render" / "build"
BUILD.mkdir(parents=True, exist_ok=True)
VCVARS = Path("C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat")
if not VCVARS.exists():
    raise SystemExit(f"MSVC environment script not found: {VCVARS}")
source = ROOT / "firmware" / "test" / "sky_logic_test.cpp"
obj = BUILD / "sky_logic_test.obj"
exe = BUILD / "sky_logic_test.exe"
args = ["cl", "/nologo", "/std:c++14", "/EHsc", "/O2", "/D_CRT_SECURE_NO_WARNINGS", "/c", str(source), "/Fo" + str(obj)]
cmd = 'call "' + str(VCVARS) + '" >nul && ' + subprocess.list2cmdline(args)
cmd += " && " + subprocess.list2cmdline(["link", "/nologo", str(obj), "/OUT:" + str(exe)])
subprocess.run("cmd.exe /d /s /c \"" + cmd + "\"", cwd=BUILD, check=True)
subprocess.run([str(exe)], cwd=BUILD, check=True)
print("sky_logic_test: PASS")
