# ui

ImGui panels (see `docs/DESIGN.md`, Features 3) and the beat visuals (Features 9). UI thread only; reads the library and the mixer's published clock and levels, never waits on the audio thread.

| File | What it is |
| --- | --- |
| `map_layout.h/.cpp` | Where a song sits on the map and its colour: tempo folded into 80-160 BPM (log scale), key by its place on the circle of fifths (relative keys share a row), energy shade blue to red. Pure functions, unit tested. |
| `library_map.h/.cpp` | `LibraryMap`: the "Map" window. Dots per song; click one to grab a stem (whole song or a section) and the others light up by their best part's fit score against it. Cached until the library or the grab changes. |
| `visual_state.h/.cpp` | `VisualState`: heard beat + slot levels -> the numbers the shader draws from (beat flash, Beat 1 pulse, one band per used slot that jumps up and falls slowly). Pure, unit tested. |
| `visuals.h/.cpp` | `Visuals`: the SDL GPU pipeline for the background: one full-screen triangle drawn before ImGui. DXIL only for now. |
| `shaders/visuals.hlsl` | The background shader. Compiled at build time by dxc (`cmake/Shaders.cmake`) into an embedded header; its `Params` must match `VisualParams`. |
