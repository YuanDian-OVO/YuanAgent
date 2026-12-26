"""Export YuanAgent's Orbital Spark icon (PNG sizes, Windows ICO, design preview).

Usage:  python build_assets.py
Requires Pillow + numpy and the rendered 1024 px master PNG in this folder.
The editable vector master is yuanagent-icon.svg.
"""
from __future__ import annotations

from pathlib import Path
import struct

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent
MASTER = ROOT / "yuanagent-icon-1024.png"
ICO_PATH = ROOT / "yuanagent-icon.ico"
PREVIEW_PATH = ROOT / "yuanagent-icon-preview.png"
PNG_DIR = ROOT / "png"
FONT_DIR = Path(r"C:\Windows\Fonts")

PNG_SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256, 512]
ICO_SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]


def _font(name: str, size: int) -> ImageFont.FreeTypeFont:
    for candidate in (name, "segoeui.ttf"):
        path = FONT_DIR / candidate
        if path.exists():
            try:
                return ImageFont.truetype(str(path), size)
            except OSError:
                continue
    return ImageFont.load_default(size=size)


def _tracked_width(draw: ImageDraw.ImageDraw, text: str, fnt, tracking: float) -> float:
    return sum(draw.textlength(ch, font=fnt) for ch in text) + tracking * max(0, len(text) - 1)


def _tracked(draw: ImageDraw.ImageDraw, xy, text: str, fnt, fill, tracking: float = 0.0) -> float:
    x, y = xy
    for ch in text:
        draw.text((x, y), ch, font=fnt, fill=fill)
        x += draw.textlength(ch, font=fnt) + tracking
    return x


def export_raster_and_ico(master: Image.Image) -> None:
    PNG_DIR.mkdir(exist_ok=True)
    for size in PNG_SIZES:
        frame = master.resize((size, size), Image.Resampling.LANCZOS)
        frame.save(PNG_DIR / f"yuanagent-icon-{size}.png", optimize=True)

    # Windows icon container: crisp 32-bit frames from 16 px (title bar) to 256 px (large tiles).
    ico_base = master.resize((256, 256), Image.Resampling.LANCZOS)
    ico_base.save(
        ICO_PATH,
        format="ICO",
        sizes=[(size, size) for size in ICO_SIZES],
        bitmap_format="bmp",
    )
    # Normalise the BMP frame headers: Pillow leaves wPlanes at 0, while Windows expects 1.
    ico = bytearray(ICO_PATH.read_bytes())
    frame_count = int.from_bytes(ico[4:6], "little")
    for index in range(frame_count):
        struct.pack_into("<H", ico, 6 + 16 * index + 4, 1)
    ICO_PATH.write_bytes(ico)


def _paste_icon(canvas: Image.Image, master: Image.Image, size: int, xy, glow: tuple[int, int, int] | None = None) -> None:
    x, y = xy
    if glow is not None:
        halo = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
        ImageDraw.Draw(halo).rounded_rectangle((x + 4, y + 10, x + size - 4, y + size + 10), radius=int(size * 0.22), fill=(*glow, 110))
        canvas.alpha_composite(halo.filter(ImageFilter.GaussianBlur(max(6, size // 12))))
    icon = master.resize((size, size), Image.Resampling.LANCZOS)
    # Soft drop shadow; keep it gentle so it reads as depth rather than a border.
    shadow = Image.new("RGBA", (size + 80, size + 80), (0, 0, 0, 0))
    ImageDraw.Draw(shadow).rounded_rectangle((40, 44, size + 40, size + 44), radius=int(size * 0.22), fill=(0, 0, 0, 125))
    shadow = shadow.filter(ImageFilter.GaussianBlur(max(4, size // 16)))
    canvas.alpha_composite(shadow, (x - 40, y - 40))
    canvas.alpha_composite(icon, (x, y))


def build_preview(master: Image.Image) -> None:
    W, H = 1600, 1000
    # Background: deep-space gradient with restrained violet / cyan ambient light.
    y = np.linspace(0, 1, H)[:, None]
    x = np.linspace(0, 1, W)[None, :]
    mix = (0.62 * x + 0.38 * y)
    start = np.array([6, 8, 18], dtype=float)
    end = np.array([18, 19, 43], dtype=float)
    rgb = start + (end - start) * mix[..., None]
    canvas = Image.fromarray(rgb.astype("uint8"), "RGB").convert("RGBA")

    ambient = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ad = ImageDraw.Draw(ambient)
    ad.ellipse((40, 170, 780, 890), fill=(77, 93, 255, 52))
    ad.ellipse((1150, -160, 1900, 590), fill=(48, 157, 245, 30))
    ad.ellipse((620, 720, 1180, 1150), fill=(111, 83, 233, 22))
    canvas.alpha_composite(ambient.filter(ImageFilter.GaussianBlur(150)))

    # A few far-off dust motes make the header space feel designed, not busy.
    rng = np.random.default_rng(19)
    dust = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    dd = ImageDraw.Draw(dust)
    for _ in range(54):
        px = int(rng.integers(70, W - 70))
        py = int(rng.integers(50, H - 50))
        r = int(rng.choice([1, 1, 1, 2]))
        a = int(rng.integers(18, 65))
        dd.ellipse((px - r, py - r, px + r, py + r), fill=(190, 215, 255, a))
    canvas.alpha_composite(dust)

    font_eye = _font("segoeui.ttf", 21)
    font_title = _font("segoeuib.ttf", 82)
    font_label = _font("segoeui.ttf", 17)
    font_tiny = _font("segoeui.ttf", 14)
    font_cn = _font("msyh.ttc", 24)
    font_cn_small = _font("msyh.ttc", 15)
    font_cn_card = _font("msyhbd.ttc", 22)
    font_hex = _font("consola.ttf", 18)

    draw = ImageDraw.Draw(canvas, "RGBA")
    # Header.
    _tracked(draw, (104, 66), "YUANAGENT   /   APPLICATION ICON", font_eye, (132, 159, 219, 255), 3.2)
    draw.text((100, 100), "Orbital Spark", font=font_title, fill=(244, 248, 255, 255))
    right_header = "ICON STUDY   01"
    rw = _tracked_width(draw, right_header, font_eye, 3.2)
    _tracked(draw, (1536 - rw, 74), right_header, font_eye, (106, 129, 185, 255), 3.2)

    # Hero mark.
    _paste_icon(canvas, master, 512, (104, 242), glow=(75, 116, 255))
    draw = ImageDraw.Draw(canvas, "RGBA")
    draw.text((105, 800), "冰蓝星芒沿倾斜轨道运行，一颗粒子点亮「行动」。", font=font_cn, fill=(204, 220, 250, 255))

    # Right column cards.
    def card(box, radius, fill, outline):
        draw.rounded_rectangle(box, radius=radius, fill=fill, outline=outline, width=1)

    card((712, 242, 1536, 550), 34, (18, 25, 52, 188), (63, 86, 151, 105))
    _tracked(draw, (754, 277), "MULTI-SIZE PREVIEW", font_label, (137, 163, 222, 255), 2.7)
    rtxt = "PNG  ·  ICO"
    tw = _tracked_width(draw, rtxt, font_label, 2.7)
    _tracked(draw, (1494 - tw, 277), rtxt, font_label, (93, 114, 167, 255), 2.7)

    bottom = 466
    row = [(128, 754), (64, 942), (48, 1058), (32, 1156), (24, 1234), (16, 1308)]
    for size, px in row:
        _paste_icon(canvas, master, size, (px, bottom - size))
        draw = ImageDraw.Draw(canvas, "RGBA")
        label = f"{size} px"
        lw = draw.textlength(label, font=font_label)
        draw.text((px + (size - lw) / 2, 485), label, font=font_label, fill=(149, 173, 224, 255))

    # Light / dark proof.
    card((712, 572, 1536, 792), 34, (18, 25, 52, 188), (63, 86, 151, 105))
    _tracked(draw, (754, 598), "SURFACE CHECK", font_label, (137, 163, 222, 255), 2.7)
    draw.rounded_rectangle((746, 640, 1124, 766), radius=22, fill=(240, 244, 251, 255))
    draw.rounded_rectangle((1144, 640, 1502, 766), radius=22, fill=(9, 12, 27, 255), outline=(66, 91, 160, 150), width=1)
    _paste_icon(canvas, master, 88, (774, 659))
    _paste_icon(canvas, master, 88, (1170, 659))
    draw = ImageDraw.Draw(canvas, "RGBA")
    draw.text((880, 657), "浅色背景", font=font_cn_card, fill=(24, 34, 66, 255))
    draw.text((880, 696), "Light surface", font=font_label, fill=(92, 108, 144, 255))
    draw.text((1276, 657), "深色背景", font=font_cn_card, fill=(228, 238, 255, 255))
    draw.text((1276, 696), "Dark surface", font=font_label, fill=(129, 150, 199, 255))

    # Palette.
    _tracked(draw, (718, 825), "PALETTE", font_label, (137, 163, 222, 255), 2.7)
    draw.text((822, 825), "色彩", font=font_cn_small, fill=(104, 124, 173, 255))
    swatches = [
        ("#171437", (23, 20, 55), (98, 96, 155, 255), "深靛紫"),
        ("#6D78FF", (109, 120, 255), None, "极光蓝"),
        ("#BCEBFF", (188, 235, 255), None, "冰蓝"),
        ("#F0FAFF", (240, 250, 255), None, "星芒白"),
        ("#79DEFF", (121, 222, 255), None, "粒子青"),
    ]
    sx = 718
    for code, color, edge, _name in swatches:
        draw.ellipse((sx, 863, sx + 28, 891), fill=(*color, 255), outline=edge)
        draw.text((sx + 39, 865), code, font=font_hex, fill=(174, 192, 230, 255))
        sx += 164

    # Footer.
    draw.line((104, 920, 1536, 920), fill=(67, 86, 142, 85), width=1)
    _tracked(draw, (104, 940), "ORBITAL SPARK   ·   YUANAGENT APP ICON", font_tiny, (102, 124, 176, 255), 2.4)
    foot_r = "SVG  ·  PNG  ·  ICO     /     1024 MASTER"
    fw = _tracked_width(draw, foot_r, font_tiny, 2.4)
    _tracked(draw, (1536 - fw, 940), foot_r, font_tiny, (102, 124, 176, 255), 2.4)

    canvas.convert("RGB").save(PREVIEW_PATH, optimize=True)


def main() -> None:
    master = Image.open(MASTER).convert("RGBA")
    if master.size != (1024, 1024):
        raise SystemExit(f"Expected the 1024 px master, got {master.size}")
    export_raster_and_ico(master)
    build_preview(master)
    print(f"Exported PNGs {PNG_SIZES} -> {PNG_DIR}")
    print(f"ICO {ICO_SIZES} -> {ICO_PATH.name}")
    print(f"Preview -> {PREVIEW_PATH.name}")


if __name__ == "__main__":
    main()
