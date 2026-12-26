# -*- coding: utf-8 -*-
"""Rebuild the Orbital Spark material pack and its 1920 px review contact sheet.

Run with the bundled Python (Pillow + numpy). Raw demo_*.png captures are never
edited; current/ holds byte-identical copies plus a 512 px transparent master
icon and the separately generated preview sheet.
"""
from __future__ import annotations

import random
import shutil
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

PROMO = Path(__file__).resolve().parents[1]
REPO = PROMO.parent
CAPTURES = PROMO / "captures"
OUT = CAPTURES / "current"
ICON_MASTER = REPO / "assets" / "app-icon" / "png" / "yuanagent-icon-512.png"
BUILD_DATE = "2026-12-26"

# (raw capture, material filename, number, caption title, caption subtitle)
SHOTS = [
    (
        "demo_welcome.png",
        "01_welcome.png",
        "01",
        "欢迎页 · deepseek-flash",
        "「今天，想完成什么？」· 三张建议卡 · 工作区内修改",
    ),
    (
        "demo_model_menu.png",
        "02_model_menu.png",
        "02",
        "对话模型菜单",
        "选择已保存的模型立即生效 · 当前服务 deepseek-flash",
    ),
    (
        "demo_permission_menu.png",
        "03_permission_menu.png",
        "03",
        "Agent 权限菜单",
        "仅可查看 / 工作区内修改 / 完全权限",
    ),
    (
        "demo_api_settings.png",
        "04_api_settings.png",
        "04",
        "模型与 API 设置",
        "OpenAI Chat · 支持工具调用 · Windows DPAPI 加密保存",
    ),
    (
        "demo_api_advanced.png",
        "05_api_advanced_deepseek.png",
        "05",
        "高级设置 · DeepSeek 官方 API",
        "api.deepseek.com/chat/completions · deepseek-flash",
    ),
]

# Design tokens — deep space + icy blue / violet, derived from Orbital Spark.
W, H = 1920, 1256
PAD, GAP = 54, 24
TILE_W, TILE_H = 588, 399
GRID_TOP, ROW_STRIDE = 212, 484
RADIUS = 13
WHITE = (243, 247, 255, 255)
ICE = (154, 224, 255, 255)
MUTED = (146, 168, 205, 255)
DIM = (111, 133, 174, 255)
ACCENT = (126, 220, 255, 255)

FONT_DIR = Path(r"C:\Windows\Fonts")


def font(name: str, size: int) -> ImageFont.FreeTypeFont:
    return ImageFont.truetype(str(FONT_DIR / name), size)


F_BRAND = font("seguisb.ttf", 68)
F_CN_BOLD = font("msyhbd.ttc", 40)
F_HEAD_SUB = font("msyh.ttc", 23)
F_HEAD_SMALL = font("msyh.ttc", 20)
F_MONO = font("consola.ttf", 18)
F_MONO_BOLD = font("consolab.ttf", 20)
F_CAP_TITLE = font("msyhbd.ttc", 23)
F_CAP_SUB = font("msyh.ttc", 18)
F_CAP_NUM = font("consolab.ttf", 20)
F_FOOT = font("msyh.ttc", 18)
F_FOOT_SMALL = font("msyh.ttc", 17)
F_PANEL_TAG = font("consolab.ttf", 18)
RESAMPLE = Image.Resampling.LANCZOS


def gradient(w: int, h: int, top: tuple[int, int, int], bottom: tuple[int, int, int]) -> Image.Image:
    t = np.linspace(0.0, 1.0, h, dtype=np.float32)[:, None]
    a = np.array(top, dtype=np.float32)[None, :]
    b = np.array(bottom, dtype=np.float32)[None, :]
    column = a * (1.0 - t) + b * t
    pixels = np.repeat(column[:, None, :], w, axis=1)
    return Image.fromarray(np.clip(pixels, 0, 255).astype(np.uint8), "RGB").convert("RGBA")


def radial_glow(image: Image.Image, cx: float, cy: float, rx: float, ry: float,
                color: tuple[int, int, int], strength: float) -> Image.Image:
    w, h = image.size
    yy = np.arange(h, dtype=np.float32)[:, None]
    xx = np.arange(w, dtype=np.float32)[None, :]
    distance = np.sqrt(((xx - cx) / rx) ** 2 + ((yy - cy) / ry) ** 2)
    falloff = np.clip(1.0 - distance, 0.0, 1.0) ** 2
    base = np.asarray(image.convert("RGB"), dtype=np.float32)
    tint = np.array(color, dtype=np.float32)[None, None, :]
    alpha = (falloff * strength)[:, :, None]
    mixed = base * (1.0 - alpha) + tint * alpha
    return Image.fromarray(np.clip(mixed, 0, 255).astype(np.uint8), "RGB").convert("RGBA")


def stars(image: Image.Image, seed: int, count: int) -> Image.Image:
    overlay = Image.new("RGBA", image.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(overlay)
    rnd = random.Random(seed)
    w, h = image.size
    for _ in range(count):
        x, y = rnd.randrange(12, w - 12), rnd.randrange(12, h - 12)
        radius = rnd.choice((0.6, 0.7, 0.9, 1.1, 1.4))
        alpha = rnd.randrange(18, 70)
        d.ellipse((x - radius, y - radius, x + radius, y + radius), fill=(196, 224, 255, alpha))
    return Image.alpha_composite(image, overlay)


def rounded_mask(w: int, h: int, radius: int, scale: int = 4) -> Image.Image:
    big = Image.new("L", (w * scale, h * scale), 0)
    ImageDraw.Draw(big).rounded_rectangle((0, 0, w * scale - 1, h * scale - 1), radius=radius * scale, fill=255)
    return big.resize((w, h), RESAMPLE)


def rounded_frame(w: int, h: int, radius: int, scale: int = 4) -> Image.Image:
    """Anti-aliased 1 px cool-blue card outline."""
    big = Image.new("RGBA", (w * scale, h * scale), (0, 0, 0, 0))
    inset = scale // 2
    ImageDraw.Draw(big).rounded_rectangle(
        (inset, inset, w * scale - 1 - inset, h * scale - 1 - inset),
        radius=radius * scale,
        outline=(98, 131, 184, 190),
        width=scale,
    )
    return big.resize((w, h), RESAMPLE)


def rounded_photo(image: Image.Image, w: int, h: int, radius: int) -> Image.Image:
    resized = image.convert("RGB").resize((w, h), RESAMPLE)
    mask = rounded_mask(w, h, radius)
    result = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    result.paste(resized, (0, 0), mask)
    return Image.alpha_composite(result, rounded_frame(w, h, radius))


def tracked_width(draw: ImageDraw.ImageDraw, text: str, face: ImageFont.FreeTypeFont, spacing: float) -> float:
    return sum(draw.textlength(ch, font=face) for ch in text) + spacing * max(0, len(text) - 1)


def draw_tracked(draw: ImageDraw.ImageDraw, x: float, y: float, text: str,
                 face: ImageFont.FreeTypeFont, fill: tuple[int, int, int, int], spacing: float) -> None:
    for ch in text:
        draw.text((x, y), ch, font=face, fill=fill)
        x += draw.textlength(ch, font=face) + spacing


def draw_right(draw: ImageDraw.ImageDraw, right: float, y: float, text: str,
               face: ImageFont.FreeTypeFont, fill: tuple[int, int, int, int]) -> None:
    draw.text((right - draw.textlength(text, font=face), y), text, font=face, fill=fill)


def build_icon_panel(w: int, h: int) -> Image.Image:
    """The brand card: Orbital Spark floating over an orbit diagram."""
    panel = gradient(w, h, (9, 13, 36), (23, 19, 62))
    panel = radial_glow(panel, w * 0.50, h * 0.43, 238, 186, (56, 101, 255), 0.50)
    panel = radial_glow(panel, w * 0.67, h * 0.35, 170, 142, (124, 71, 229), 0.28)
    panel = stars(panel, 41, 46)

    # Two softly tilted orbit lines behind the mark.
    for box, angle, alpha, width in (((12, 92, 476, 382), 18, 76, 2), ((38, 70, 450, 404), -26, 34, 1)):
        orbit = Image.new("RGBA", (480, 480), (0, 0, 0, 0))
        od = ImageDraw.Draw(orbit)
        od.ellipse(box, outline=(145, 213, 255, alpha), width=width)
        orbit = orbit.rotate(angle, resample=Image.Resampling.BICUBIC)
        panel.alpha_composite(orbit, (w // 2 - 240, int(h * 0.44) - 240))

    icon = Image.open(ICON_MASTER).convert("RGBA").resize((248, 248), RESAMPLE)
    panel.alpha_composite(icon, ((w - 248) // 2, 57))

    d = ImageDraw.Draw(panel)
    tag = "ORBITAL SPARK"
    tag_font = F_PANEL_TAG
    spacing = 4.2
    tw = tracked_width(d, tag, tag_font, spacing)
    draw_tracked(d, (w - tw) / 2, 330, tag, tag_font, ICE, spacing)

    mask = rounded_mask(w, h, RADIUS)
    cropped = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    cropped.paste(panel, (0, 0), mask)
    return cropped


def fit_font(draw: ImageDraw.ImageDraw, text: str, name: str, start: int, minimum: int, max_width: int) -> ImageFont.FreeTypeFont:
    size = start
    while size > minimum and draw.textlength(text, font=font(name, size)) > max_width:
        size -= 1
    return font(name, size)


def main() -> None:
    if not ICON_MASTER.is_file():
        raise FileNotFoundError(ICON_MASTER)
    for raw, material, *_ in SHOTS:
        source = CAPTURES / raw
        if not source.is_file():
            raise FileNotFoundError(source)
        with Image.open(source) as check:
            if check.size != (1680, 1140):
                raise ValueError(f"{raw}: expected 1680x1140, got {check.size}")

    OUT.mkdir(parents=True, exist_ok=True)
    for old in OUT.iterdir():
        if old.is_file():
            old.unlink()
    shutil.copy2(ICON_MASTER, OUT / "00_app_icon.png")
    for raw, material, *_ in SHOTS:
        source = CAPTURES / raw
        shutil.copy2(source, OUT / material)

    # ---- canvas: deep-space backdrop with restrained aurora glows ----
    sheet = gradient(W, H, (7, 10, 24), (12, 15, 37))
    sheet = radial_glow(sheet, 92, 92, 405, 236, (46, 81, 214), 0.52)
    sheet = radial_glow(sheet, 1690, 8, 520, 290, (87, 48, 190), 0.40)
    sheet = radial_glow(sheet, 1870, 690, 310, 530, (30, 92, 172), 0.15)
    sheet = radial_glow(sheet, 28, 1210, 500, 260, (24, 100, 176), 0.20)
    sheet = stars(sheet, 20261226, 96)
    draw = ImageDraw.Draw(sheet)

    # ---- header: current master mark on the left, pack title on the right ----
    header_icon = Image.open(ICON_MASTER).convert("RGBA").resize((120, 120), RESAMPLE)
    sheet.alpha_composite(header_icon, (PAD, 35))
    draw = ImageDraw.Draw(sheet)
    draw_tracked(draw, 193, 39, "YUANAGENT   /   ORBITAL SPARK", F_MONO, (123, 213, 255, 255), 1.6)
    draw.text((188, 50), "YuanAgent", font=F_BRAND, fill=WHITE)
    draw.text((193, 139), "Windows 7 原生桌面 Agent  ·  界面素材包", font=F_HEAD_SUB, fill=(178, 196, 229, 255))

    right_kicker = "ORBITAL SPARK   //   UI CAPTURE SET   //   2026.12.26"
    rkw = tracked_width(draw, right_kicker, F_MONO, 1.55)
    draw_tracked(draw, W - PAD - rkw, 48, right_kicker, F_MONO, (131, 211, 255, 255), 1.55)
    draw_right(draw, W - PAD, 71, "Orbital Spark · 界面素材包", F_CN_BOLD, WHITE)
    draw_right(draw, W - PAD, 134, "5 张窗口实拍 + 品牌主图标  ·  1680 × 1140 px", F_HEAD_SMALL, (159, 180, 216, 255))

    draw.line((PAD, 190, W - PAD, 190), fill=(36, 48, 88, 255), width=2)
    draw.line((PAD, 190, PAD + 110, 190), fill=(119, 222, 255, 255), width=2)

    # ---- one blurred shadow layer for all six cards ----
    shadow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    sd = ImageDraw.Draw(shadow)
    for r in range(2):
        for c in range(3):
            x = PAD + c * (TILE_W + GAP)
            y = GRID_TOP + r * ROW_STRIDE
            sd.rounded_rectangle((x, y + 15, x + TILE_W - 1, y + TILE_H - 1 + 15), radius=RADIUS, fill=(0, 0, 0, 150))
    sheet = Image.alpha_composite(sheet, shadow.filter(ImageFilter.GaussianBlur(19)))
    draw = ImageDraw.Draw(sheet)

    # ---- six cards: orbital mark + five real captures ----
    positions = [(PAD + (i % 3) * (TILE_W + GAP), GRID_TOP + (i // 3) * ROW_STRIDE) for i in range(6)]
    sheet.alpha_composite(build_icon_panel(TILE_W, TILE_H), positions[0])
    for index, (raw, material, *_rest) in enumerate(SHOTS, start=1):
        with Image.open(CAPTURES / raw) as capture:
            card = rounded_photo(capture, TILE_W, TILE_H, RADIUS)
        sheet.alpha_composite(card, positions[index])

    # ---- captions ----
    draw = ImageDraw.Draw(sheet)
    labels = [
        ("00", "Orbital Spark · 新品牌图标", "512 × 512 px · RGBA 透明底 · 片头 / 角标主标"),
        *[(number, title, subtitle) for _raw, _material, number, title, subtitle in SHOTS],
    ]
    for i, ((x, y), (number, title, subtitle)) in enumerate(zip(positions, labels)):
        cy = y + TILE_H + 12
        draw.rounded_rectangle((x, cy + 1, x + 48, cy + 33), radius=9,
                               fill=(18, 32, 59, 255), outline=(62, 107, 159, 255), width=1)
        nw = draw.textlength(number, font=F_CAP_NUM)
        draw.text((x + 24 - nw / 2, cy + 5), number, font=F_CAP_NUM, fill=ACCENT)
        draw.text((x + 61, cy - 2), title, font=F_CAP_TITLE, fill=(238, 245, 255, 255))
        sub_face = fit_font(draw, subtitle, "msyh.ttc", 18, 15, TILE_W - 62)
        draw.text((x + 61, cy + 33), subtitle, font=sub_face, fill=(144, 166, 204, 255))

    # ---- footer ----
    foot_line = 1188
    draw.line((PAD, foot_line, W - PAD, foot_line), fill=(32, 44, 79, 255), width=1)
    tiny = Image.open(ICON_MASTER).convert("RGBA").resize((26, 26), RESAMPLE)
    sheet.alpha_composite(tiny, (PAD, 1205))
    draw = ImageDraw.Draw(sheet)
    draw.text((PAD + 38, 1206), "YuanAgent · Orbital Spark 素材包", font=F_FOOT, fill=(166, 187, 220, 255))
    note = f"实拍 {BUILD_DATE}  ·  PrintWindow 1680×1140  ·  演示用占位 Key（未发送 API 请求）"
    draw_right(draw, W - PAD, 1207, note, F_FOOT_SMALL, (113, 135, 176, 255))

    preview = OUT / "_contact_sheet.png"
    sheet.convert("RGB").save(preview, optimize=True)
    print("sheet", sheet.size, preview)
    print("files:", sorted(p.name for p in OUT.iterdir()))


if __name__ == "__main__":
    main()
