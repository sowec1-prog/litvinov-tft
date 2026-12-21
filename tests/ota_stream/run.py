"""Compile and run the pure OTA stream/retry logic against scripted streams."""
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BUILD = HERE / "build"
BUILD.mkdir(exist_ok=True)
VCVARS = Path("C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat")
EXE = BUILD / "ota_stream_test.exe"
args = [
    "cl", "/nologo", "/std:c++14", "/EHsc", "/W4", "/WX",
    "/I" + str(ROOT / "firmware" / "src"),
    str(HERE / "test_transfer.cpp"),
    "/Fe:" + str(EXE),
]
command = 'call "' + str(VCVARS) + '" >nul && ' + subprocess.list2cmdline(args)
subprocess.run("cmd.exe /d /s /c \"" + command + "\"", cwd=BUILD, check=True)
subprocess.run([str(EXE)], cwd=BUILD, check=True)
print("PASS: delayed stream, disconnect, no-progress deadline, and retry policy")
