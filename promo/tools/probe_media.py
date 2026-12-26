from pathlib import Path
from collections import Counter
from PIL import Image

BASE = Path(__file__).resolve().parents[1] / "captures"
for rel in ["current/00_app_icon.png", "current/01_welcome.png", "live/06_final_answer.png", "live/07_tool_log.png"]:
    im = Image.open(BASE / rel).convert("RGBA")
    print("\n", rel, im.size)
    rgb = im.convert("RGB").resize((84, 57))
    print("dominant:", Counter(rgb.getdata()).most_common(12))
    if im.mode == "RGBA":
        alpha = im.getchannel("A")
        print("alpha extrema", alpha.getextrema(), "bbox", alpha.getbbox())
    w, h = im.size
    pts = [(0, 0), (w//2, 0), (0, h//2), (w//2, h//2), (w-1, h-1), (30, 300), (300, 300), (w-300, h-300)]
    print("samples:", [(p, im.getpixel(p)) for p in pts])
    if rel.endswith("01_welcome.png"):
        for y in range(0, h, 100):
            row = [im.getpixel((x, y))[:3] for x in (10, 280, 520, 900, 1400, 1600)]
            print("row", y, row)
