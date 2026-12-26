"""Balance narration over the synthesized score and write a 48 kHz premaster."""
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
AUDIO = ROOT / "audio"


def read(path):
    with wave.open(str(path), "rb") as w:
        assert w.getframerate() == 48000
        ch = w.getnchannels()
        sw = w.getsampwidth()
        raw = w.readframes(w.getnframes())
    if sw == 2:
        d = np.frombuffer(raw, dtype="<i2").astype(np.float32) / 32768.0
    elif sw == 3:
        b = np.frombuffer(raw, dtype=np.uint8).reshape(-1, 3).astype(np.int32)
        val = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)
        val = (val ^ (1 << 23)) - (1 << 23)
        d = val.astype(np.float32) / 8388608.0
    else:
        raise ValueError(sw)
    return d.reshape(-1, ch)


def write(path, data):
    pcm = (np.clip(data, -0.999, 0.999) * 32767).astype("<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(data.shape[1])
        w.setsampwidth(2)
        w.setframerate(48000)
        w.writeframes(pcm.tobytes())


def main():
    v = read(AUDIO / "narration.wav")
    m = read(AUDIO / "bgm.wav")
    if v.shape[1] == 1:
        v = np.repeat(v, 2, axis=1)
    n = min(len(v), len(m))
    v, m = v[:n], m[:n]
    # Follow the voice: tuck the music ~3 dB under speech, breathe in the gaps.
    mono = np.max(np.abs(v), axis=1)
    win = int(0.045 * 48000)
    env = np.convolve(mono, np.ones(win, dtype=np.float32) / win, mode="same")
    env = np.convolve(env, np.ones(win, dtype=np.float32) / win, mode="same")
    level = np.clip(env / 0.035, 0.0, 1.0)
    music_gain = 0.235 - 0.080 * level
    mix = v + m * music_gain[:, None].astype(np.float32)
    pk = float(np.max(np.abs(mix)))
    print(f"premaster: {len(mix)/48000:.3f}s peak {pk:.4f}, voice peak {np.max(np.abs(v)):.4f}, bgm peak {np.max(np.abs(m)):.4f}")
    if pk > 0.98:
        mix *= 0.98 / pk
    write(AUDIO / "mix_premaster.wav", mix)
    print(f"music gain: speech {music_gain[level > 0.8].min():.3f}–{music_gain[level > 0.8].max():.3f}, gaps {music_gain[level < 0.1].mean():.3f}")


if __name__ == "__main__":
    main()
