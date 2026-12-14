#!/usr/bin/env python3
"""Generate PS Vita LiveArea assets for Adalais in the Classroom (icomic1)."""

import os
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, "assets")
NATIVE = os.path.join(ROOT, "native")
SCE_SYS = os.path.join(NATIVE, "sce_sys")
LIVEAREA = os.path.join(SCE_SYS, "livearea", "contents")
os.makedirs(LIVEAREA, exist_ok=True)

FONT_PATH = os.path.join(ASSETS, "DejaVuSansMono.ttf")


def load_font(size):
    return ImageFont.truetype(FONT_PATH, size)


def save_indexed(img, path):
    if img.mode == "RGBA":
        q = img.quantize(colors=256, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE)
    else:
        q = img.convert("RGB").quantize(colors=256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    # Pad palette to 256 entries so Pillow ALWAYS writes an 8-bit PNG (bitdepth=8);
    # PS Vita promoter rejects <=4-bit PNGs with 0x8010113D.
    pal = list(q.getpalette() or [])
    if len(pal) < 768:
        pal.extend([0] * (768 - len(pal)))
        q.putpalette(pal)
    q.save(path, bits=8)


def draw_centered_text(draw, cx, cy, text, font, fill, shadow=(15, 10, 22, 230)):
    bb = draw.textbbox((0, 0), text, font=font)
    tw, th = bb[2] - bb[0], bb[3] - bb[1]
    x = cx - tw // 2 - bb[0]
    y = cy - th // 2 - bb[1]
    if shadow:
        draw.text((x + 2, y + 2), text, font=font, fill=shadow)
    draw.text((x, y), text, font=font, fill=fill)


def main():
    book = Image.open(os.path.join(NATIVE, "book_icon.png")).convert("RGBA")
    ada = Image.open(os.path.join(ASSETS, "img", "Comic1", "Ada_normal.png")).convert("RGBA")
    conscience = Image.open(os.path.join(ASSETS, "img", "Comic1", "Conscience_normal.png")).convert("RGBA")
    classroom = Image.open(os.path.join(ASSETS, "img", "Comic1", "Classroom1-bg.png")).convert("RGBA")

    # 1. Bubble icon icon0.png (128x128): dark purple-slate bg + crisp purple book icon centered
    icon = Image.new("RGBA", (128, 128), (20, 14, 28, 255))
    d_ic = ImageDraw.Draw(icon)
    d_ic.rectangle((4, 4, 123, 123), outline=(140, 48, 200, 255), width=2)
    book_tight = book.crop(book.getbbox())
    # Scale book cleanly with nearest-neighbor to ~88px wide
    scale = max(1, 88 // max(book_tight.width, book_tight.height))
    book_big = book_tight.resize(
        (book_tight.width * scale, book_tight.height * scale),
        Image.Resampling.NEAREST,
    )
    icon.alpha_composite(
        book_big,
        ((128 - book_big.width) // 2, (128 - book_big.height) // 2),
    )
    save_indexed(icon.convert("RGB"), os.path.join(SCE_SYS, "icon0.png"))

    # 2. LiveArea background bg.png (840x500)
    cls_scaled = classroom.resize((840, 500), Image.Resampling.BILINEAR)
    dark_overlay = Image.new("RGBA", (840, 500), (12, 10, 18, 165))
    bg = Image.alpha_composite(cls_scaled, dark_overlay)
    # Bottom dark banner for title
    d_bg = ImageDraw.Draw(bg)
    d_bg.rectangle((0, 392, 840, 500), fill=(10, 8, 16, 230))
    d_bg.line((0, 392, 840, 392), fill=(148, 56, 210, 255), width=2)
    draw_centered_text(d_bg, 420, 444, "Adalais in the Classroom", load_font(38), (248, 246, 252, 255))
    d_bg.text((16, 14), "revirtualis.net", font=load_font(16), fill=(215, 210, 225, 230))
    save_indexed(bg.convert("RGB"), os.path.join(LIVEAREA, "bg.png"))

    # 3. Boot splash pic0.png (960x544)
    pic0 = Image.new("RGBA", (960, 544), (10, 8, 16, 255))
    cls_p = classroom.resize((960, 544), Image.Resampling.BILINEAR)
    pic0 = Image.alpha_composite(cls_p, Image.new("RGBA", (960, 544), (10, 8, 16, 195)))
    d_p = ImageDraw.Draw(pic0)
    draw_centered_text(d_p, 480, 185, "Adalais in the Classroom", load_font(44), (250, 248, 255, 255))
    draw_centered_text(d_p, 480, 238, "An Interactive Comic", load_font(20), (205, 160, 240, 255))
    book_p = book_tight.resize((book_tight.width * 3, book_tight.height * 3), Image.Resampling.NEAREST)
    pic0.alpha_composite(book_p, (480 - book_p.width // 2, 285))
    save_indexed(pic0.convert("RGB"), os.path.join(SCE_SYS, "pic0.png"))

    # 4. Launch button startup.png (280x158) - classic grey Windows/HTML beveled button
    startup = Image.new("RGBA", (280, 158), (0, 0, 0, 0))
    ds = ImageDraw.Draw(startup)
    # Grey face (#999999 -> #C0C0C0 classic button grey)
    ds.rectangle((0, 0, 279, 157), fill=(176, 176, 176, 255))
    # Outer white top/left highlight (4px)
    ds.rectangle((0, 0, 279, 3), fill=(255, 255, 255, 255))
    ds.rectangle((0, 0, 3, 157), fill=(255, 255, 255, 255))
    # Inner light-grey top/left bevel (3px)
    ds.rectangle((4, 4, 275, 6), fill=(224, 224, 224, 255))
    ds.rectangle((4, 4, 6, 153), fill=(224, 224, 224, 255))
    # Inner dark-grey bottom/right shadow (3px)
    ds.rectangle((4, 151, 275, 153), fill=(110, 110, 110, 255))
    ds.rectangle((273, 4, 275, 153), fill=(110, 110, 110, 255))
    # Outer black bottom/right shadow (4px)
    ds.rectangle((0, 154, 279, 157), fill=(16, 16, 16, 255))
    ds.rectangle((276, 0, 279, 157), fill=(16, 16, 16, 255))
    draw_centered_text(ds, 140, 79, "PLAY", load_font(44), (16, 16, 16, 255), shadow=None)
    save_indexed(startup.convert("RGB"), os.path.join(LIVEAREA, "startup.png"))

    # 5. LiveArea template.xml
    template_xml = """<?xml version="1.0" encoding="utf-8"?>
<livearea style="a1" format-ver="01.00" content-rev="1">
  <livearea-background>
    <image>bg.png</image>
  </livearea-background>
  <gate>
    <startup-image>startup.png</startup-image>
  </gate>
</livearea>
"""
    with open(os.path.join(LIVEAREA, "template.xml"), "w", encoding="utf-8", newline="\n") as fp:
        fp.write(template_xml)

    print("Generated all icomic1 Vita LiveArea assets successfully.")


if __name__ == "__main__":
    main()
