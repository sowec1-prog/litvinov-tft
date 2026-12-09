from pathlib import Path
from PIL import Image, ImageDraw

root = Path(__file__).parent / "build"
items = [
    ("Ladder beside the left vertical segment", "preview-worker-ladder.ppm"),
    ("Break begins: cigarette and smoke", "preview-worker-break-0.ppm"),
    ("Smoke drifts during the pause", "preview-worker-break-1.ppm"),
    ("Pause ends; patrol resumes", "preview-worker-after-break.ppm"),
]
scale = 2
cell_w, cell_h, label_h = 640, 480, 32
sheet = Image.new("RGB", (cell_w * 2, (cell_h + label_h) * 2), (25, 30, 38))
draw = ImageDraw.Draw(sheet)
for i, (label, filename) in enumerate(items):
    image = Image.open(root / filename).convert("RGB")
    image = image.resize((cell_w, cell_h), Image.Resampling.NEAREST)
    x = (i % 2) * cell_w
    y = (i // 2) * (cell_h + label_h)
    sheet.paste(image, (x, y + label_h))
    draw.text((x + 8, y + 9), label, fill=(240, 240, 240))
output = root / "preview-worker-behavior.png"
sheet.save(output)
print(output)
