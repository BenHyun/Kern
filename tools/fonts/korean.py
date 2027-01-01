"""Make the Korean letters of main/ui/korean_font.c (needs Pillow).

korean.py NanumGothic.ttf   writes main/ui/assets/korean_font.z

A zlib stream of little-endian 16-bit numbers and bytes: the number of letters,
the width and height of a letter's box, the height of the line and its base
line, the codes in rising order, a byte each with how far the letter moves on,
and the boxes, row by row, 4 pixels a byte, the first in the highest bits.
"""

import struct
import sys
import zlib
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

SIZE = 22
BOX = (24, 24)
LINE, BASE = 24, 5
OUTPUT = Path(__file__).parents[2] / "main/ui/assets/korean_font.z"


def letters():
    # The 2350 syllables of KS X 1001, the single letters, and usual signs
    syllables = {
        bytes([a, b]).decode("euc-kr")
        for a in range(0xB0, 0xC9)
        for b in range(0xA1, 0xFF)
    }
    signs = "·…“”‘’「」『』①②③④⑤⑥⑦⑧⑨⑩※→←↑↓○●□■△▲☆★℃、。"
    return sorted(syllables | {chr(c) for c in range(0x3131, 0x3164)} | set(signs))


def main():
    font = ImageFont.truetype(sys.argv[1], SIZE)
    text = letters()
    head = struct.pack("<5H", len(text), *BOX, LINE, BASE)
    codes = struct.pack(f"<{len(text)}H", *map(ord, text))
    widths, boxes = bytearray(), bytearray()
    for letter in text:
        image = Image.new("L", BOX)
        ImageDraw.Draw(image).text((0, LINE - BASE), letter, 255, font, anchor="ls")
        widths.append(min(BOX[0], round(font.getlength(letter))))
        gray = [(p * 3 + 127) // 255 for p in image.tobytes()]
        for i in range(0, len(gray), 4):
            a, b, c, d = gray[i : i + 4]
            boxes.append(a << 6 | b << 4 | c << 2 | d)
    OUTPUT.write_bytes(zlib.compress(head + codes + widths + boxes, 9))
    print(len(text), "letters,", OUTPUT.stat().st_size, "bytes")


main()
