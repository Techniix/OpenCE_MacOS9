#!/usr/bin/env python3
"""Writes port/macos9/icon.r: the program's icon, and its benchmark document's, in every size the Finder asks for.

    python3 port/macos9/tools/make_icon.py [picture.png]

From OpenCE's own icon (port/assets/icon): the icon family the Finder of
Mac OS 8.5 and later draws (icns: thousands of colors and a soft edge, 16 to
128 points), and the ones of the systems before and of screens with fewer
colors (ICN#, icl4, icl8, ics#, ics4, ics8). Needs Pillow.
"""

import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parents[3]
PICTURE = ROOT / "port/assets/icon/opence-icon.png"
OUTPUT = ROOT / "port/macos9/icon.r"

# the system's 16 colors ('clut' 4)
SIXTEEN = [(255, 255, 255), (252, 243, 5), (255, 100, 2), (221, 8, 6), (242, 8, 132), (70, 0, 165), (0, 0, 212),
           (2, 171, 234), (31, 183, 20), (0, 100, 17), (86, 44, 5), (144, 113, 58), (192, 192, 192), (128, 128, 128),
           (64, 64, 64), (0, 0, 0)]


def two_hundred_fifty_six():
    """the system's 256 colors ('clut' 8): a cube of six, then ramps"""
    steps = [255, 204, 153, 102, 51, 0]
    colors = [(red, green, blue) for red in steps for green in steps for blue in steps][:-1]
    ramp = [238, 221, 187, 170, 136, 119, 85, 68, 34, 17]
    colors += [(level, 0, 0) for level in ramp] + [(0, level, 0) for level in ramp]
    colors += [(0, 0, level) for level in ramp] + [(level, level, level) for level in ramp]
    return colors + [(0, 0, 0)]


def drawing(picture, size):
    """the picture at a size, its corners rounded as the icons of the time are not square"""
    large = picture.resize((size * 4, size * 4), Image.LANCZOS)
    mask = Image.new("L", large.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, size * 4 - 1, size * 4 - 1), radius=size * 4 // 7, fill=255)
    small = large.resize((size, size), Image.LANCZOS)
    if size <= 32:
        small = small.filter(ImageFilter.UnsharpMask(0.6, 80, 0))
    return small, mask.resize((size, size), Image.LANCZOS)


def nearest(color, palette):
    return min(range(len(palette)), key=lambda index: sum((a - b) ** 2 for a, b in zip(color, palette[index])))


def indexed(image, mask, palette, bits):
    out = bytearray()
    size = image.width
    pixels, covered = image.load(), mask.load()
    values = [[nearest(pixels[x, y], palette) if covered[x, y] >= 128 else 0 for x in range(size)] for y in range(size)]
    for row in values:
        out += bytes(row) if bits == 8 else bytes(row[x] << 4 | row[x + 1] for x in range(0, size, 2))
    return bytes(out)


def one_bit(image, mask):
    """black and white with its mask (ICN#, ics#)"""
    size = image.width
    grey = image.convert("L").convert("1")
    pixels, covered = grey.load(), mask.load()

    def packed(test):
        rows = bytearray()
        for y in range(size):
            for x in range(0, size, 8):
                rows.append(sum(0x80 >> bit for bit in range(8) if test(x + bit, y)))
        return bytes(rows)
    return packed(lambda x, y: covered[x, y] >= 128 and not pixels[x, y]) + packed(lambda x, y: covered[x, y] >= 128)


def channel(data):
    """an icon family's run lengths: a color at a time"""
    out, index = bytearray(), 0
    while index < len(data):
        run = 1
        while index + run < len(data) and run < 130 and data[index + run] == data[index]:
            run += 1
        if run >= 3:
            out += bytes((run + 125, data[index]))
            index += run
            continue
        start = index
        while index < len(data) and index - start < 128:
            if index + 2 < len(data) and data[index] == data[index + 1] == data[index + 2]:
                break
            index += 1
        out += bytes((index - start - 1,)) + data[start:index]
    return bytes(out)


def family(images):
    parts = []
    for size, image_name, mask_name in ((16, b"is32", b"s8mk"), (32, b"il32", b"l8mk"), (48, b"ih32", b"h8mk"),
                                        (128, b"it32", b"t8mk")):
        image, mask = images[size]
        colors = b"".join(channel(bytes(band.tobytes())) for band in image.split())
        parts += [(image_name, (b"\0\0\0\0" if size == 128 else b"") + colors), (mask_name, mask.tobytes())]
    small, large = images[16], images[32]
    parts += [(b"ics#", one_bit(*small)), (b"ics8", indexed(*small, two_hundred_fifty_six(), 8)),
              (b"ICN#", one_bit(*large)), (b"icl8", indexed(*large, two_hundred_fifty_six(), 8))]
    body = b"".join(name + struct.pack(">I", len(data) + 8) + data for name, data in parts)
    return b"icns" + struct.pack(">I", len(body) + 8) + body


def document(picture, size):
    """the benchmark's: a page, its corner folded, with the program's picture and columns that rise"""
    scale = size * 4
    page, mask = Image.new("RGB", (scale, scale), (255, 255, 255)), Image.new("L", (scale, scale), 0)
    left, right, fold, line = scale * 5 // 32, scale * 27 // 32, scale * 7 // 32, max(scale // 32, 4)
    outline = [(left, line // 2), (right - fold, line // 2), (right, fold), (right, scale - line), (left, scale - line)]
    ImageDraw.Draw(mask).polygon(outline, fill=255)
    ImageDraw.Draw(mask).line([*outline, outline[0]], fill=255, width=line)
    draw = ImageDraw.Draw(page)
    side = scale * 11 // 32
    page.paste(picture.resize((side, side), Image.LANCZOS), (left + 2 * line, 3 * line))
    for index, (height, color) in enumerate(((5, (70, 0, 165)), (8, (0, 0, 212)), (12, (0, 130, 40)))):
        x = left + 2 * line + index * scale * 6 // 32
        draw.rectangle((x, scale - 3 * line - height * scale // 32, x + scale * 4 // 32, scale - 3 * line), fill=color)
    draw.line([*outline, outline[0]], fill=(64, 64, 64), width=line)
    draw.line([(right - fold, line // 2), (right - fold, fold), (right, fold)], fill=(64, 64, 64), width=line)
    return page.resize((size, size), Image.LANCZOS), mask.resize((size, size), Image.LANCZOS)


def main():
    picture = Image.open(sys.argv[1] if len(sys.argv) > 1 else PICTURE).convert("RGB")
    lines = ["/* the program's icon, and its benchmark document's: port/macos9/tools/make_icon.py wrote them from",
             "port/assets/icon/opence-icon.png (AUTHORS.md says by whom) */"]
    for number, draw in ((128, drawing), (129, document)):
        lines += resources(number, {size: draw(picture, size) for size in (16, 32, 48, 128)})
    OUTPUT.write_text("\n".join(lines) + "\n")
    print(OUTPUT.relative_to(ROOT))


def resources(number, images):
    lines, found = [], [("ICN#", one_bit(*images[32])), ("icl4", indexed(*images[32], SIXTEEN, 4)),
                 ("icl8", indexed(*images[32], two_hundred_fifty_six(), 8)), ("ics#", one_bit(*images[16])),
                 ("ics4", indexed(*images[16], SIXTEEN, 4)), ("ics8", indexed(*images[16], two_hundred_fifty_six(), 8)),
                 ("icns", family(images))]
    for name, data in found:
        lines += ["", f"data '{name}' ({number}, purgeable) {{"]
        lines += [f"\t$\"{data[at:at + 32].hex().upper()}\"" for at in range(0, len(data), 32)]
        lines += ["};"]
    return lines


if __name__ == "__main__":
    main()
