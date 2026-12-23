# Starter motors

Cut from beenster's own recordings of bikes being started (given to the game 26 Nov 2026, thread "Bike V3
Sounds"; beenster's own audio, used with their permission) by `Tools/starter_sound.py <folder>`; the sources
stay out of the repo (project files: sound/bike_v3).

- `starter_vtwin_big.wav`: a 1,350 cc 75-degree V-twin, 0.85 s
- `starter_vtwin.wav`: an 890 cc 90-degree V-twin, 0.52 s
- `starter_triple.wav`: an 890 cc triple, 0.44 s
- `starter_v4.wav`: a 1,103 cc V4, 0.92 s

Each runs up to the engine firing, with 0.08 s after it. `TorqueEngine::StarterFor` picks the one nearest a
bike's engine; the sim cranks for as long as it lasts. They replace the four general takes
(`TS/sfx/starter1-4.wav`), which ran on for up to 1.4 s after the engine had fired.
