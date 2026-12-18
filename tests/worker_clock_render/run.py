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
reference = build / "reference.cpp"
reference_source = subprocess.check_output(
    ['git','show','6f371aa:firmware/src/worker_clock_saver.cpp'],cwd=ROOT
).decode('utf-8')
# Keep legacy full-frame painting but align its worker kinematics with the
# candidate, so intentional time-step fixes do not look like renderer diffs.
legacy_patrol = """void patrolWorker(uint32_t deltaMs) {
  const float step = kWorkerSpeedPxPerSecond * deltaMs / 1000.0f;
  gWorkerY = moveToward(gWorkerY, kWorkerGroundY, step);
  if (gWorkerX >= kWorkerMaxX && gWorkerDirection > 0) gWorkerDirection = -1;
  if (gWorkerX <= kWorkerMinX && gWorkerDirection < 0) gWorkerDirection = 1;
  gWorkerX += gWorkerDirection * step;
  if (gWorkerX >= kWorkerMaxX) {
    gWorkerX = kWorkerMaxX;
    gWorkerDirection = -1;
  } else if (gWorkerX <= kWorkerMinX) {
    gWorkerX = kWorkerMinX;
    gWorkerDirection = 1;
  }
  gWorkerFacingLeft = gWorkerDirection < 0;
}"""
current_patrol = """void patrolWorker(uint32_t deltaMs) {
  const double span = static_cast<double>(kWorkerMaxX - kWorkerMinX);
  const double cycle = 2.0 * span;
  double phase = gWorkerX - kWorkerMinX;
  if (gWorkerDirection < 0) phase = cycle - phase;
  phase = fmod(phase + kWorkerSpeedPxPerSecond * deltaMs / 1000.0, cycle);
  if (phase < 0.0) phase += cycle;

  if (phase < span) {
    gWorkerX = static_cast<float>(kWorkerMinX + phase);
    gWorkerDirection = 1;
  } else {
    gWorkerX = static_cast<float>(kWorkerMaxX - (phase - span));
    gWorkerDirection = -1;
  }
  const float verticalStep = kWorkerSpeedPxPerSecond * deltaMs / 1000.0f;
  gWorkerY = moveToward(gWorkerY, kWorkerGroundY, verticalStep);
  gWorkerFacingLeft = gWorkerDirection < 0;
}"""
if legacy_patrol not in reference_source:
    raise SystemExit('Pinned legacy patrol code not found; refusing stale comparison')
reference_source = reference_source.replace(legacy_patrol, current_patrol, 1)
# Match only the intentional crate-side layout changes; keep the pinned legacy
# drawing and transport behavior as the comparison oracle.
for old, new in (
    ('constexpr float kWorkerMaxX = 297.0f;', 'constexpr float kWorkerMaxX = 252.0f;'),
    ('constexpr int16_t kCrateX = 4;', 'constexpr int16_t kCrateX = 274;'),
    ('constexpr float kCrateWorkerX = 48.0f;', 'constexpr float kCrateWorkerX = 252.0f;'),
):
    if old not in reference_source:
        raise SystemExit(f'Pinned legacy scene value not found: {old}')
    reference_source = reference_source.replace(old, new, 1)
legacy_crate_arrival = """  if (gWorkerX == kCrateWorkerX) {
    gWorkerFacingLeft = true;"""
if legacy_crate_arrival not in reference_source:
    raise SystemExit('Pinned legacy crate-arrival facing code not found')
reference_source = reference_source.replace(
    legacy_crate_arrival,
    """  if (gWorkerX == kCrateWorkerX) {
    gWorkerFacingLeft = kCrateX < kCrateWorkerX;""",
    1,
)
legacy_cap = "  if (deltaMs > 100) deltaMs = 100;\n"
if legacy_cap not in reference_source:
    raise SystemExit('Pinned legacy motion cap not found; refusing stale comparison')
reference_source = reference_source.replace(legacy_cap, '', 1)
reference.write_text(reference_source, encoding='utf-8')
inc = [HERE/'host', ROOT/'firmware/include', ROOT/'firmware/src', a.gfx]
candidate = reference if a.baseline_red else ROOT/'firmware/src/worker_clock_saver.cpp'
candidate_extra = [] if a.baseline_red else ['/DWORKER_CLOCK_RENDER_TEST']
test_extra = (
    ['/DTEST_LEGACY_BASELINE', '/DWORKER_CLOCK_RENDER_TEST']
    if a.baseline_red else ['/DWORKER_CLOCK_RENDER_TEST']
)
sources = [
    (reference, 'reference', ['/Dworker_clock_saver=reference_clock']),
    (candidate, 'renderer', candidate_extra),
    (a.gfx/'Adafruit_GFX.cpp', 'gfx', []),
    (HERE/'test_render.cpp', 'test', test_extra),
]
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
