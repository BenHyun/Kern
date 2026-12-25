"""Prepare and pack the pictures of the photo guide (needs Pillow and numpy).

pack.py --grid   writes grid.png, the engraving of the metal plate
pack.py          packs dice.png, metal.png and blank.png of render.py into
                 main/ui/assets: 256 RGB565 colors, then one byte a pixel, as a
                 zlib stream
"""

import json
import sys
import zlib
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

SIZE = 448
ASSETS = Path(__file__).parents[2] / "main/ui/assets"


def grid():
    side, scale, cell, x0, y0 = 62, 30, 4.3, 8.2, 7.6
    image = Image.new("RGB", (side * scale, side * scale), "white")
    draw = ImageDraw.Draw(image)
    font = lambda size: ImageFont.truetype(
        "LiberationSans-Bold.ttf", int(size * scale)
    )
    at = lambda x, y: (x * scale, y * scale)
    for i in range(13):
        draw.line(
            [at(x0 + cell * i, y0), at(x0 + cell * i, y0 + 12 * cell)],
            "black",
            5,
        )
        draw.line(
            [at(x0, y0 + cell * i), at(x0 + 12 * cell, y0 + cell * i)],
            "black",
            5,
        )
    for i in range(12):
        draw.text(
            at(x0 + cell * (i + 0.5), y0 - 1.5),
            str(2048 >> i),
            "black",
            font(1.55),
            "mm",
        )
        draw.text(
            at(x0 - 2.6, y0 + cell * (i + 0.5)),
            str(i + 1),
            "black",
            font(2.3),
            "mm",
        )
    image.save("grid.png")
    Path("grid.png.json").write_text(json.dumps([side, side]))


def pack(source, target):
    image = Image.open(f"{source}.png").convert("RGB")
    if source == "blank":
        # The outline around the guide dots, where render.py found their edges
        outline = [
            (x * image.width, y * image.height)
            for x, y in json.loads(Path("L.json").read_text())
        ]
        ImageDraw.Draw(image).line(
            outline + outline[:2], (255, 120, 0), 7, "curve"
        )
    image = image.resize((SIZE, SIZE), Image.Resampling.BOX)
    image = image.quantize(256, dither=Image.Dither.NONE)
    colors = np.zeros((256, 3), np.int32)
    palette = np.array(image.getpalette(), np.int32).reshape(-1, 3)
    colors[: len(palette)] = palette
    red, green, blue = ((colors * (31, 63, 31) + 127) // 255).T
    rgb565 = (red << 11 | green << 5 | blue).astype("<u2")
    data = rgb565.tobytes() + np.asarray(image, np.uint8).tobytes()
    (ASSETS / f"guide_{target}.z").write_bytes(zlib.compress(data, 9))


if sys.argv[1:] == ["--grid"]:
    grid()
else:
    pack("dice", "dice")
    pack("metal", "metal_plate")
    pack("blank", "blank_plate")
