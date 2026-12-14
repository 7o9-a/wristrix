# /// script
# dependencies = ["pillow"]
# ///
"""Draws every icon from one shape, a speech bubble with three dots, and the pictures for the appstore and the
README around the screenshots in store/. Run: uv run tools/icons.py"""
import io
import urllib.request
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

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

# Appstore: icons, and for each watch a banner with its own screens
store = root / "store"
for s in (80, 144):
    app_icon(s).save(store / f"icon-{s}.png")

FONT = "https://github.com/google/fonts/raw/main/ofl/nunito/Nunito%5Bwght%5D.ttf"  # OFL
face = urllib.request.urlopen(FONT).read()


def font(size, weight):
    f = ImageFont.truetype(io.BytesIO(face), size)
    f.set_variation_by_axes([weight])
    return f


def screen(platform, n, scale, k=4):
    """A screenshot with the outline of its display: no drawing of a watch around it."""
    shot = Image.open(store / f"{platform}_{n}.png").convert("RGB")
    size = (round(shot.width * scale), round(shot.height * scale))
    big = (size[0] * k, size[1] * k)
    mask = Image.new("L", big, 0)
    d = ImageDraw.Draw(mask)
    if platform == "gabbro":
        d.ellipse((0, 0, big[0] - 1, big[1] - 1), fill=255)
    else:
        d.rounded_rectangle((0, 0, big[0] - 1, big[1] - 1), radius=14 * k, fill=255)
    out = Image.new("RGBA", size, (0, 0, 0, 0))
    out.paste(shot.resize(size, Image.LANCZOS), mask=mask.resize(size, Image.LANCZOS))
    return out


def on_canvas(canvas, im, x, y, platform):
    """Puts it there with a dark edge around it"""
    k, e = 4, 5
    edge = Image.new("RGBA", ((im.width + 2 * e) * k, (im.height + 2 * e) * k), (0, 0, 0, 0))
    d = ImageDraw.Draw(edge)
    box = (0, 0, edge.width - 1, edge.height - 1)
    d.ellipse(box, fill=(8, 40, 35, 255)) if platform == "gabbro" else d.rounded_rectangle(box, radius=(14 + e) * k, fill=(8, 40, 35, 255))
    canvas.alpha_composite(edge.resize((im.width + 2 * e, im.height + 2 * e), Image.LANCZOS), (x - e, y - e))
    canvas.alpha_composite(im, (x, y))


for platform, scale, spots in (("gabbro", 0.86, ((2, 300, 14), (1, 478, 78))), ("emery", 1, ((2, 322, 24), (1, 498, 68))),
                               ("flint", 1.3, ((2, 316, 20), (1, 506, 78)))):
    banner = Image.new("RGBA", (720, 320), GREEN)
    banner.alpha_composite(bubble(64, (0.02, 0.06, 0.98, 0.98), WHITE, GREEN), (32, 48))
    d = ImageDraw.Draw(banner)
    d.text((32, 118), "Wristrix", font=font(54, 800), fill=WHITE)
    d.multiline_text((34, 194), "Matrix chats on your\nwrist, ready to answer", font=font(23, 600), fill=(220, 240, 234, 255), spacing=5)
    for n, x, y in spots:
        on_canvas(banner, screen(platform, n, scale), x, y, platform)
    banner.convert("RGB").save(store / f"banner_{platform}.png", optimize=True)

# README: what it looks like, on a transparent background
parts = [("gabbro", 1), ("emery", 2), ("gabbro", 3), ("emery", 5), ("flint", 1)]
shots = [(p, screen(p, n, 1)) for p, n in parts]
gap, height = 22, 270
wide = Image.new("RGBA", (sum(im.width for _, im in shots) + gap * (len(shots) - 1) + 12, height), (0, 0, 0, 0))
x = 6
for p, im in shots:
    on_canvas(wide, im, x, (height - im.height) // 2, p)
    x += im.width + gap
wide.save(store / "screens.png", optimize=True)
