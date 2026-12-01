# ui

ImGui panels (see `docs/DESIGN.md`, Features 3). UI thread only; reads the library, never the audio thread.

| File | What it is |
| --- | --- |
| `map_layout.h/.cpp` | Where a song sits on the map and its colour: tempo folded into 80-160 BPM (log scale), key by its place on the circle of fifths (relative keys share a row), energy shade blue to red. Pure functions, unit tested. |
| `library_map.h/.cpp` | `LibraryMap`: the "Map" window. Dots per song; click one to grab a stem (whole song or a section) and the others light up by their best part's fit score against it. Cached until the library or the grab changes. |
