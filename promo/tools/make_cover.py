"""Compose the 16:9 Bilibili cover from the film's Orbital Spark design system.

Everything here is deterministic.  The small app screenshot is an unedited live
capture; only its corners, scale and presentation shadow are added for the cover.
"""
from __future__ import annotations

import sys
from pathlib import Path

from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import render_video as rv  # noqa: E402

W, H = 1920, 1080
OUT = rv.PROMO / "cover.png"
COVER_TEXT = "给 Windows 7，装个能动手的 AI Agent！一个 EXE 就能跑"


def featured_pill(text: str, size: int = 42, height: int = 82) -> Image.Image:
    """Bright amber call-to-action pill, darker ink for thumbnail legibility."""
    ts = rv.line_sprite(rv.T((text, (8, 20, 34))), "zhb", size)
    b = rv.ink_bbox(ts)
    tw, th = b[2] - b[0], b[3] - b[1]
    width = int(tw + 100)
    out = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    body = rv.rounded_sprite(width, height, height // 2, (255, 202, 107, 255), (255, 234, 184, 255), 2)
    out.alpha_composite(body)
    d = ImageDraw.Draw(out)
    d.ellipse((31, height // 2 - 7, 45, height // 2 + 7), fill=(12, 29, 48, 255))
    rv.place(out, ts, 62, (height - th) / 2)
    return out


def support_pill(text: str, accent: tuple[int, int, int]) -> Image.Image:
    """Tinted, high-contrast secondary promise for small thumbnail sizes."""
    size, height = 41, 82
    ts = rv.line_sprite(rv.T((text, (242, 248, 255))), "zhb", size)
    b = rv.ink_bbox(ts)
    tw, th = b[2] - b[0], b[3] - b[1]
    width = int(tw + 94)
    out = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    fill = tuple(int(8 + (c - 8) * 0.25) for c in accent) + (248,)
    body = rv.rounded_sprite(width, height, height // 2, fill, accent + (235,), 2)
    out.alpha_composite(body)
    d = ImageDraw.Draw(out)
    d.ellipse((30, height // 2 - 6, 42, height // 2 + 6), fill=accent + (255,))
    rv.place(out, ts, 58, (height - th) / 2)
    return out


def compose() -> Image.Image:
    canvas = rv.make_base(0).copy()

    # Richer cover-only light: a cyan/violet pair behind the Orbital Spark mark.
    canvas.alpha_composite(rv.with_alpha(rv.radial_sprite(1060, rv.CYAN), 0.33), (1012, -284))
    canvas.alpha_composite(rv.with_alpha(rv.radial_sprite(1000, rv.VIOLET), 0.39), (1008, -76))

    # Top lockup — smaller than the headline so the thumbnail still has hierarchy.
    canvas.alpha_composite(rv.icon_at(84), (88, 62))
    brand = rv.line_sprite(rv.T(("YuanAgent", rv.G_WHITE_CYAN)), "en", 78)
    rv.place(canvas, brand, 197, 73)
    bw = rv.font("en", 78).getlength("YuanAgent")
    tag = rv.line_sprite(
        rv.T(("WINDOWS 7", rv.CYAN), ("   /   ", (102, 127, 169)), ("原生桌面 AGENT", (224, 235, 250))),
        "zhb", 32,
    )
    tb = rv.ink_bbox(tag)
    rv.place(canvas, tag, 197 + bw + 34, 105 - (tb[3] - tb[1]) / 2)

    # Cover headline.  Three deliberate lines; keep the warm verb phrase bright.
    l1 = rv.line_sprite(rv.T(("给 ", rv.WHITE), ("Windows 7", rv.CYAN), ("，", rv.WHITE)), "zhb", 132)
    l2 = rv.line_sprite(rv.T(("装个", rv.WHITE), ("能动手的", rv.G_AY)), "zhb", 146)
    l3 = rv.line_sprite(rv.T(("AI Agent!", rv.G_WHITE_CYAN)), "en", 198)
    x = 96
    y = 226
    for spr, gap in ((l1, 15), (l2, 10), (l3, 0)):
        rv.place(canvas, spr, x, y)
        y += rv.ink_bbox(spr)[3] - rv.ink_bbox(spr)[1] + gap
    headline_bottom = y

    # One warm promise + two compact technical proof points.
    py = headline_bottom + 50
    px = 98
    lead = featured_pill("一个 EXE 就能跑")
    rv.paste(canvas, lead, px, py)
    px += lead.width + 14
    for label, col in (("原生 C++", rv.CYAN), ("源码公开", rv.MINT)):
        sp = support_pill(label, col)
        rv.paste(canvas, sp, px, py)
        px += sp.width + 14

    # Footer: the one address the narrator asks viewers to remember.
    fy = 952
    foot = rv.line_sprite(
        rv.T(("GITHUB", rv.AMBER), ("   /   ", (113, 139, 177)), ("github.com/YuanDian-OVO/YuanAgent", (219, 234, 252))),
        "mono", 38,
    )
    rule = Image.new("RGBA", (W, 4), (0, 0, 0, 0))
    ImageDraw.Draw(rule).rounded_rectangle((0, 1, 968, 3), radius=1, fill=rv.rg(rv.CYAN, 42))
    canvas.alpha_composite(rule, (98, fy - 25))
    rv.place(canvas, foot, 98, fy)

    # Right: the product mark surrounded by the same three tilted orbits as the film.
    cx, cy = 1530, 263
    canvas.alpha_composite(rv.with_alpha(rv.radial_sprite(690, (92, 209, 255)), 0.40), (cx - 345, cy - 345))
    rv.draw_orbits(canvas, cx, cy, 0.0, scale=1.10, with_alpha_=0.96)
    canvas.alpha_composite(rv.icon_at(342), (cx - 171, cy - 171))

    # Real app capture (not a mock-up) as the proof panel below the mark.
    win = rv.win(str(rv.LIVE / "06_final_answer.png"), 742, rv.CYAN, 25)
    rv.paste_window(canvas, win, 1144, 453)
    chip = rv.tag_sprite("真实工具调用  ·  写入 → 读回 → 确认", rv.AMBER, 29)
    rv.paste(canvas, chip, 1117, 430)

    # A restrained bottom-right accent: orange progress tick hints at the 44.3 s film.
    d = ImageDraw.Draw(canvas)
    d.rounded_rectangle((1206, 1000, 1850, 1005), radius=2, fill=(79, 113, 157, 95))
    d.rounded_rectangle((1206, 1000, 1430, 1005), radius=2, fill=rv.rg(rv.AMBER, 225))
    d.ellipse((1427, 998, 1437, 1008), fill=rv.rg(rv.AMBER, 255))
    return canvas.convert("RGB")


if __name__ == "__main__":
    cover = compose()
    cover.save(OUT, "PNG", optimize=True)
    print(f"WROTE {OUT} {cover.size} {OUT.stat().st_size} bytes")
