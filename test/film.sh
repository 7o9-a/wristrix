#!/bin/sh
# Puts screenshots side by side: film.sh OUT.png SHOT...
out=$1; shift
exec uv run -q --with pillow python - "$out" "$@" <<'P'
import sys
from PIL import Image
ims = [Image.open(f).convert("RGB") for f in sys.argv[2:]]
w, h = ims[0].size
n = min(4, len(ims))
o = Image.new("RGB", (n * (w + 8), -(-len(ims) // n) * (h + 8)), "gray")
for i, m in enumerate(ims):
    o.paste(m, (i % n * (w + 8), i // n * (h + 8)))
o.save(sys.argv[1])
P
