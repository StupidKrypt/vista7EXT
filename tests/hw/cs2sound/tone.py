#!/usr/bin/env python3
"""tone.py <sound.wav>: every stretch of sound in what a VM played: its length, its pitch, and how much
of it is not that pitch (clicks, gaps, distortion). The tests play 440 Hz."""
import sys, wave
import numpy as np
raw = open(sys.argv[1], 'rb').read()
ch = int.from_bytes(raw[22:24], 'little'); rate = int.from_bytes(raw[24:28], 'little')
x = np.frombuffer(raw[44:44 + (len(raw) - 44) // (2 * ch) * 2 * ch], '<i2').reshape(-1, ch)[:, 0].astype(float)
w = rate // 100
loud = np.array([np.abs(x[i:i + w]).max() > 20 for i in range(0, len(x) - w, w)])
i = 0; bad = 0
while i < len(loud):
    if not loud[i]: i += 1; continue
    j = i
    while j < len(loud) and loud[j]: j += 1
    s = x[(i + 3) * w:(j - 3) * w]
    if len(s) > rate // 4:
        f = np.abs(np.fft.rfft(s * np.hanning(len(s)))); hz = f.argmax() * rate / len(s)
        # each 50 ms piece against its own best 440 Hz sine
        r = []
        for k in range(0, len(s) - rate // 20, rate // 20):
            p = s[k:k + rate // 20]; t = 2 * np.pi * 440 * np.arange(len(p)) / rate
            A = np.stack([np.sin(t), np.cos(t)], 1); e = p - A @ np.linalg.lstsq(A, p, rcond=None)[0]
            r.append(np.sqrt((e ** 2).mean() / (p ** 2).mean()))
        ok = abs(hz - 440) < 2 and np.max(r) < 0.05; bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} at {i / 100:6.2f} s: {len(s) / rate:.2f} s, {hz:.1f} Hz, not the tone: {100 * np.median(r):.2f} % typical, {100 * np.max(r):.2f} % worst")
    i = j
sys.exit(bad > 0)
