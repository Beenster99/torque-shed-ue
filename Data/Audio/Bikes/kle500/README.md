# Kawasaki KLE 500: its own engine sound

beenster's own recording on tour (given to the game 26 Nov 2026, thread "Bike V3 Sounds"; beenster's own
audio, used with their permission).

The recording has the bike standing (a long tickover, blips), then from 20 s ridden up through the gears.
- Tickover: `Tools/own_engine_sound.py <recording.wav> Data/Audio/Bikes/kle500 --idle 0.5 8.5 --idle-rpm 1300
  --idle-only` (1,300 rpm from the firing beat, 10.8 Hz a cycle): `idle_1300.wav`.
- Revs (Dec 2026, thread "Improve the bike sounds"): the pulls in each gear are clear on a spectrogram but too
  quick for the tool to pick out itself, so they're given by hand: `--min-rpm 2500 --max-rpm 10000
  --take 28.6 5300 on --take 26.75 6050 on --take 24.35 6500 on --take 23.55 7000 on --take 22.45 6700 off`.
  They cover 5,270 to 7,790 rpm; the made 180-degree twin plays below and above.

The engine part's `"sound": "kle500"` plays these. The Eliminator 500 and the Ninja 7 Hybrid have the same
451 cc 180-degree twin, so they use them too. Source in project files: sound/bike_v3/Kawasaki KLE500.wav.
