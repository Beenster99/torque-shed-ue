"""The road traffic's own sounds (AI traffic plan stage 5): made from maths (and, for the AI bikers, from our own engine
recordings in the repository's root), so there is nothing to licence. Data/Audio/Traffic/*.wav and its manifest.json in
TorqueSfx's form (UTorqueSfx loads it after the trains'). Traffic/TrafficSound.cpp plays them on the nearest vehicles,
pitched by their speed (each loop is made at the speed in REF below) and by how fast they close on or leave the rider.

    python3 Tools/audio/make_traffic_sounds.py

Loops (each whole round its own length, so it joins without a click):
  traffic_car          a petrol four-cylinder cruising at about 2,400 rpm through its silencer
  traffic_van          a diesel four at about 2,000 rpm: the knock of its injection, the turbo's faint whistle
  traffic_lorry        a big six-cylinder diesel at about 1,300 rpm: a deep pipe note, the turbo, the fan
  traffic_bus          a bus's diesel and its automatic gearbox's whine
  traffic_coach        a coach's smoother six, quieter under its long body
  traffic_tractor      a tractor's four-cylinder diesel through its upright pipe: a bark and a clatter
  traffic_tyres_car    a car's tyres on dry tarmac at 20 m/s
  traffic_tyres_heavy  a lorry's or bus's tyres at 20 m/s: lower, with the tread's hum
  traffic_wind         the air of a big vehicle going by close
  traffic_biker_<n>    an AI biker's engine: our own recordings (twin, triple, four, vee, single) made into loops
One-shots: traffic_airbrake (the brakes' air let out at a stop), traffic_horn_car, traffic_horn_lorry, traffic_bus_doors.
"""
import json
import os
import sys
import wave

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_train_sounds as TS  # noqa: E402  (the loop makers: firing, shaped, band, filt, tone, wobble)

ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "Data", "Audio", "Traffic")
RATE = TS.RATE
rng = np.random.default_rng(3011)
shaped, band, filt, norm, tone, wobble, firing = TS.shaped, TS.band, TS.filt, TS.norm, TS.tone, TS.wobble, TS.firing

# The speed (m/s) each engine loop stands for: the player pitches it by speed / REF (and the engine's gear changes).
REF = {"traffic_car": 20.0, "traffic_van": 20.0, "traffic_lorry": 18.0, "traffic_bus": 13.0, "traffic_coach": 22.0,
       "traffic_tractor": 9.0, "traffic_tyres_car": 20.0, "traffic_tyres_heavy": 20.0, "traffic_wind": 20.0, "traffic_biker": 22.0}

BIKER_SOURCES = ["engine_twin360_650.wav", "engine_triple_765.wav", "engine_inline4_1000.wav", "engine_vtwin90_1000.wav",
                 "engine_single_450.wav", "engine_parallel_900.wav", "engine_boxer_1250.wav"]


def write(name, x, peak=0.89):
    x = np.asarray(x, dtype=np.float64)
    p = np.max(np.abs(x)) or 1.0
    x = x / p * peak
    data = (np.clip(x, -1, 1) * 32767).astype("<i2")
    with wave.open(os.path.join(OUT, name), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(data.tobytes())
    return name


def car():
    # (four cylinders at 2,400 rpm fire 80 times a second; a silencer takes the top off; the intake's hiss)
    x, n = firing(5.0, 80.0, 4, 160.0, 70.0, clatter=0.02, rumble=0.25)
    x = filt(x, lambda f: 1.0 / (1.0 + (f / 900.0) ** 2))
    x += 0.07 * norm(shaped(n, band(700, 3500)))
    x += 0.04 * tone(n, 160.0) + 0.03 * tone(n, 240.0)
    return x * wobble(n, [0.3, 0.8], 0.06)


def van():
    x, n = firing(5.0, 67.0, 4, 140.0, 55.0, clatter=0.14, rumble=0.2)
    x = filt(x, lambda f: 1.0 / (1.0 + (f / 1400.0) ** 2) + 0.2)
    x += 0.02 * tone(n, 2650.0) * wobble(n, [0.2], 0.4)
    x += 0.08 * norm(shaped(n, band(500, 2500)))
    return x * wobble(n, [0.35, 0.9], 0.05)


def lorry():
    x, n = firing(6.0, 65.0, 6, 85.0, 30.0, clatter=0.09, rumble=0.3)
    x += 0.035 * tone(n, 2100.0, 0.5) * wobble(n, [0.25], 0.35) + 0.015 * tone(n, 4200.0)
    x += 0.12 * norm(shaped(n, band(180, 1200))) * wobble(n, [0.5], 0.2)
    return x * wobble(n, [0.3, 0.85], 0.05)


def bus():
    x, n = firing(6.0, 80.0, 6, 110.0, 40.0, clatter=0.08, rumble=0.25)
    # (the automatic gearbox's whine and the retarder's hum)
    x += 0.05 * tone(n, 780.0) * wobble(n, [0.25], 0.35) + 0.025 * tone(n, 1560.0)
    x += 0.1 * norm(shaped(n, band(200, 1600)))
    return x * wobble(n, [0.35, 1.0], 0.05)


def coach():
    x, n = firing(6.0, 70.0, 6, 95.0, 35.0, clatter=0.04, rumble=0.22)
    x = filt(x, lambda f: 1.0 / (1.0 + (f / 700.0) ** 2) + 0.1)
    x += 0.025 * tone(n, 2300.0) * wobble(n, [0.3], 0.3)
    x += 0.12 * norm(shaped(n, band(150, 1000)))
    return x * wobble(n, [0.3, 0.8], 0.04)


def tractor():
    x, n = firing(5.0, 60.0, 4, 120.0, 45.0, clatter=0.22, rumble=0.25)
    x += 0.15 * norm(shaped(n, band(900, 4000))) * wobble(n, [60.0], 0.5)
    x += 0.03 * tone(n, 1850.0) * wobble(n, [0.3], 0.3)
    return x * wobble(n, [0.4, 1.3], 0.06)


def tyres(heavy):
    n = int(RATE * 5.0)
    lo, hi = (90, 900) if heavy else (180, 1600)
    x = norm(shaped(n, band(lo, hi, 1.4))) * wobble(n, [0.6, 1.7], 0.18)
    # (the tread's hum: a tone and its harmonic, wavering with the road)
    hum = (310.0 if heavy else 520.0)
    x += (0.12 if heavy else 0.07) * tone(n, hum) * wobble(n, [0.5], 0.5) + 0.05 * tone(n, hum * 2.03)
    # (the joints and patches in the road)
    for k in range(int(5 * (2 if heavy else 3))):
        at = int(rng.uniform(0, n))
        L = int(0.03 * RATE)
        kk = np.arange(L)
        x[(at + kk) % n] += 0.25 * np.exp(-kk / (0.006 * RATE)) * rng.standard_normal(L)
    return x


def wind():
    n = int(RATE * 4.0)
    x = norm(shaped(n, band(100, 2600, 1.1)))
    return x * wobble(n, [0.5, 1.1, 2.6], 0.35)


def airbrake(seed):
    r = np.random.default_rng(seed)
    secs = 1.4
    n = int(RATE * secs)
    t = np.arange(n) / RATE
    air = r.standard_normal(n)
    air = air - np.convolve(air, np.ones(5) / 5, mode="same")
    env = np.minimum(1.0, t / 0.015) * np.exp(-t / (0.35 + 0.1 * seed % 2))
    click = np.exp(-t / 0.004) * np.sin(2 * np.pi * 180.0 * t)
    return np.concatenate([0.9 * air * env + 0.4 * click, np.zeros(int(RATE * 0.3))])


def horn(car_horn, seed):
    r = np.random.default_rng(seed)
    secs = 0.55 if car_horn else 1.1
    n = int(RATE * secs)
    t = np.arange(n) / RATE
    notes = (420.0, 500.0) if car_horn else (277.0, 349.0, 415.0)
    x = np.zeros(n)
    for hz in notes:
        f = hz * (1.0 + 0.003 * np.sin(2 * np.pi * 6.0 * t))
        ph = 2 * np.pi * np.cumsum(f) / RATE + r.uniform(0, 6.28)
        x += sum(np.sin(k * ph) / k ** (1.4 if car_horn else 1.0) for k in range(1, 10))
    x += 0.03 * r.standard_normal(n)
    env = np.minimum(1.0, t / 0.02) * np.minimum(1.0, (secs - t) / 0.05)
    return np.concatenate([x * env, np.zeros(int(RATE * 0.3))])


def doors(seed):
    r = np.random.default_rng(seed)
    secs = 1.6
    n = int(RATE * secs)
    t = np.arange(n) / RATE
    air = r.standard_normal(n)
    air = air - np.convolve(air, np.ones(3) / 3, mode="same")
    hiss = air * np.minimum(1.0, t / 0.02) * np.exp(-t / 0.25)
    thunk_t = t - 1.0
    thunk = (thunk_t > 0) * np.exp(-np.clip(thunk_t, 0, None) / 0.03) * np.sin(2 * np.pi * 95.0 * t)
    rub = (t > 0.1) * (t < 1.0) * 0.08 * np.sin(2 * np.pi * 60.0 * t) * r.standard_normal(n)
    return 0.7 * hiss + 0.9 * thunk + rub


def read_wav(path):
    with wave.open(path) as w:
        ch, sw, sr, nf = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(nf)
    x = np.frombuffer(raw, "<i2").astype(np.float64) / 32768.0
    if ch > 1:
        x = x.reshape(-1, ch).mean(1)
    if sr != RATE:
        t = np.arange(int(len(x) * RATE / sr)) * sr / RATE
        x = np.interp(t, np.arange(len(x)), x)
    return x


def biker_loop(path, secs=4.0, fade=0.5):
    """A loop from a recording's steady middle: its tail crossfaded (equal power) into its head."""
    x = read_wav(path)
    mid = len(x) // 2
    n = int(secs * RATE)
    f = int(fade * RATE)
    seg = x[mid - n // 2 - f: mid + n // 2]
    body, tail = seg[f:], seg[:f]
    out = body.copy()
    a = np.linspace(0, np.pi / 2, f)
    out[-f:] = body[-f:] * np.cos(a) + tail * np.sin(a)
    # (the edge a biker's engine has close by: a touch of the upper mids lifted)
    out = filt(out, lambda fr: 1.0 + 0.6 / np.sqrt(1.0 + ((fr - 2200.0) / 900.0) ** 2))
    return out


def main():
    os.makedirs(OUT, exist_ok=True)
    loop = lambda name, x: {"files": [write(name + ".wav", x)], "from": "synth", "loop": True}
    shot = lambda name, xs: {"files": [write("%s_%d.wav" % (name, i), x) for i, x in enumerate(xs)], "from": "synth", "loop": False}
    sounds = {
        "traffic_car": loop("traffic_car", car()),
        "traffic_van": loop("traffic_van", van()),
        "traffic_lorry": loop("traffic_lorry", lorry()),
        "traffic_bus": loop("traffic_bus", bus()),
        "traffic_coach": loop("traffic_coach", coach()),
        "traffic_tractor": loop("traffic_tractor", tractor()),
        "traffic_tyres_car": loop("traffic_tyres_car", tyres(False)),
        "traffic_tyres_heavy": loop("traffic_tyres_heavy", tyres(True)),
        "traffic_wind": loop("traffic_wind", wind()),
        "traffic_airbrake": shot("traffic_airbrake", [airbrake(1), airbrake(2)]),
        "traffic_horn_car": shot("traffic_horn_car", [horn(True, 3)]),
        "traffic_horn_lorry": shot("traffic_horn_lorry", [horn(False, 4)]),
        "traffic_bus_doors": shot("traffic_bus_doors", [doors(5)]),
    }
    bikers = []
    for i, src in enumerate(BIKER_SOURCES):
        p = os.path.join(ROOT, src)
        if not os.path.exists(p):
            continue
        key = "traffic_biker_%d" % len(bikers)
        sounds[key] = {"files": [write(key + ".wav", biker_loop(p))], "from": "recording " + src, "loop": True}
        bikers.append(key)
    manifest = {
        "about": "The road traffic's sounds for TorqueSfx, made by Tools/audio/make_traffic_sounds.py from maths alone, and the AI "
                 "bikers' from our own engine recordings (the repository root's engine_*.wav). UTorqueSfx reads this after the "
                 "trains'; the files are relative to this folder. Traffic/TrafficSound.cpp plays them.",
        "sounds": sounds,
        "ref_speed": REF,
        "bikers": bikers,
    }
    json.dump(manifest, open(os.path.join(OUT, "manifest.json"), "w"), indent=1, sort_keys=True)
    print("wrote", len(sounds), "sounds to", OUT, "(%d biker loops)" % len(bikers))


if __name__ == "__main__":
    main()
