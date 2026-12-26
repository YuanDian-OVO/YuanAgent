"""Build the narration track and timeline from the separately rendered lines.

Outputs:
  audio/narration_raw.wav  - centered, consistent narration at 48 kHz stereo
  audio/timeline.json      - scene + voice boundaries, shared with render_video.py
"""
import json
import subprocess
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
AUDIO = ROOT / "audio"
VOICE = AUDIO / "voice"
SR = 48000
FPS = 30
LEAD = 0.20
TAIL = 0.32
FINAL_HOLD = 1.12


def decode(path: Path) -> np.ndarray:
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", str(path), "-ac", "1", "-ar", str(SR), "-f", "f32le", "-"],
        check=True, stdout=subprocess.PIPE,
    ).stdout
    return np.frombuffer(raw, dtype="<f4").astype(np.float32)


def trim(x: np.ndarray) -> np.ndarray:
    # -42 dBFS frame gate; add breathing room and short raised-cosine edges.
    hit = np.flatnonzero(np.abs(x) > 0.008)
    if not len(hit):
        raise ValueError("empty voice clip")
    a = max(0, int(hit[0]) - int(0.020 * SR))
    b = min(len(x), int(hit[-1]) + int(0.075 * SR))
    y = x[a:b].copy()
    edge = min(int(0.006 * SR), len(y) // 4)
    ramp = 0.5 - 0.5 * np.cos(np.linspace(0, np.pi, edge, dtype=np.float32))
    y[:edge] *= ramp
    y[-edge:] *= ramp[::-1]
    return y


def write_wav(path: Path, data: np.ndarray):
    path.parent.mkdir(parents=True, exist_ok=True)
    pcm = np.clip(data, -1, 1)
    pcm = (pcm * 32767.0).astype("<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1 if pcm.ndim == 1 else pcm.shape[1])
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(pcm.tobytes())


def main():
    lines = json.loads((VOICE / "lines.json").read_text(encoding="utf-8"))
    clips = []
    for sid, text in lines:
        y = trim(decode(VOICE / f"{sid}.mp3"))
        clips.append((sid, text, y))
        rms = float(np.sqrt(np.mean(y * y)))
        print(f"{sid:10s} {len(y)/SR:6.3f}s peak {np.max(np.abs(y)):.3f} rms {20*np.log10(rms):.1f} dBFS")

    scenes = []
    cursor = 0.0
    for i, (sid, text, y) in enumerate(clips):
        d = len(y) / SR
        start = cursor
        vs = start + LEAD
        ve = vs + d
        end = ve + (FINAL_HOLD if i == len(clips) - 1 else TAIL)
        scenes.append({"id": sid, "text": text, "start": round(start, 6), "voice_start": round(vs, 6),
                       "voice_end": round(ve, 6), "end": round(end, 6), "voice_duration": round(d, 6)})
        cursor = end

    total_frames = int(round(cursor * FPS))
    duration = total_frames / FPS
    buf = np.zeros(int(duration * SR), dtype=np.float32)
    for (sid, text, y), sc in zip(clips, scenes):
        at = int(round(sc["voice_start"] * SR))
        buf[at:at + len(y)] += y

    # Light speech polish: remove rumble, tame resonances, keep a lively top.
    raw_path = AUDIO / "narration_raw.wav"
    polished = AUDIO / "narration.wav"
    write_wav(raw_path, buf)
    af = (
        "highpass=f=75,"
        "equalizer=f=240:t=q:w=1.2:g=-2,"
        "equalizer=f=3200:t=q:w=0.9:g=2.5,"
        "acompressor=threshold=0.125:ratio=2.8:attack=8:release=160:makeup=1.8,"
        "alimiter=limit=0.94"
    )
    subprocess.run(["ffmpeg", "-y", "-v", "error", "-i", str(raw_path), "-af", af, "-ar", "48000", "-ac", "1", "-c:a", "pcm_s24le", str(polished)], check=True)
    timeline = {"fps": FPS, "sample_rate": SR, "duration": duration, "total_frames": total_frames, "scenes": scenes}
    (AUDIO / "timeline.json").write_text(json.dumps(timeline, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"timeline: {duration:.3f}s / {total_frames} frames")
    for sc in scenes:
        print(f"  {sc['id']:10s} {sc['start']:6.2f} → {sc['end']:6.2f}   voice {sc['voice_start']:6.2f} → {sc['voice_end']:6.2f}")


if __name__ == "__main__":
    main()
