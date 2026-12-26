"""Original instrumental BGM, synthesized from scratch with numpy.

120 BPM, D-minor colour, warm supersaw pads, pulsing bass, plucked arpeggio,
soft four-on-the-floor percussion and transition impacts cut to the timeline.
No samples, no third-party recordings.
"""
import json
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
AUDIO = ROOT / "audio"
SR = 48000
RNG = np.random.default_rng(20261226)


def midi(n):
    return 440.0 * 2 ** ((n - 69) / 12)


def add(buf, start, sig, pan=0.0, gain=1.0):
    i = int(round(start * SR))
    if i >= len(buf):
        return
    if i < 0:
        sig = sig[-i:]
        i = 0
    n = min(len(sig), len(buf) - i)
    if n <= 0:
        return
    th = (pan + 1) * np.pi / 4
    buf[i:i+n, 0] += sig[:n] * (np.cos(th) * gain)
    buf[i:i+n, 1] += sig[:n] * (np.sin(th) * gain)


def mono_wav(path, data):
    pcm = (np.clip(data, -1, 1) * 32767).astype("<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(pcm.tobytes())


def stereo_wav(path, data):
    pcm = (np.clip(data, -1, 1) * 32767).astype("<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(pcm.tobytes())


def main():
    tl = json.loads((AUDIO / "timeline.json").read_text(encoding="utf-8"))
    dur, n = tl["duration"], int(tl["sample_rate"] * tl["duration"])
    beat = 0.5
    bars = [([57, 62, 65, 69, 72], 38), ([58, 62, 65, 69, 74], 34),
            ([57, 60, 64, 67, 72], 41), ([55, 60, 64, 67, 72], 36)]
    kicks, bass, pad, pluck, hats, perc, fx = (np.zeros((n, 2), np.float32) for _ in range(7))

    # --- Drums / soft electronic percussion ---------------------------------
    for q in range(int((dur + 0.49) / beat)):
        t0 = q * beat
        nt = min(int(0.42 * SR), n - int(t0 * SR))
        if nt <= 0:
            break
        tt = np.arange(nt) / SR
        sweep = 47 + 116 * np.exp(-tt / 0.027)
        phase = 2 * np.pi * np.cumsum(sweep) / SR
        ampl = (1 - np.exp(-tt / 0.0018)) * np.exp(-tt / 0.155)
        kick = np.sin(phase) * ampl + 0.055 * RNG.normal(0, 1, nt) * np.exp(-tt / 0.004)
        kick *= (1.04 if q % 4 == 0 else 0.93)
        add(kicks, t0, kick.astype(np.float32), 0, 0.58)
        if q % 2 == 1:
            ns = min(int(0.24 * SR), n - int(t0 * SR))
            ts = np.arange(ns) / SR
            for side, pan in ((0, -0.24), (1, 0.24)):
                noise = RNG.normal(0, 1, ns)
                bright = np.concatenate(([0.0], np.diff(noise)))
                env = np.exp(-ts / 0.063) * (1 - np.exp(-ts / 0.001))
                snare = 0.21 * bright * env + 0.24 * np.sin(2 * np.pi * 182 * ts) * np.exp(-ts / 0.045)
                add(perc, t0, snare.astype(np.float32), pan, 0.32)
    for s in range(int((dur + 0.249) / 0.125)):
        t0 = s * 0.125
        nh = min(int(0.15 * SR), n - int(t0 * SR))
        if nh <= 0:
            break
        th = np.arange(nh) / SR
        noise = RNG.normal(0, 1, nh)
        hp = np.concatenate(([0.0], np.diff(noise)))
        if s % 8 == 6:
            g = 0.05
            tau = 0.056
        elif s % 2 == 0:
            g = 0.023
            tau = 0.019
        else:
            g = 0.012
            tau = 0.014
        hat = hp * np.exp(-th / tau) * (1 - np.exp(-th / 0.0012))
        add(hats, t0, hat.astype(np.float32), 0.42 * np.sin(s * 1.9), g)

    # --- Pulsing bass + warm pads -------------------------------------------
    for bar in range(int((dur + 1.99) / 2.0)):
        ch, root = bars[bar % 4]
        bar_t = bar * 2.0
        for step in range(8):
            t0 = bar_t + step * 0.25
            if t0 >= dur - 0.05:
                break
            jump = (0, 0, 12, 0, 0, 7, 12, 0)[step]
            f = midi(root + jump)
            nb = min(int(0.245 * SR), n - int(t0 * SR))
            tb = np.arange(nb) / SR
            env = (1 - np.exp(-tb / 0.005)) * np.exp(-tb / 0.22)
            wave_ = np.sin(2 * np.pi * f * tb) + 0.31 * np.sin(2 * np.pi * 2 * f * tb) + 0.14 * np.sin(2 * np.pi * 3 * f * tb)
            add(bass, t0, (wave_ * env).astype(np.float32), 0, 0.25 if step not in (2, 6) else 0.31)

        length = 2.36
        npad = min(int(length * SR), n - int(bar_t * SR))
        if npad <= 0:
            break
        tp = np.arange(npad) / SR
        env = np.minimum(tp / 0.22, 1.0) * np.minimum((length - tp) / 0.42, 1.0)
        env = np.clip(env, 0, 1) ** 1.4
        for j, note in enumerate(ch):
            f = midi(note)
            for det, pan in ((-0.11, -0.45 + 0.12 * j), (0.0, 0.18 * j - 0.2), (0.12, 0.43 - 0.1 * j)):
                ff = f * 2 ** (det / 12)
                ph = RNG.uniform(0, 2 * np.pi)
                w = (np.sin(2 * np.pi * ff * tp + ph)
                     + 0.31 * np.sin(2 * np.pi * 2 * ff * tp + 0.3)
                     + 0.16 * np.sin(2 * np.pi * 3 * ff * tp + 0.7)
                     + 0.07 * np.sin(2 * np.pi * 4 * ff * tp + 0.4))
                w *= env * (0.7 + 0.3 * np.sin(2 * np.pi * 0.23 * tp + j))
                add(pad, bar_t, w.astype(np.float32), pan, 0.045 if j < 2 else 0.035)

    # --- Arpeggio / plucked glass synth -------------------------------------
    pattern = [0, 2, 1, 3, 4, 2, 3, 1, 0, 2, 1, 3, 4, 2, 1, 3]
    for bar in range(int((dur + 1.99) / 2.0)):
        ch, _ = bars[bar % 4]
        tones = [midi(x + 12) for x in ch]
        for step in range(16):
            t0 = bar * 2.0 + step * 0.125
            if t0 >= dur - 0.08:
                break
            f = tones[pattern[step]]
            npk = min(int(0.32 * SR), n - int(t0 * SR))
            tp = np.arange(npk) / SR
            env = (1 - np.exp(-tp / 0.002)) * np.exp(-tp / 0.105)
            w = np.sin(2 * np.pi * f * tp) + 0.36 * np.sin(2 * np.pi * 2 * f * tp) + 0.12 * np.sin(2 * np.pi * 3 * f * tp)
            sig = (w * env).astype(np.float32)
            pan = 0.47 * (1 if step % 2 == 0 else -1)
            gain = 0.046 if step in (0, 4, 8, 12) else 0.033
            add(pluck, t0, sig, pan, gain)
            add(pluck, t0 + 0.25, sig, -pan * 0.72, gain * 0.26)
            add(pluck, t0 + 0.50, sig, pan * 0.55, gain * 0.10)

    # --- Gentle pumping + section dynamics ----------------------------------
    t = np.arange(n) / SR
    sc = 1.0 - 0.48 * np.exp(-((t % beat) / 0.10)) * (1 - np.exp(-((t % beat) / 0.002)))
    pad *= sc[:, None].astype(np.float32)
    bass *= (1 - 0.26 * np.exp(-((t % beat) / 0.075)))[:, None].astype(np.float32)
    pluck *= (1 - 0.16 * np.exp(-((t % beat) / 0.09)))[:, None].astype(np.float32)
    # Intro: no bass/arpeggio for first half-beat; tail decays after final VO.
    fade_in = np.clip(t / 0.035, 0, 1)
    fade_out = np.clip((dur - t) / 0.58, 0, 1)
    master_fade = (fade_in * fade_out)[:, None].astype(np.float32)

    # --- Cymbal-like transition swells and low impacts ----------------------
    for k, scn in enumerate(tl["scenes"]):
        t0 = scn["start"]
        if k > 0 and t0 > 0.4:
            L = 0.62
            nr = int(L * SR)
            tr = np.arange(nr) / SR
            env = (tr / L) ** 2.4
            for side in (0, 1):
                noise = RNG.normal(0, 1, nr)
                hp = np.concatenate(([0.0], np.diff(noise)))
                swell = hp * env * 0.085
                add(fx, t0 - L, swell.astype(np.float32), -0.65 + 1.3 * side, 0.52)
        if 0 <= t0 < dur - 0.5:
            ni = min(int(0.8 * SR), n - int(t0 * SR))
            ti = np.arange(ni) / SR
            boom = np.sin(2 * np.pi * (47 * ti + 50 * (1 - np.exp(-ti / 0.035)) * 0.035)) * np.exp(-ti / 0.25) * (1 - np.exp(-ti / 0.004))
            add(fx, t0, (boom * 0.20).astype(np.float32), 0, 1.0 if k in (0, 4, 7) else 0.68)
            for side in (0, 1):
                ns = min(int(0.65 * SR), n - int(t0 * SR))
                ts = np.arange(ns) / SR
                noise = RNG.normal(0, 1, ns)
                hp = np.concatenate(([0.0], np.diff(noise)))
                cym = hp * np.exp(-ts / 0.17) * (1 - np.exp(-ts / 0.0015)) * 0.034
                add(fx, t0, cym.astype(np.float32), -0.75 + 1.5 * side, 0.66)

    mix = (kicks * 0.87 + perc * 0.88 + hats + bass + pad * 1.05 + pluck + fx)
    stems = {"kick": kicks * 0.87, "perc": perc * 0.88, "hats": hats, "bass": bass, "pad": pad * 1.05, "pluck": pluck, "fx": fx}
    for name, buf in stems.items():
        rms = 20 * np.log10(np.sqrt(np.mean(buf ** 2)) + 1e-12)
        print(f"stem {name:5s} rms {rms:6.1f} dBFS peak {np.max(np.abs(buf)):.3f}")
    mix = mix * master_fade
    # The mix is deliberately kept instrumental and airy: voice owns 1–4 kHz.
    mix = np.tanh(mix * 1.15) / np.tanh(1.15)
    peak = float(np.max(np.abs(mix)))
    mix = mix / peak * 0.86
    stereo_wav(AUDIO / "bgm.wav", mix)
    print(f"bgm: {dur:.3f}s peak normalized from {peak:.3f}, rms {20*np.log10(np.sqrt(np.mean(mix**2))):.1f} dBFS")


if __name__ == "__main__":
    main()
