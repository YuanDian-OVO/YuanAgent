"""Synthesize narration segments with edge-tts (Microsoft Neural voices).

Usage: set PYTHONPATH to a folder containing edge_tts, then run this script.
The default is a lively Mandarin male voice.  Each line is rendered separately
so picture cuts and captions can be locked to the measured audio.
"""
import argparse
import asyncio
import json
from pathlib import Path

import edge_tts

ROOT = Path(__file__).resolve().parents[1]
LINES = [
    ("01_hook", "给 Windows 7，装个能动手的 AI Agent！"),
    ("02_native", "YuanAgent，原生 C++ 桌面 Agent。不要 Python，不要 Node，一个 exe 就能跑。"),
    ("03_models", "默认 DeepSeek，也接 OpenAI、Anthropic、Gemini，多协议随你选。"),
    ("04_ask", "说句话，它就调用工具。新建 hello.txt，写两行。"),
    ("05_real", "写入，读回，再确认。这是真实的 API 调用，不是模拟！"),
    ("06_guard", "只读、工作区内修改、完全权限。三档边界，动手前逐次校验。"),
    ("07_trace", "思考与回答分开，工具调用留痕，会话也能接着聊。"),
    ("08_cta", "YuanAgent，给老电脑一副新的手脚。GitHub 搜索 YuanAgent，我们下期见！"),
]


async def synth(outdir: Path, voice: str, rate: str, pitch: str):
    outdir.mkdir(parents=True, exist_ok=True)
    for name, text in LINES:
        target = outdir / f"{name}.mp3"
        tts = edge_tts.Communicate(text, voice, rate=rate, pitch=pitch)
        await tts.save(str(target))
        print(f"{target.name}: {target.stat().st_size} bytes", flush=True)
    (outdir / "lines.json").write_text(json.dumps(LINES, ensure_ascii=False, indent=2), encoding="utf-8")
    (outdir / "voice.json").write_text(
        json.dumps({"voice": voice, "rate": rate, "pitch": pitch, "engine": "edge-tts"}, ensure_ascii=False, indent=2),
        encoding="utf-8",
    )


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--outdir", type=Path, default=ROOT / "audio" / "voice")
    ap.add_argument("--voice", default="zh-CN-YunxiNeural")
    ap.add_argument("--rate", default="+8%")
    ap.add_argument("--pitch", default="+0Hz")
    args = ap.parse_args()
    asyncio.run(synth(args.outdir, args.voice, args.rate, args.pitch))
