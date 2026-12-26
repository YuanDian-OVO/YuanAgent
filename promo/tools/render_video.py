"""Render the YuanAgent launch film, frame by frame, with Pillow and FFmpeg.

The edit is deliberately driven by the real voiceover timeline.  Every screen
shown as evidence is a real capture stored under promo/captures/live; the API
settings panel is a UI capture containing only the public endpoint and a demo
model name.  All motion, typography, glow and orbit graphics are drawn here.
"""
from __future__ import annotations

import argparse
import json
import math
import subprocess
import sys
import time
from functools import lru_cache
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

PROMO = Path(__file__).resolve().parents[1]
WORKSPACE = PROMO.parent
ASSETS = PROMO / "assets"
LIVE = PROMO / "captures" / "live"
AUDIO = PROMO / "audio"
ICON_PATH = WORKSPACE / "assets" / "app-icon" / "png" / "yuanagent-icon-512.png"
FONT_DIR = Path("C:/Windows/Fonts")

W, H, FPS = 1920, 1080, 30
OCR = (
    "给 Windows 7，装个能动手的 AI Agent！",
    "YuanAgent，原生 C++ 桌面 Agent。不要 Python，不要 Node，一个 exe 就能跑。",
    "默认 DeepSeek，也接 OpenAI、Anthropic、Gemini，多协议随你选。",
    "说句话，它就调用工具。新建 hello.txt，写两行。",
    "写入，读回，再确认。这是真实的 API 调用，不是模拟！",
    "只读、工作区内修改、完全权限。三档边界，动手前逐次校验。",
    "思考与回答分开，工具调用留痕，会话也能接着聊。",
    "YuanAgent，给老电脑一副新的手脚。GitHub 搜索 YuanAgent，我们下期见！",
)
TIMELINE = json.loads((AUDIO / "timeline.json").read_text(encoding="utf-8"))
SCENES = TIMELINE["scenes"]
DURATION = float(TIMELINE["duration"])
N_FRAMES = int(TIMELINE["total_frames"])
assert [s["text"] for s in SCENES] == list(OCR), "timeline and renderer diverged"


# --------------------------------------------------------------------------
# Palette, type and basic easing
# --------------------------------------------------------------------------
WHITE = (244, 249, 255)
SOFT = (208, 223, 244)
MUTED = (148, 172, 207)
DIM = (91, 116, 157)
CYAN = (88, 222, 255)
MINT = (106, 243, 207)
VIOLET = (163, 139, 255)
AMBER = (255, 200, 110)
ROSE = (255, 132, 148)
G_CYAN = ("grad", (126, 238, 255), (68, 160, 255))
G_VIOLET = ("grad", (181, 164, 255), (108, 211, 255))
G_WHITE_CYAN = ("grad", (250, 253, 255), (91, 225, 255))
G_AY = ("grad", (255, 226, 160), (255, 163, 100))
G_SLOGAN = ("grad", (104, 233, 255), (108, 245, 202))

ACCENTS = [
    ((88, 222, 255), (163, 139, 255)),
    ((88, 222, 255), (92, 157, 255)),
    ((163, 139, 255), (88, 222, 255)),
    ((255, 200, 110), (88, 222, 255)),
    ((255, 200, 110), (255, 139, 145)),
    ((106, 243, 207), (163, 139, 255)),
    ((88, 222, 255), (106, 243, 207)),
    ((106, 243, 207), (88, 222, 255)),
]

_FONT_FILES = {
    "zh": "msyh.ttc",
    "zhb": "msyhbd.ttc",
    "en": "segoeuib.ttf",
    "ensb": "seguisb.ttf",
    "mono": "consolab.ttf",
    "monor": "consola.ttf",
}
_FONT_CACHE: dict[tuple[str, int], ImageFont.FreeTypeFont] = {}


def font(key: str, size: int) -> ImageFont.FreeTypeFont:
    k = (key, int(size))
    if k not in _FONT_CACHE:
        _FONT_CACHE[k] = ImageFont.truetype(str(FONT_DIR / _FONT_FILES[key]), int(size))
    return _FONT_CACHE[k]


def clamp(x: float, a: float = 0.0, b: float = 1.0) -> float:
    return max(a, min(b, x))


def rg(c, a=255):
    return (int(c[0]), int(c[1]), int(c[2]), int(a))


def ease_out(p):
    p = clamp(p)
    return 1 - (1 - p) ** 3


def ease_in_out(p):
    p = clamp(p)
    return p * p * (3 - 2 * p)


def ease_back(p, c1=1.70158):
    p = clamp(p)
    c3 = c1 + 1
    return 1 + c3 * (p - 1) ** 3 + c1 * (p - 1) ** 2


def is_grad(col) -> bool:
    return isinstance(col, tuple) and len(col) == 3 and col[0] == "grad"


# --------------------------------------------------------------------------
# Procedural image primitives
# --------------------------------------------------------------------------
@lru_cache(maxsize=1024)
def rounded_sprite(w, h, radius, fill, outline=(0, 0, 0, 0), ow=0, ss=3):
    w, h, radius, ow = int(w), int(h), int(radius), int(ow)
    big = Image.new("RGBA", (w * ss, h * ss), (0, 0, 0, 0))
    d = ImageDraw.Draw(big)
    d.rounded_rectangle(
        (0, 0, w * ss - 1, h * ss - 1),
        radius=radius * ss,
        fill=tuple(fill),
        outline=tuple(outline) if ow else None,
        width=ow * ss if ow else 0,
    )
    return big.resize((w, h), Image.Resampling.LANCZOS)


@lru_cache(maxsize=1024)
def radial_sprite(diameter, color):
    diameter = int(diameter)
    c = np.linspace(-1, 1, diameter, dtype=np.float32)
    yy, xx = np.meshgrid(c, c, indexing="ij")
    r = np.sqrt(xx * xx + yy * yy)
    fall = np.clip(1 - r, 0, 1) ** 2.2
    arr = np.zeros((diameter, diameter, 4), dtype=np.uint8)
    arr[:, :, :3] = np.asarray(color, dtype=np.uint8)
    arr[:, :, 3] = np.clip(fall * 255, 0, 255).astype(np.uint8)
    return Image.fromarray(arr, "RGBA")


@lru_cache(maxsize=512)
def line_sprite(parts, fkey, size):
    """Lay out mixed-colour / vertical-gradient spans on one shared baseline."""
    f = font(fkey, size)
    asc, desc = f.getmetrics()
    pad = 8
    total_w = sum(float(f.getlength(t)) for t, _ in parts)
    width = int(math.ceil(total_w)) + pad * 2
    height = asc + desc + pad * 2
    out = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    x = float(pad)
    for txt, col in parts:
        if not txt:
            continue
        mask = Image.new("L", (width, height), 0)
        ImageDraw.Draw(mask).text((int(round(x)), pad), txt, font=f, fill=255)
        bbox = mask.getbbox()
        if bbox:
            if is_grad(col):
                top, bot = np.asarray(col[1], dtype=np.float32), np.asarray(col[2], dtype=np.float32)
                y0, y1 = bbox[1], max(bbox[3] - 1, bbox[1] + 1)
                tt = np.clip((np.arange(height, dtype=np.float32) - y0) / max(y1 - y0, 1), 0, 1)
                rgb = (top[None, :] * (1 - tt[:, None]) + bot[None, :] * tt[:, None]).astype(np.uint8)
                arr = np.zeros((height, width, 4), dtype=np.uint8)
                arr[:, :, :3] = rgb[:, None, :]
                arr[:, :, 3] = 255
                layer = Image.fromarray(arr, "RGBA")
            else:
                layer = Image.new("RGBA", (width, height), rg(col, 0))
            layer.putalpha(mask)
            out.alpha_composite(layer)
        x += float(f.getlength(txt))
    return out


def T(*parts):
    return tuple(parts)


def with_alpha(spr, a):
    a = clamp(a)
    if a >= 0.999:
        return spr
    if a <= 0.0005:
        return None
    s = spr.copy()
    lut = [int(i * a) for i in range(256)]
    s.putalpha(s.getchannel("A").point(lut))
    return s


def paste(layer, spr, x, y, a=1.0):
    if spr is None:
        return
    s = with_alpha(spr, a)
    if s is None:
        return
    layer.alpha_composite(s, (int(round(x)), int(round(y))))


def ink_bbox(spr):
    return spr.getbbox() or (0, 0, 0, 0)


def place(layer, spr, x, y, a=1.0, dx=0.0, dy=0.0):
    """Place by the top-left of the visible ink, not the padded bitmap."""
    if spr is None:
        return
    b = ink_bbox(spr)
    paste(layer, spr, x - b[0] + dx, y - b[1] + dy, a)


def place_center_x(layer, spr, cx, y, a=1.0, dx=0.0, dy=0.0):
    b = ink_bbox(spr)
    place(layer, spr, cx - (b[2] - b[0]) / 2, y, a, dx, dy)


def place_center(layer, spr, cx, cy, a=1.0, dx=0.0, dy=0.0):
    b = ink_bbox(spr)
    place(layer, spr, cx - (b[2] - b[0]) / 2, cy - (b[3] - b[1]) / 2, a, dx, dy)


def reveal(layer, spr, x, y, u, delay=0.0, dur=0.46, dx=0, dy=24, back=False, alpha=(0, 1)):
    p = clamp((u - delay) / dur)
    if p <= 0:
        return 0.0
    e = ease_back(p) if back else ease_out(p)
    a = ease_out(clamp((p - alpha[0]) / (alpha[1] - alpha[0]))) if alpha[1] > alpha[0] else p
    place(layer, spr, x, y, a=a, dx=dx * (1 - e), dy=dy * (1 - e))
    return e


def reveal_cx(layer, spr, cx, y, u, delay=0.0, dur=0.46, dx=0, dy=24, back=False):
    b = ink_bbox(spr)
    return reveal(layer, spr, cx - (b[2] - b[0]) / 2, y, u, delay, dur, dx, dy, back)


@lru_cache(maxsize=128)
def shadow_sprite(size, bbox, radius, blur, color=(0, 0, 0), strength=0.8):
    w, h = size
    mask = Image.new("L", (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle(tuple(bbox), radius=radius, fill=255)
    mask = mask.filter(ImageFilter.GaussianBlur(blur))
    mask = mask.point(lambda v: int(clamp(v / 255 * strength) * 255))
    out = Image.new("RGBA", (w, h), rg(color, 0))
    out.putalpha(mask)
    return out


@lru_cache(maxsize=1048576)
def icon_at(size):
    im = Image.open(ICON_PATH).convert("RGBA")
    return im.resize((int(size), int(size)), Image.Resampling.LANCZOS)


@lru_cache(maxsize=32)
def ring_sprite(angle, rx, ry, color, alpha=115, weight=2):
    side = 900
    c = side // 2
    im = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    ImageDraw.Draw(im).ellipse((c - rx, c - ry, c + rx, c + ry), outline=rg(COLORS[color], alpha), width=weight)
    return im.rotate(angle, resample=Image.Resampling.BICUBIC)


COLORS = {"cyan": CYAN, "violet": VIOLET, "mint": MINT, "amber": AMBER, "rose": ROSE}


def orbit_dot(cx, cy, rx, ry, angle_deg, phase, speed=0.7, r=7, color=CYAN):
    a = math.radians(angle_deg)
    ph = phase + speed * CURRENT_T[0]
    ox, oy = rx * math.cos(ph), ry * math.sin(ph)
    return cx + ox * math.cos(a) - oy * math.sin(a), cy + ox * math.sin(a) + oy * math.cos(a)


# A tiny mutable holder keeps orbit helpers cheap while render_frame sets time.
CURRENT_T = [0.0]


def draw_orbits(layer, cx, cy, u, scale=1.0, with_alpha_=1.0):
    # three thin tilted orbits and small luminous satellites
    specs = [
        (-25, 318, 106, "cyan", 105, (0.4, 0.93, 8, CYAN)),
        (27, 300, 98, "violet", 108, (2.5, -0.74, 9, VIOLET)),
        (82, 238, 78, "mint", 80, (4.1, 0.88, 6, MINT)),
    ]
    for angle, rx, ry, col, alpha, _ in specs:
        ring = ring_sprite(angle, int(rx * scale), int(ry * scale), col, alpha)
        paste(layer, ring, cx - 450, cy - 450, with_alpha_)
    fx = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(fx)
    for angle, rx, ry, col, alpha, (phase, speed, r, _) in specs:
        px, py = orbit_dot(cx, cy, rx * scale, ry * scale, angle, phase, speed, r, COLORS[col])
        colr = COLORS[col]
        rr = int(r * 2.5)
        d.ellipse((px - rr, py - rr, px + rr, py + rr), fill=rg(COLORS[col], 46))
        d.ellipse((px - r, py - r, px + r, py + r), fill=rg(colr, 255))
        # a smaller white core makes it read as light rather than a dot
        d.ellipse((px - max(2, r // 3), py - max(2, r // 3), px + max(2, r // 3), py + max(2, r // 3)), fill=(255, 255, 255, 230))
    if with_alpha_ < 0.999:
        fx = with_alpha(fx, with_alpha_)
    if fx is not None:
        layer.alpha_composite(fx)


# --------------------------------------------------------------------------
# Persistent background, header, captions and progress bar
# --------------------------------------------------------------------------
def make_base(idx):
    acc1, acc2 = ACCENTS[idx]
    yy = np.linspace(0, 1, H, dtype=np.float32)[:, None]
    xx = np.linspace(0, 1, W, dtype=np.float32)[None, :]
    top = np.array([5, 9, 22], dtype=np.float32)
    bot = np.array([10, 16, 36], dtype=np.float32)
    arr = top[None, None, :] * (1 - yy[..., None]) + bot[None, None, :] * yy[..., None]
    arr = np.broadcast_to(arr, (H, W, 3)).copy()
    Y, X = np.mgrid[0:H, 0:W].astype(np.float32)
    glows = [
        (150, 180, 560, 430, acc1, 0.17),
        (1780, 540, 590, 470, acc2, 0.20),
        (1220, 1020, 560, 310, acc1, 0.055),
    ]
    for cx, cy, sx, sy, col, strength in glows:
        dd = ((X - cx) / sx) ** 2 + ((Y - cy) / sy) ** 2
        fall = np.exp(-dd * 1.9).astype(np.float32)
        arr += fall[..., None] * np.asarray(col, dtype=np.float32)[None, None, :] * strength
    # Keep the corners deep and the reading areas calm.
    cx = (X - W / 2) / (W * 0.64)
    cy = (Y - H * 0.44) / (H * 0.76)
    vig = np.clip(1 - 0.27 * (cx * cx + cy * cy), 0.58, 1).astype(np.float32)
    arr *= vig[..., None]
    rng = np.random.default_rng(20261226 + idx)
    arr += rng.normal(0, 0.65, arr.shape).astype(np.float32)
    base = Image.fromarray(np.clip(np.rint(arr), 0, 255).astype(np.uint8), "RGB").convert("RGBA")
    pat = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(pat)
    # faint engineering grid of pinpoints
    for y in range(148, 931, 54):
        for x in range(46, W, 54):
            d.ellipse((x - 1, y - 1, x + 1, y + 1), fill=(133, 174, 255, 22))
    # faint orbital arcs echo the app icon
    for r in (390, 545, 720):
        d.ellipse((1570 - r, 470 - r, 1570 + r, 470 + r), outline=rg(acc2, 15), width=2)
    for r in (220, 350, 490):
        d.ellipse((40 - r, 930 - r, 40 + r, 930 + r), outline=rg(acc1, 13), width=2)
    base.alpha_composite(pat)
    return base


@lru_cache(maxsize=1)
def header_sprite():
    hd = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ic = icon_at(58)
    hd.alpha_composite(ic, (72, 36))
    brand = line_sprite(T(("YuanAgent", G_WHITE_CYAN)), "en", 52)
    place(hd, brand, 145, 46)
    bw = font("en", 52).getlength("YuanAgent")
    tag = line_sprite(T(("WIN 7 AGENT", (120, 220, 247)), ("   /   ", (87, 111, 149)), ("NATIVE C++", (182, 205, 236))), "ensb", 28)
    b = ink_bbox(tag)
    place(hd, tag, 145 + bw + 25, 67 - (b[3] - b[1]) / 2)
    # top-right provenance/craft pill
    label = line_sprite(T(("AI 配音 · 原创配乐", (202, 223, 246))), "zhb", 28)
    lw = ink_bbox(label)[2] - ink_bbox(label)[0]
    chip_w, chip_h = int(lw + 92), 54
    cx = W - 72 - chip_w
    hd.alpha_composite(rounded_sprite(chip_w, chip_h, 27, (10, 25, 48, 205), rg(CYAN, 85), 1), (cx, 40))
    d = ImageDraw.Draw(hd)
    d.ellipse((cx + 29, 62, cx + 39, 72), fill=rg(MINT, 240))
    place(hd, label, cx + 53, 67 - (ink_bbox(label)[3] - ink_bbox(label)[1]) / 2)
    # slim rule separating identity from the film
    d.line((72, 126, W - 72, 126), fill=(120, 165, 245, 27), width=1)
    return hd


@lru_cache(maxsize=16)
def caption_sprite(idx):
    text = OCR[idx]
    tw = font("zhb", 40).getlength(text)
    bw = int(min(1728, max(760, tw + 136)))
    bh = 94
    band = Image.new("RGBA", (bw, bh), (0, 0, 0, 0))
    band.alpha_composite(rounded_sprite(bw, bh, 28, (5, 13, 28, 232), rg(CYAN, 68), 1))
    d = ImageDraw.Draw(band)
    # a pair of very small accent notches keeps the caption feeling intentional.
    d.line((26, 47, 26, 47), fill=rg(CYAN, 210), width=4)
    ts = line_sprite(T((text, (245, 249, 255))), "zhb", 40)
    b = ink_bbox(ts)
    place(band, ts, (bw - (b[2] - b[0])) / 2, (bh - (b[3] - b[1])) / 2)
    x0 = (W - bw) // 2
    return band, x0, 946


def add_caption_progress(frame, idx, t):
    band, x0, y0 = caption_sprite(idx)
    frame.alpha_composite(band, (x0, y0))
    ov = Image.new("RGBA", (W, 24), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    y = 10
    x0, x1 = 100, 1820
    d.line((x0, y, x1, y), fill=(94, 128, 176, 86), width=3)
    xp = int(x0 + (x1 - x0) * clamp(t / DURATION))
    d.line((x0, y, xp, y), fill=rg(CYAN, 222), width=4)
    d.ellipse((xp - 5, y - 5, xp + 5, y + 5), fill=rg(CYAN, 245))
    frame.alpha_composite(ov, (0, 1043))


BASES = [make_base(i) for i in range(8)]


# --------------------------------------------------------------------------
# UI components shared by scenes
# --------------------------------------------------------------------------
@lru_cache(maxsize=32)
def window_sprite(path_str, cw, accent, radius=24, pad=54):
    raw = Image.open(path_str).convert("RGBA")
    cw = int(cw)
    ch = int(round(cw * raw.height / raw.width))
    content = raw.resize((cw, ch), Image.Resampling.LANCZOS)
    ss = 2
    mask = Image.new("L", (cw * ss, ch * ss), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, cw * ss - 1, ch * ss - 1), radius=radius * ss, fill=255)
    content.putalpha(mask.resize((cw, ch), Image.Resampling.LANCZOS))
    size = (cw + pad * 2, ch + pad * 2)
    canvas = Image.new("RGBA", size, (0, 0, 0, 0))
    # colored halo + soft black drop, both on proper alpha masks
    glow = shadow_sprite(size, (pad - 9, pad - 7, pad + cw + 9, pad + ch + 11), radius + 7, 30, accent, 0.32)
    canvas.alpha_composite(glow)
    shadow = shadow_sprite(size, (pad - 5, pad + 15, pad + cw + 5, pad + ch + 24), radius + 5, 22, (0, 0, 0), 0.78)
    canvas.alpha_composite(shadow)
    frame = Image.new("RGBA", size, (0, 0, 0, 0))
    ImageDraw.Draw(frame).rounded_rectangle(
        (pad - 3, pad - 3, pad + cw + 2, pad + ch + 2), radius=radius + 3,
        fill=(8, 17, 34, 255), outline=rg(accent, 190), width=2,
    )
    canvas.alpha_composite(frame)
    canvas.alpha_composite(content, (pad, pad))
    return canvas, pad, cw, ch


def win(path, cw, accent, radius=24):
    return window_sprite(str(path), int(cw), tuple(accent), radius)


def paste_window(layer, win_obj, x, y, a=1.0, dx=0.0, dy=0.0):
    spr, pad, cw, ch = win_obj
    paste(layer, spr, x - pad + dx, y - pad + dy, a)


@lru_cache(maxsize=64)
def tag_sprite(text, accent, size=27):
    ts = line_sprite(T((text, (220, 234, 251))), "zhb", size)
    b = ink_bbox(ts)
    tw, th = b[2] - b[0], b[3] - b[1]
    w, h = int(tw + 73), 46
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    out.alpha_composite(rounded_sprite(w, h, 23, (7, 20, 39, 222), rg(accent, 100), 1))
    d = ImageDraw.Draw(out)
    d.ellipse((24, h // 2 - 5, 34, h // 2 + 5), fill=rg(accent, 240))
    place(out, ts, 46, (h - th) / 2)
    return out


@lru_cache(maxsize=64)
def pill_sprite(text, accent, size=34, h=70):
    ts = line_sprite(T((text, (228, 240, 253))), "zhb", size)
    b = ink_bbox(ts)
    tw, th = b[2] - b[0], b[3] - b[1]
    w = int(tw + 94)
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    out.alpha_composite(rounded_sprite(w, h, h // 2, (8, 21, 42, 228), rg(accent, 120), 2))
    d = ImageDraw.Draw(out)
    rr = 5
    d.ellipse((30 - rr, h // 2 - rr, 30 + rr, h // 2 + rr), fill=rg(accent, 255))
    place(out, ts, 54, (h - th) / 2)
    return out


def dotted_label(layer, text, cx, y, color, delay, u, size=27):
    spr = tag_sprite(text, color, size)
    if u >= delay:
        p = ease_out(clamp((u - delay) / 0.35))
        paste(layer, spr, cx - spr.width / 2, y, p)


# --------------------------------------------------------------------------
# Scene 1 — hook
# --------------------------------------------------------------------------
@lru_cache(maxsize=4)
def hook_text():
    return (
        line_sprite(T(("WINDOWS 7", CYAN), ("   /   ", (102, 127, 169)), ("AI AGENT", (226, 236, 250))), "mono", 31),
        line_sprite(T(("给 ", WHITE), ("Windows 7", CYAN), ("，", WHITE)), "zhb", 134),
        line_sprite(T(("装个", WHITE), ("能动手", AMBER), ("的", WHITE)), "zhb", 140),
        line_sprite(T(("AI Agent!", G_WHITE_CYAN)), "en", 168),
    )


def scene_hook(layer, u, dur):
    kicker, t1, t2, t3 = hook_text()
    reveal(layer, kicker, 112, 157, u, 0.08, 0.40, dx=-18, dy=0)
    y = 221
    reveal(layer, t1, 112, y, u, 0.16, 0.48, dx=-30, dy=16)
    y += ink_bbox(t1)[3] - ink_bbox(t1)[1] + 15
    reveal(layer, t2, 112, y, u, 0.30, 0.48, dx=-30, dy=18)
    y += ink_bbox(t2)[3] - ink_bbox(t2)[1] + 10
    reveal(layer, t3, 112, y, u, 0.44, 0.52, dx=-22, dy=22)
    # bottom-left proof points
    px = 112
    for i, (label, col) in enumerate([("原生 C++", CYAN), ("桌面操控", VIOLET), ("源码公开", MINT)]):
        sp = pill_sprite(label, col, 34, 70)
        if u >= 1.36 + i * 0.18:
            p = clamp((u - (1.36 + i * 0.18)) / 0.35)
            paste(layer, sp, px, 790 + (1 - ease_back(p)) * 18, ease_out(p))
        px += sp.width + 16

    # right: large luminous icon with orbit lines and moving light packets
    cx, cy = 1549, 492
    pulse = 0.53 + 0.06 * math.sin(u * 1.45)
    gl = radial_sprite(900, (51, 171, 255))
    paste(layer, gl, cx - 450, cy - 450, pulse)
    draw_orbits(layer, cx, cy, u, 1.0)
    p = ease_back(clamp((u - 0.04) / 0.54))
    size = int(round(340 * (0.78 + 0.22 * p)))
    a = ease_out(clamp((u - 0.04) / 0.30))
    bob = 7 * math.sin(u * 1.65) * clamp(u / 0.5)
    paste(layer, icon_at(size), cx - size / 2, cy - size / 2 + bob, a)


# --------------------------------------------------------------------------
# Scene 2 — native C++ desktop executable
# --------------------------------------------------------------------------
@lru_cache(maxsize=4)
def native_bits():
    return (
        line_sprite(T(("NATIVE C++", (130, 227, 252)), ("  /  ", (92, 116, 156)), ("DESKTOP AGENT", (191, 208, 238))), "mono", 30),
        line_sprite(T(("原生 ", WHITE), ("C++", G_CYAN)), "zhb", 118),
        line_sprite(T(("桌面 ", WHITE), ("Agent", G_VIOLET)), "zhb", 122),
        line_sprite(T(("不要 ", SOFT), ("Python", (255, 176, 166)), ("，不要 ", SOFT), ("Node", (255, 176, 166)), ("。", SOFT)), "zhb", 54),
        line_sprite(T(("WinHTTP · Win32 · GDI+ · 系统组件", (143, 171, 210))), "zhb", 29),
    )


@lru_cache(maxsize=2)
def exe_card():
    cw, ch = 620, 132
    out = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    out.alpha_composite(rounded_sprite(cw, ch, 30, (9, 25, 47, 238), rg(CYAN, 145), 2))
    d = ImageDraw.Draw(out)
    d.line((239, 27, 239, ch - 27), fill=rg(CYAN, 62), width=2)
    exe = line_sprite(T((".exe", G_CYAN)), "en", 86)
    place(out, exe, 43, (ch - (ink_bbox(exe)[3] - ink_bbox(exe)[1])) / 2 - 2)
    main = line_sprite(T(("单个可执行文件", WHITE)), "zhb", 38)
    sub = line_sprite(T(("直接运行 · 不附带运行时", (168, 192, 224))), "zhb", 30)
    place(out, main, 270, 24)
    place(out, sub, 270, 78)
    return out


def scene_native(layer, u, dur):
    kicker, t1, t2, lead, tiny = native_bits()
    reveal(layer, kicker, 112, 158, u, 0.08, 0.38, dx=-18, dy=0)
    y = 219
    reveal(layer, t1, 112, y, u, 0.16, 0.46, dx=-26, dy=18)
    y += ink_bbox(t1)[3] - ink_bbox(t1)[1] + 13
    reveal(layer, t2, 112, y, u, 0.30, 0.46, dx=-26, dy=18)
    y += ink_bbox(t2)[3] - ink_bbox(t2)[1] + 28
    reveal(layer, lead, 112, y, u, 2.35, 0.42, dx=0, dy=16)
    card = exe_card()
    if u >= 4.10:
        p = ease_back(clamp((u - 4.10) / 0.42))
        place(layer, card, 110, 630 + (1 - p) * 28, ease_out(clamp((u - 4.10) / 0.22)))
    if u >= 4.47:
        a = ease_out(clamp((u - 4.47) / 0.30))
        place(layer, tiny, 154, 796 + (1 - a) * 10, a)
    # real welcome screen, not a redrawing
    wobj = win(LIVE / "01_welcome.png", 920, CYAN)
    spr, pad, cw, ch = wobj
    p = ease_out(clamp((u - 0.12) / 0.56))
    if p > 0:
        dy = 5 * math.sin(u * 1.1)
        paste_window(layer, wobj, 936, 225 + dy, p, dx=(1 - p) * 110)
    lab = tag_sprite("界面实录 · 欢迎页", CYAN)
    if u >= 0.30:
        a = ease_out(clamp((u - 0.30) / 0.32))
        paste(layer, lab, 956, 161 + (1 - a) * 8, a)


# --------------------------------------------------------------------------
# Scene 3 — multi-provider, multiple protocols
# --------------------------------------------------------------------------
@lru_cache(maxsize=16)
def provider_card(name, accent, is_default=False):
    cw, ch = 370, 112
    fill = (10, 35, 56, 245) if is_default else (8, 21, 42, 236)
    outline = rg(accent, 190 if is_default else 100)
    out = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    out.alpha_composite(rounded_sprite(cw, ch, 28, fill, outline, 2))
    d = ImageDraw.Draw(out)
    # luminous state dot on the left
    d.ellipse((26, ch // 2 - 13, 52, ch // 2 + 13), fill=rg(accent, 39))
    d.ellipse((32, ch // 2 - 7, 46, ch // 2 + 7), fill=rg(accent, 250))
    ns = line_sprite(T((name, (243, 249, 255))), "en", 41)
    place(out, ns, 68, (ch - (ink_bbox(ns)[3] - ink_bbox(ns)[1])) / 2 - 1)
    if is_default:
        badge = line_sprite(T(("默认", (30, 25, 14))), "zhb", 25)
        bw = int((ink_bbox(badge)[2] - ink_bbox(badge)[0]) + 34)
        bx = 68 + int(font("en", 41).getlength(name)) + 13
        out.alpha_composite(rounded_sprite(bw, 38, 19, rg(AMBER, 242)), (bx, ch // 2 - 19))
        bb = ink_bbox(badge)
        place(out, badge, bx + (bw - (bb[2] - bb[0])) / 2, ch // 2 - (bb[3] - bb[1]) / 2)
    return out


@lru_cache(maxsize=4)
def model_bits():
    return (
        line_sprite(T(("MULTI-PROTOCOL", (182, 165, 255)), ("  /  ", (102, 121, 160)), ("BYOK", (204, 220, 245))), "mono", 30),
        line_sprite(T(("多协议", WHITE)), "zhb", 130),
        line_sprite(T(("随你选", ("grad", (124, 233, 255), (177, 144, 255)))), "zhb", 138),
        line_sprite(T(("默认 DeepSeek，多服务自由切换。", SOFT)), "zhb", 44),
    )


def scene_models(layer, u, dur):
    kicker, t1, t2, lead = model_bits()
    reveal(layer, kicker, 112, 157, u, 0.07, 0.38, dx=-18, dy=0)
    y = 219
    reveal(layer, t1, 112, y, u, 0.15, 0.44, dx=-24, dy=18)
    y += ink_bbox(t1)[3] - ink_bbox(t1)[1] + 7
    reveal(layer, t2, 112, y, u, 0.70, 0.48, dx=-24, dy=20)
    y += ink_bbox(t2)[3] - ink_bbox(t2)[1] + 29
    reveal(layer, lead, 112, y, u, 0.66, 0.44, dx=0, dy=14)
    cards = [
        ("DeepSeek", CYAN, True, 0.62),
        ("OpenAI", MINT, False, 1.55),
        ("Anthropic", AMBER, False, 2.00),
        ("Gemini", VIOLET, False, 2.45),
    ]
    for i, (name, accent, default, delay) in enumerate(cards):
        col, row = i % 2, i // 2
        x, yy = 108 + col * 394, 618 + row * 132
        spr = provider_card(name, accent, default)
        if u >= delay:
            p = clamp((u - delay) / 0.42)
            e = ease_back(p)
            paste(layer, spr, x, yy + (1 - e) * 24, ease_out(clamp(p / 0.72)))
    # settings screen, deliberately shown without any credential
    wobj = win(ASSETS / "api-settings.png", 880, VIOLET)
    spr, pad, cw, ch = wobj
    p = ease_out(clamp((u - 0.15) / 0.58))
    if p > 0:
        dy = 5 * math.sin(u * 1.16 + 0.4)
        paste_window(layer, wobj, 950, 224 + dy, p, dx=(1 - p) * 110)
    lab = tag_sprite("API 设置实录 · 官方协议配置", VIOLET)
    if u >= 0.35:
        a = ease_out(clamp((u - 0.35) / 0.32))
        paste(layer, lab, 972, 160 + (1 - a) * 8, a)


# --------------------------------------------------------------------------
# Scene 4 — natural language becomes a tool call
# --------------------------------------------------------------------------
PROMPT_TEXT = "新建 hello.txt，写两行。"
TYPE_START = 1.62
TYPE_DUR = 2.20


@lru_cache(maxsize=4)
def ask_bits():
    return (
        line_sprite(T(("FROM PROMPT", (255, 215, 143)), ("  /  ", (120, 113, 106)), ("TO ACTION", (220, 229, 247))), "mono", 30),
        line_sprite(T(("说句话，", WHITE)), "zhb", 108),
        line_sprite(T(("它就调用工具。", ("grad", (120, 233, 255), (112, 244, 205)))), "zhb", 100),
        line_sprite(T(("自然语言", (137, 229, 252)), ("  →  ", AMBER), ("工具调用", (137, 229, 252))), "zhb", 48),
        line_sprite(T(("你的指令", (255, 211, 132))), "zhb", 30),
    )


def scene_ask(layer, u, dur):
    kicker, t1, t2, trans, label = ask_bits()
    reveal(layer, kicker, 112, 157, u, 0.07, 0.38, dx=-18, dy=0)
    y = 220
    reveal(layer, t1, 112, y, u, 0.14, 0.45, dx=-24, dy=18)
    y += ink_bbox(t1)[3] - ink_bbox(t1)[1] + 6
    reveal(layer, t2, 112, y, u, 0.32, 0.48, dx=-24, dy=18)
    y += ink_bbox(t2)[3] - ink_bbox(t2)[1] + 27
    reveal(layer, trans, 112, y, u, 0.94, 0.42, dx=0, dy=12)

    # prompt composer card, with a character-by-character typewriter
    bx, by, bw, bh = 108, 532, 760, 162
    if u >= 0.50:
        a = ease_out(clamp((u - 0.50) / 0.34))
        card = rounded_sprite(bw, bh, 32, (10, 24, 44, 238), rg(AMBER, 145), 2)
        paste(layer, card, bx, by + (1 - a) * 22, a)
        place(layer, label, bx + 40, by + 23, a)
        p = clamp((u - TYPE_START) / TYPE_DUR)
        n = int(round(p * len(PROMPT_TEXT)))
        prefix = PROMPT_TEXT[:n]
        if prefix:
            ts = line_sprite(T((prefix, (247, 251, 255))), "zhb", 50)
            place(layer, ts, bx + 40, by + 66)
        # blinking amber insertion caret
        if u >= TYPE_START and (p < 1.0 or (u * 1.6) % 1 < 0.45):
            ink_w = font("zhb", 50).getlength(prefix)
            cxp = bx + 40 + ink_w + 3
            d = ImageDraw.Draw(layer)
            d.rounded_rectangle((cxp, by + 68, cxp + 3, by + 116), radius=1, fill=rg(AMBER, 230))

    # real typed-prompt capture with the input box highlighted
    wobj = win(LIVE / "02_prompt_typed.png", 910, AMBER)
    spr, pad, cw, ch = wobj
    wx, wy = 948, 228
    p = ease_out(clamp((u - 0.15) / 0.58))
    if p > 0:
        dyi = 5 * math.sin(u * 1.18 + 0.9)
        paste_window(layer, wobj, wx, wy + dyi, p, dx=(1 - p) * 105)
        # OCR-verified input rectangle in the 1680×1140 source capture
        s = 910 / 1680
        hx = wx + 481 * s - 7
        hy = wy + 990 * s - 7 + dyi
        hw = (1324 - 481) * s + 14
        hh = (1047 - 990) * s + 14
        if u >= 1.04:
            ha = ease_out(clamp((u - 1.04) / 0.35))
            pulse = 0.60 + 0.25 * math.sin((u - 1.04) * 4.8)
            hl = Image.new("RGBA", (int(hw) + 16, int(hh) + 16), (0, 0, 0, 0))
            hd = ImageDraw.Draw(hl)
            hd.rounded_rectangle((8, 8, 8 + hw, 8 + hh), radius=12, fill=rg(AMBER, int(use_clamped(14 + 8 * pulse, 0, 255))), outline=rg(AMBER, int(240 * pulse + 80)), width=4)
            paste(layer, hl, hx - 8, hy - 8, ha)
    lab = tag_sprite("实拍 · 提示词已输入", AMBER)
    if u >= 0.34:
        a = ease_out(clamp((u - 0.34) / 0.32))
        paste(layer, lab, 970, 165 + (1 - a) * 8, a)


def use_clamped(v, a, b):
    return max(a, min(b, v))


# --------------------------------------------------------------------------
# Scene 5 — real API round-trip proof
# --------------------------------------------------------------------------
@lru_cache(maxsize=4)
def real_bits():
    return (
        line_sprite(T(("REAL API CALL", AMBER), ("   /   ", (128, 113, 99)), ("LIVE DEMO", (223, 231, 246))), "mono", 32),
        line_sprite(T(("这是真实的 ", WHITE), ("API 调用", CYAN), ("，", WHITE), ("不是模拟！", G_AY)), "zhb", 76),
        pill_sprite("API 实录 · 18:41:07 · 真实写入与读回", MINT, 32, 60),
    )


def scene_real(layer, u, dur):
    kicker, title, proof = real_bits()
    reveal_cx(layer, kicker, W / 2, 132, u, 0.07, 0.38, dx=0, dy=-8)
    reveal_cx(layer, title, W / 2, 186, u, 0.16, 0.48, dx=0, dy=20)
    items = [
        (LIVE / "03_tool_write_success.png", "01  写入", MINT, 0.18),
        (LIVE / "04_tool_read_success.png", "02  读回", CYAN, 0.72),
        (LIVE / "06_final_answer.png", "03  确认", AMBER, 1.26),
    ]
    cw, x0, gap = 580, 60, 30
    for i, (path, label, accent, delay) in enumerate(items):
        x = x0 + i * (cw + gap)
        lab = tag_sprite(label, accent, 29)
        if u >= delay:
            p = clamp((u - delay) / 0.44)
            e = ease_back(p)
            # label and evidence enter together; the screenshot carries a border in its accent.
            lw = ink_bbox(lab)
            paste(layer, lab, x + 2, 315 + (1 - e) * 14, ease_out(clamp(p / 0.7)))
            wobj = win(path, cw, accent)
            paste_window(layer, wobj, x, 372 + (1 - e) * 28, ease_out(clamp(p / 0.75)))
    if u >= 3.18:
        a = ease_out(clamp((u - 3.18) / 0.42))
        # the proof pill was sized from its own text; center the whole capsule
        paste(layer, proof, (W - proof.width) / 2, 823 + (1 - a) * 12, a)
    # underline glint under the headline after the second half is spoken
    if u >= 2.72:
        a = ease_out(clamp((u - 2.72) / 0.45))
        d = ImageDraw.Draw(layer)
        half = int(150 * a)
        d.rounded_rectangle((W // 2 - half, 290, W // 2 + half, 293), radius=1, fill=rg(AMBER, int(180 * a)))


# --------------------------------------------------------------------------
# Scene 6 — three permission boundaries
# --------------------------------------------------------------------------
PERMISSIONS = [
    dict(no="01", accent=CYAN, code="read-only", title="仅可查看", desc=["读取文件 · 列目录", "搜索工作区", "禁止写入、执行命令"]),
    dict(no="02", accent=VIOLET, code="workspace-write", title="工作区内修改", desc=["允许工作区内写入", "仍禁用 shell 命令", "适合常规文件任务"]),
    dict(no="03", accent=AMBER, code="danger-full-access", title="完全权限", desc=["任意路径读写", "执行命令 · 后台任务", "桌面 · 剪贴板 · 联网"]),
]


@lru_cache(maxsize=3)
def permission_card(i):
    # Palette here is always RGB tuples, so build directly with RGB accents.
    item = PERMISSIONS[i]
    accent = item["accent"]
    cw, ch = 560, 484
    out = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    out.alpha_composite(rounded_sprite(cw, ch, 30, (8, 21, 42, 240), rg(accent, 140), 2))
    d = ImageDraw.Draw(out)
    # top accent rail and number
    d.rounded_rectangle((36, 32, 132, 38), radius=3, fill=rg(accent, 248))
    num = line_sprite(T((item["no"], ("grad", (240, 248, 255), accent))), "en", 86)
    place(out, num, 36, 57)
    # monospace capability tag, right aligned
    codes = line_sprite(T((item["code"], accent)), "mono", 25)
    cb = ink_bbox(codes)
    tr_w, tr_h = int((cb[2] - cb[0]) + 42), 45
    tx, ty = cw - 36 - tr_w, 67
    out.alpha_composite(rounded_sprite(tr_w, tr_h, 12, (12, 28, 49, 235), rg(accent, 115), 1), (tx, ty))
    place(out, codes, tx + 21, ty + (tr_h - (cb[3] - cb[1])) / 2)
    title = line_sprite(T((item["title"], WHITE)), "zhb", 58)
    place(out, title, 36, 163)
    d.line((36, 242, cw - 36, 242), fill=rg(accent, 58), width=2)
    for j, txt in enumerate(item["desc"]):
        # colon-free small bullets make the three cards scannable at video speed.
        col = (221, 232, 248) if j == 0 else ((172, 193, 223) if j == 1 else (155, 178, 211))
        sp = line_sprite(T((txt, col)), "zhb", 36)
        yy = 276 + j * 55
        dd = ImageDraw.Draw(out)
        dd.ellipse((39, yy + 20, 47, yy + 28), fill=rg(accent, 190))
        place(out, sp, 62, yy)
    return out


@lru_cache(maxsize=4)
def guard_bits():
    return (
        line_sprite(T(("PERMISSION BOUNDARIES", (133, 231, 213)), ("   /   ", (98, 124, 151)), ("CHECKED AT ACTION TIME", (198, 215, 241))), "mono", 30),
        line_sprite(T(("三档权限，逐次校验。", WHITE)), "zhb", 88),
        line_sprite(T(("程序级校验", (120, 237, 216)), ("  ·  行动前拦截，不是提示词约束", (205, 221, 243))), "zhb", 42),
    )


def scene_guard(layer, u, dur):
    kicker, title, foot = guard_bits()
    reveal_cx(layer, kicker, W / 2, 132, u, 0.07, 0.38, dx=0, dy=-8)
    reveal_cx(layer, title, W / 2, 182, u, 0.15, 0.46, dx=0, dy=20)
    for i, item in enumerate(PERMISSIONS):
        delay = [0.58, 1.44, 2.36][i]
        if u >= delay:
            p = clamp((u - delay) / 0.46)
            e = ease_back(p)
            spr = permission_card(i)
            paste(layer, spr, 88 + i * 592, 324 + (1 - e) * 30, ease_out(clamp(p / 0.70)))
    reveal_cx(layer, foot, W / 2, 849, u, 3.16, 0.42, dx=0, dy=14)


# --------------------------------------------------------------------------
# Scene 7 — transparent reasoning and tool trace
# --------------------------------------------------------------------------
@lru_cache(maxsize=16)
def check_sprite(accent, size=48):
    out = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(out)
    d.ellipse((2, 2, size - 3, size - 3), fill=rg(accent, 26), outline=rg(accent, 192), width=2)
    pts = [(size * 0.28, size * 0.52), (size * 0.43, size * 0.66), (size * 0.73, size * 0.36)]
    d.line(pts, fill=rg(accent, 255), width=4, joint="curve")
    return out


@lru_cache(maxsize=4)
def trace_bits():
    return (
        line_sprite(T(("TRANSPARENT BY DESIGN", (122, 234, 211)), ("   /   ", (95, 124, 152)), ("TRACEABLE", (187, 213, 244))), "mono", 30),
        line_sprite(T(("每一步，", WHITE)), "zhb", 104),
        line_sprite(T(("都有迹可循。", ("grad", (104, 235, 255), (110, 244, 207)))), "zhb", 106),
    )


def scene_trace(layer, u, dur):
    kicker, t1, t2 = trace_bits()
    reveal(layer, kicker, 112, 154, u, 0.07, 0.38, dx=-18, dy=0)
    y = 218
    reveal(layer, t1, 112, y, u, 0.15, 0.45, dx=-24, dy=18)
    y += ink_bbox(t1)[3] - ink_bbox(t1)[1] + 8
    reveal(layer, t2, 112, y, u, 0.29, 0.48, dx=-24, dy=18)
    rows = [("思考与回答分开", CYAN, 0.52), ("工具调用完整留痕", MINT, 1.18), ("会话也能接着聊", AMBER, 2.62)]
    for i, (text, accent, delay) in enumerate(rows):
        if u >= delay:
            p = ease_out(clamp((u - delay) / 0.38))
            yy = 526 + i * 102
            xx = 114 + (1 - p) * 14
            check = check_sprite(accent, 46)
            paste(layer, check, xx, yy + 1, p)
            sp = line_sprite(T((text, (224, 236, 251))), "zhb", 43)
            place(layer, sp, xx + 64, yy + 4, p)
    # main evidence window: the real 'thinking / tool calls' screen
    wmain = win(LIVE / "05_final_steps.png", 860, CYAN)
    sp, pad, cw, ch = wmain
    p = ease_out(clamp((u - 0.14) / 0.55))
    if p > 0:
        dy = 4 * math.sin(u * 1.12)
        paste_window(layer, wmain, 944, 222 + dy, p, dx=(1 - p) * 110)
    lab = tag_sprite("实拍 · 思考与回答分开", CYAN)
    if u >= 0.34:
        a = ease_out(clamp((u - 0.34) / 0.32))
        paste(layer, lab, 968, 165 + (1 - a) * 8, a)
    # overlapping detail: actual tool log with call arguments and result
    wsmall = win(LIVE / "07_tool_log.png", 470, AMBER, 22)
    sp, pad, cw, ch = wsmall
    if u >= 1.20:
        pp = ease_back(clamp((u - 1.20) / 0.46))
        dy = 4 * math.sin(u * 1.36 + 0.6)
        paste_window(layer, wsmall, 1300, 580 + dy + (1 - pp) * 22, ease_out(clamp((u - 1.20) / 0.25)))
        ops = tag_sprite("工具调用 · 完整留痕", AMBER, 27)
        paste(layer, ops, 1314, 539 + dy, ease_out(clamp((u - 1.32) / 0.30)))


# --------------------------------------------------------------------------
# Scene 8 — call to action, URL kept readable to the final frame
# --------------------------------------------------------------------------
URL = "https://github.com/YuanDian-OVO/YuanAgent"


@lru_cache(maxsize=4)
def cta_bits():
    return (
        line_sprite(T(("OPEN SOURCE", (129, 237, 216)), ("   ·   ", (93, 119, 150)), ("BUILT FOR WINDOWS 7", (187, 209, 239))), "mono", 30),
        line_sprite(T(("YuanAgent", ("grad", (250, 253, 255), (92, 225, 255)))), "en", 170),
        line_sprite(T(("给老电脑，一副", WHITE), ("新的手脚", ("grad", (113, 230, 255), (115, 246, 204))), ("。", WHITE)), "zhb", 76),
        line_sprite(T(("GITHUB  ·  项目地址", (128, 225, 249))), "zhb", 28),
        line_sprite(T((URL, ("grad", (247, 253, 255), (122, 230, 255)))), "en", 60),
    )


@lru_cache(maxsize=1)
def cta_card():
    cw, ch = 1480, 162
    out = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    out.alpha_composite(rounded_sprite(cw, ch, 38, (8, 24, 44, 241), rg(CYAN, 172), 2))
    d = ImageDraw.Draw(out)
    # tiny concentric orbit marks at left, a quiet visual anchor rather than decoration
    for r, al in [(20, 150), (32, 74)]:
        d.ellipse((52 - r, ch // 2 - r, 52 + r, ch // 2 + r), outline=rg(CYAN, al), width=2)
    d.ellipse((47, ch // 2 - 5, 57, ch // 2 + 5), fill=rg(MINT, 240))
    return out


def scene_cta(layer, u, dur):
    kicker, word, slogan, glabel, url = cta_bits()
    reveal_cx(layer, kicker, W / 2, 112, u, 0.08, 0.42, dx=0, dy=-8)
    # icon glows on a calm breathing cycle; orbit satellites supply gentle motion.
    cx, cy = W / 2, 258
    gl = radial_sprite(660, (53, 188, 225))
    paste(layer, gl, cx - 330, cy - 330, 0.50 + 0.055 * math.sin(u * 1.4))
    draw_orbits(layer, cx + 2, cy + 7, u, 0.61)
    p = ease_back(clamp((u - 0.04) / 0.52))
    size = int(round((196 + 4 * math.sin(u * 1.55)) * (0.80 + 0.20 * p)))
    paste(layer, icon_at(size), cx - size / 2, cy - size / 2, ease_out(clamp((u - 0.04) / 0.28)))
    # wordmark and promise
    reveal_cx(layer, word, W / 2, 365, u, 0.17, 0.48, dx=0, dy=24)
    reveal_cx(layer, slogan, W / 2, 546, u, 0.39, 0.46, dx=0, dy=18)
    # URL card: the final 3+ seconds are completely static and maximally legible.
    if u >= 0.74:
        pp = ease_back(clamp((u - 0.74) / 0.48))
        ye = 686 + (1 - pp) * 26
        a = ease_out(clamp((u - 0.74) / 0.28))
        glow = shadow_sprite((1520, 202), (20, 16, 1500, 180), 46, 22, CYAN, 0.20)
        paste(layer, glow, 200, ye - 20, a)
        paste(layer, cta_card(), 220, ye, a)
        gb = ink_bbox(glabel)
        place(layer, glabel, W / 2 - (gb[2] - gb[0]) / 2, ye + 24, a)
        ub = ink_bbox(url)
        place(layer, url, W / 2 - (ub[2] - ub[0]) / 2, ye + 68, a)


SCENE_FUNCS = [scene_hook, scene_native, scene_models, scene_ask, scene_real, scene_guard, scene_trace, scene_cta]


def current_scene(t):
    for i, s in enumerate(SCENES):
        if t < s["end"] or i == len(SCENES) - 1:
            return i
    return len(SCENES) - 1


def render_frame(fi, with_captions=True):
    t = fi / FPS
    CURRENT_T[0] = t
    si = current_scene(t)
    s = SCENES[si]
    u, dur = t - s["start"], s["end"] - s["start"]
    frame = BASES[si].copy()
    frame.alpha_composite(header_sprite())
    layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    SCENE_FUNCS[si](layer, u, dur)
    a_in = ease_out(clamp(u / 0.22))
    # The URL card is the end card: hold it at full strength through the last
    # frame (no half-faded terminal frame or abrupt dim-out under the voice).
    a_out = 1.0 if si == len(SCENES) - 1 else ease_out(clamp((dur - u) / 0.14))
    fa = a_in * a_out
    if fa < 0.999:
        la = with_alpha(layer, fa)
        if la is not None:
            frame.alpha_composite(la)
    else:
        frame.alpha_composite(layer)
    if with_captions and si in (1, 2, 3, 4, 5, 6):
        # The opening and the final URL card carry their own slogans instead of
        # duplicating a bottom subtitle over the hero.
        add_caption_progress(frame, si, t)
    elif with_captions:
        # keep the slim progress rail, but not a redundant caption on 1 and 8
        add_progress_only(frame, t)
    return frame.convert("RGB")


def add_progress_only(frame, t):
    ov = Image.new("RGBA", (W, 24), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    y, x0, x1 = 10, 100, 1820
    d.line((x0, y, x1, y), fill=(94, 128, 176, 86), width=3)
    xp = int(x0 + (x1 - x0) * clamp(t / DURATION))
    d.line((x0, y, xp, y), fill=rg(CYAN, 222), width=4)
    d.ellipse((xp - 5, y - 5, xp + 5, y + 5), fill=rg(CYAN, 245))
    frame.alpha_composite(ov, (0, 1043))


def make_contact_sheet(paths, out_path, cols=4, cell_w=480):
    thumbs = []
    for p in paths:
        im = Image.open(p).convert("RGB")
        th = int(round(im.height * cell_w / im.width))
        thumbs.append(im.resize((cell_w, th), Image.Resampling.LANCZOS))
    rows = math.ceil(len(thumbs) / cols)
    ch = thumbs[0].height
    sheet = Image.new("RGB", (cols * cell_w + (cols + 1) * 12, rows * ch + (rows + 1) * 12), (3, 7, 15))
    for i, im in enumerate(thumbs):
        x = 12 + (i % cols) * (cell_w + 12)
        y = 12 + (i // cols) * (ch + 12)
        sheet.paste(im, (x, y))
    sheet.save(out_path)
    return out_path


def encode(path_out, audio_path, ffmpeg, start=0, end=N_FRAMES):
    out = Path(path_out)
    out.parent.mkdir(parents=True, exist_ok=True)
    cmd = [
        ffmpeg, "-hide_banner", "-loglevel", "warning", "-y",
        "-f", "rawvideo", "-vcodec", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}", "-r", str(FPS), "-i", "-",
        "-i", str(audio_path),
        "-map", "0:v:0", "-map", "1:a:0",
        "-vf", "scale=out_color_matrix=bt709:out_range=tv",
        "-c:v", "libx264", "-preset", "medium", "-crf", "16", "-pix_fmt", "yuv420p",
        "-profile:v", "high", "-level", "4.1",
        "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-color_range", "tv",
        "-c:a", "aac", "-b:a", "256k", "-ar", "48000",
        "-shortest", "-movflags", "+faststart",
        "-metadata", "title=YuanAgent｜给 Windows 7 装个能动手的 AI Agent",
        "-metadata", "comment=Real Windows 7 desktop-agent capture. AI narration and original generated soundtrack.",
        str(out),
    ]
    proc = subprocess.Popen(cmd, stdin=subprocess.PIPE)
    t0 = time.time()
    try:
        for fi in range(start, end):
            img = render_frame(fi)
            proc.stdin.write(img.tobytes())
            if fi % 45 == 0 or fi == end - 1:
                elapsed = time.time() - t0
                rate = (fi - start + 1) / max(elapsed, 0.001)
                print(f"frame {fi + 1}/{end} | {rate:.1f} fps | {elapsed:.1f}s elapsed", flush=True)
        proc.stdin.close()
        rc = proc.wait()
        if rc != 0:
            raise RuntimeError(f"ffmpeg exited with {rc}")
    except Exception:
        try:
            proc.stdin.close()
        except Exception:
            pass
        proc.wait()
        raise
    print(f"WROTE {out} in {time.time() - t0:.1f}s", flush=True)


def main():
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(PROMO / "YuanAgent_宣传片.mp4"))
    ap.add_argument("--audio", default=str(AUDIO / "mix_final.wav"))
    ap.add_argument("--ffmpeg", default="ffmpeg")
    ap.add_argument("--still-dir", default=str(PROMO / "qa"))
    ap.add_argument("--stills", nargs="*", type=int, help="frame indices to render as PNGs; no encode")
    ap.add_argument("--sheet", action="store_true", help="also write a contact sheet of the stills")
    ap.add_argument("--start", type=int, default=0)
    ap.add_argument("--end", type=int, default=N_FRAMES)
    args = ap.parse_args()
    if args.stills is not None:
        outdir = Path(args.still_dir)
        outdir.mkdir(parents=True, exist_ok=True)
        paths = []
        for fi in args.stills:
            im = render_frame(fi)
            p = outdir / f"frame_{fi:04d}.png"
            im.save(p)
            paths.append(p)
            print(f"STILL {p}", flush=True)
        if args.sheet and paths:
            sp = make_contact_sheet(paths, outdir / "contact_sheet.jpg")
            print(f"SHEET {sp}", flush=True)
    else:
        encode(args.out, args.audio, args.ffmpeg, args.start, args.end)


if __name__ == "__main__":
    main()
