"""Cuts the starter motors out of beenster's own recordings of bikes being started (Data/Audio/Starters).

    python Tools/starter_sound.py <folder of the recordings> [out dir]

Each cut runs from the starter's first sound to the moment the engine fires (CUTS, read off a spectrogram), plus
TAIL seconds more that the game fades out under the engine catching. Mono, 32 kHz, all as loud as each other.
"""
import os
import sys
import wave

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from own_engine_sound import OUT_RATE, highpass, read, write   # noqa: E402

TAIL = 0.08               # TorqueEngine::StarterTail
CUTS = {
    "vtwin_big": ("KTM Super Duke 1390.wav", 2.262, 3.110),
    "vtwin": ("Ducati Monster.wav", 0.070, 0.585),
    "triple": ("Yamaha Tracer 9 GT.wav", 4.655, 5.095),
    "v4": ("Panigale V4.wav", 7.222, 8.145),
}


def main():
    src = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(__file__), "..", "Data", "Audio", "Starters")
    os.makedirs(out, exist_ok=True)
    for name, (f, a, b) in CUTS.items():
        x, sr = read(os.path.join(src, f))
        x = highpass(x[:int((b + 1.0) * sr)], sr, 45.0)
        n = int(round((b + TAIL - a) * OUT_RATE))
        # (a gentle low-pass before the lower rate, by averaging over each new sample's width)
        c = np.concatenate([[0.0], np.cumsum(x)])
        t = (a + np.arange(n + 1) / OUT_RATE) * sr
        s = np.diff(np.interp(t, np.arange(len(c)), c)) / (sr / OUT_RATE)
        body = s[:int((b - a) * OUT_RATE)]
        s *= 0.12 / np.sqrt((body ** 2).mean())
        # (a few firings of the tail and the odd knock would clip at that level: rounded off)
        s = np.tanh(s / 0.8) * 0.8
        up, down = int(0.002 * OUT_RATE), int(0.05 * OUT_RATE)
        s[:up] *= np.linspace(0, 1, up)
        s[-down:] *= np.linspace(1, 0, down)
        write(os.path.join(out, "starter_%s.wav" % name), s)
        print("%-10s %.2f s, peak %.2f" % (name, b - a, np.abs(s).max()))


if __name__ == "__main__":
    main()
