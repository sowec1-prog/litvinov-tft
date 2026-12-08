"""Make a labeled contact sheet from actual C++ solar-renderer frames."""
from pathlib import Path
from PIL import Image, ImageDraw

BUILD = Path(__file__).resolve().parent / "build"
NAMES = ("dawn", "noon", "dusk", "night")
cell_w, cell_h, scale = 320, 260, 2
sheet = Image.new("RGB", (cell_w * scale * 2, cell_h * scale * 2), (25, 28, 34))
draw = ImageDraw.Draw(sheet)
for i, name in enumerate(NAMES):
    frame = Image.open(BUILD / f"preview-sky-{name}.ppm").convert("RGB")
    frame = frame.resize((cell_w * scale, 240 * scale), Image.Resampling.NEAREST)
    x, y = (i % 2) * cell_w * scale, (i // 2) * cell_h * scale
    draw.text((x + 8, y + 6), name.upper(), fill=(240, 240, 240))
    sheet.paste(frame, (x, y + 20))
out = BUILD / "preview-sky-contact.png"
sheet.save(out)
print(out)
