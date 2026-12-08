"""Compile the actual saver and pinned legacy reference with real Adafruit_GFX.
No network, firmware configuration, or hardware access. Outputs stay under tests.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
p = argparse.ArgumentParser()
p.add_argument('--baseline-red', action='store_true', help='Run the unmodified legacy source as the candidate; must fail')
p.add_argument('--gfx', type=Path, required=True, help='Installed Adafruit GFX Library directory')
p.add_argument('--vcvars', type=Path, default=Path('C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat'))
a = p.parse_args()
build = HERE / 'build'
build.mkdir(exist_ok=True)
reference = build / 'reference.cpp'
reference.write_bytes(subprocess.check_output(['git','show','6f371aa:firmware/src/worker_clock_saver.cpp'],cwd=ROOT))
inc = [HERE/'host', ROOT/'firmware/include', ROOT/'firmware/src', a.gfx]
candidate = reference if a.baseline_red else ROOT/'firmware/src/worker_clock_saver.cpp'
test_extra = ['/DTEST_LEGACY_BASELINE'] if a.baseline_red else []
sources = [(reference,'reference',['/Dworker_clock_saver=reference_clock']), (candidate,'renderer',[]), (a.gfx/'Adafruit_GFX.cpp','gfx',[]),(HERE/'test_render.cpp','test',test_extra)]
commands=[]
for src,name,extra in sources:
    args=['cl','/nologo','/std:c++14','/EHsc','/O2','/DARDUINO=100','/D_CRT_SECURE_NO_WARNINGS',*extra,*['/I'+str(x) for x in inc],'/c',str(src),'/Fo'+str(build/(name+'.obj'))]
    commands.append(subprocess.list2cmdline(args))
commands.append(subprocess.list2cmdline(['link','/nologo',*[str(build/(name+'.obj')) for _,name,_ in sources],'/OUT:'+str(build/'test_render.exe')]))
cmd='call "'+str(a.vcvars)+'" >nul && '+' && '.join(commands)
subprocess.run('cmd.exe /d /s /c "'+cmd+'"',cwd=build,check=True)
result = subprocess.run([str(build/'test_render.exe')],cwd=build,capture_output=True,text=True)
output = result.stdout + result.stderr
print(output, end='')
(build / ('red.log' if a.baseline_red else 'green.log')).write_text(output)
if a.baseline_red:
    if result.returncode != 1 or 'animation must not clear the physical display' not in output:
        raise SystemExit('Baseline did not fail for the expected flicker regression')
    print('EXPECTED RED verified against unmodified 6f371aa renderer')
else:
    result.check_returncode()
