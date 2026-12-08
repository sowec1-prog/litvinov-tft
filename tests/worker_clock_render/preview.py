"""Convert only actual C++ framebuffer output to PNG; no reimplementation."""
from pathlib import Path
from PIL import Image, ImageDraw
p = Path(__file__).resolve().parent / "build"
files = sorted(p.glob("preview-*.ppm"))
if not files:
    raise SystemExit("Run run.py first")
sheet = Image.new("RGB", (960, ((len(files)+2)//3)*260), (30,30,30))
draw = ImageDraw.Draw(sheet)
for i, f in enumerate(files):
    im = Image.open(f)
    im.save(f.with_suffix(".png"))
    x, y = (i%3)*320, (i//3)*260
    sheet.paste(im, (x,y+20))
    draw.text((x+4,y+3), f.stem, fill="white")
sheet.save(p / "preview-contact.png")
print(p / "preview-contact.png")
