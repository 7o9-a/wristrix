# /// script
# dependencies = ["pillow"]
# ///
"""Draws every icon from one shape: a speech bubble with three dots. Run: uv run tools/icons.py"""
from pathlib import Path
from PIL import Image, ImageDraw

root = Path(__file__).resolve().parent.parent
GREEN, WHITE = (15, 107, 92, 255), (255, 255, 255, 255)


def bubble(size, box, fill, dots):
    """Bubble inside box=(left, top, right, bottom) as fractions of size, drawn large and scaled down."""
    k = 8
    im = Image.new("RGBA", (size * k, size * k), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    l, t, r, b = (v * size * k for v in box)
    w, h = r - l, (b - t) * 0.82
    d.rounded_rectangle((l, t, r, t + h), radius=h * 0.34, fill=fill)
    d.polygon([(l + w * 0.2, t + h * 0.9), (l + w * 0.2, b), (l + w * 0.48, t + h * 0.95)], fill=fill)
    for i in (-1, 0, 1):
        cx, cy, q = l + w / 2 + i * w * 0.24, t + h / 2, w * 0.075
        d.ellipse((cx - q, cy - q, cx + q, cy + q), fill=dots)
    return im.resize((size, size), Image.LANCZOS)


def app_icon(size):
    im = Image.new("RGBA", (size, size), GREEN)
    im.alpha_composite(bubble(size, (0.22, 0.25, 0.78, 0.79), WHITE, GREEN))
    return im.convert("RGB")


for s in (192, 512):
    app_icon(s).save(root / f"bridge/web/icon-{s}.png")

# Watch launcher icon: 25x25, black on transparent without grey pixels
out = root / "watch/resources/images"
out.mkdir(parents=True, exist_ok=True)
small = bubble(25, (0.04, 0.08, 0.96, 0.96), (0, 0, 0, 255), (0, 0, 0, 0))
mask = small.getchannel("A").point(lambda a: 255 if a > 110 else 0)
icon = Image.new("RGBA", (25, 25), (0, 0, 0, 0))
icon.paste((0, 0, 0, 255), mask=mask)
d = ImageDraw.Draw(icon)
for x in (6, 11, 16):
    d.rectangle((x, 9, x + 2, 11), fill=(0, 0, 0, 0))
icon.save(out / "menu_icon.png")

# Android: launcher and status bar icon
for folder, launcher, status in (("mdpi", 48, 24), ("xhdpi", 96, 48), ("xxhdpi", 144, 72), ("xxxhdpi", 192, 96)):
    p = root / f"android/app/src/main/res/mipmap-{folder}"
    p.mkdir(parents=True, exist_ok=True)
    app_icon(launcher).save(p / "ic_launcher.png")
    p = root / f"android/app/src/main/res/drawable-{folder}"
    p.mkdir(parents=True, exist_ok=True)
    bubble(status, (0.08, 0.12, 0.92, 0.92), WHITE, (0, 0, 0, 0)).save(p / "ic_message.png")
