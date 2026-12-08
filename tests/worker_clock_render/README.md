# Worker-clock renderer behavioral regression

Windows host test using MSVC and the **installed, unmodified Adafruit_GFX.cpp**
(including its actual classic font and drawing primitives). The fake ILI9341
records RGB565 pixels and transport behavior; it does not recreate the clock.
Both the candidate firmware `.cpp` and original source from commit `6f371aa`
are compiled as independent namespaces and receive identical inputs.
No device, secrets, firmware config, network, or original checkout writes.

From the worktree root (adjust `--gfx` / `--vcvars` for another installation):

```bash
python tests/worker_clock_render/run.py --baseline-red --gfx 'C:/Users/David/Desktop/AIasysten/litvinov-tft/firmware/.pio/libdeps/sparta/Adafruit GFX Library'
python tests/worker_clock_render/run.py --gfx 'C:/Users/David/Desktop/AIasysten/litvinov-tft/firmware/.pio/libdeps/sparta/Adafruit GFX Library'
uv run --offline --with pillow python tests/worker_clock_render/preview.py
```

`--baseline-red` succeeds only if the legacy renderer fails the physical-clear
assertion. Build errors and unrelated failures do not count as expected RED.
Artifacts and red/green logs stay in ignored `build/`.

## Evidence

Before changing production code, the original two-frame test compiled and failed:
`FAIL: animation must not clear the physical display`.
After the fix that same test passed: 3 bitmap transactions / 512 pixel writes.
The expanded regression passes **7,412 differential frames**, comparing every
one of the 76,800 final pixels each frame against the original renderer.
It also checks *every transmitted pixel* already equals its final-frame color,
not just the absence of a `fillScreen()` call.

Coverage: patrol at both edges, animation frame boundaries, colon on/off,
invalid/null time and recovery, minute/day rollover (23:59 -> 00:00), ladder
moves/removal, segment carry/hammer/crate operations, interrupted transitions,
repeated reset after an unrelated UI fills the entire panel, identical frames,
large time gaps and millis wraparound. Zero final-pixel mismatches, physical
clears, intermediate-color writes, or steady-frame whole-panel blackouts.
Maximum observed steady-frame bitmap calls: 16 (hard bound 30).
Maximum observed steady-frame pixels written: 27,680.
Typical initial patrol update: 512 pixel writes in 3 calls; unchanged frame: 0.

## Allocation / invalidation

The production renderer uses a fixed-size Adafruit_GFX strip canvas, rather than
allocating two full GFXcanvas16 frames (307,200 pixel-buffer bytes). One RGB565
320x8 strip is 5,120 bytes; exact four-bit palette history is 38,400 bytes.
Total fixed pixel storage: **43,520 bytes**, plus small object/state overhead.
All five original colors are preserved exactly, without quantization. New scene
colors must also be added to the palette. The global buffers use no heap/PSRAM
or large stack allocation, so there is no runtime allocation failure requiring
a crash-prone or flickering fallback. The firmware linker must accommodate the
fixed BSS; target builds remain necessary to validate the full memory budget.

Each eight-row strip is fully composed in RAM, diffed against prior pixels,
and its dirty horizontal bounding span packed in place for one synchronous
`Adafruit_SPITFT::drawRGBBitmap` call. Animation state advances once per frame,
not once per strip. Reset invalidates history and first presentation replaces
all 320x240 pixels, including stale UI outside the clock scene.

Caller investigation: `main.cpp` requests frames every 140 ms and calls reset
on touch wake, scheduled match wake, and saver entry/exit. Other-screen drawing
must continue to be accompanied by reset before saver re-entry.

## Preview / limits

`build/preview-contact.png` contains six actual C++ framebuffer captures;
individual PPM and PNG files are alongside it. They were visually inspected.
This verifies source rendering and transport intent, not physical LCD scanout,
SPI timing, tearing, heap headroom of the full firmware, or flicker on hardware.
No firmware flash or OTA is performed by these tests.
