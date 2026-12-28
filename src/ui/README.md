# ui

ImGui panels (see `docs/DESIGN.md`, Features 3) and the beat visuals (Features 9). UI thread only; reads the library and the mixer's published clock and levels, never waits on the audio thread.

| File | What it is |
| --- | --- |
| `theme.h/.cpp` | The 12 themes: colours of the same hardware sampler. Pure data. |
| `fonts.h/.cpp` | The 4 font sets and loading them from `assets/fonts`. |
| `hardware.h/.cpp` | `Hardware`: draws and clicks the sampler's parts (faceplate, keys, little screen, labels) on a 1280 x 800 faceplate scaled to the window. |
| `layout.h` | The spacing every page keeps to: gaps inside and between groups, and the lines the pages share. Use these, not numbers of your own. |
| `pages.h/.cpp` | The pages and the ways between them (where Esc leads, which need a project). Pure, unit tested. |
| `nav_bar.h/.cpp` | `NavBar`: the bottom row on every page: the pages, undo, how a pad comes in, record, play; and their shortcuts. |
| `now_playing.h/.cpp` | What the mix plays: its tempo, key and beat, at the top of every page. |
| `start_screen.h/.cpp` | `StartScreen`: continue, new, open, rename, delete a project. |
| `jam_screen.h/.cpp` | `JamScreen`: the pad grid (rows: songs, columns: stems), volumes, sections. |
| `scene_keys.h/.cpp` | The scene row of the jam screen: go to, save and empty scenes; play them in order by themselves. |
| `effect_keys.h/.cpp` | The hold effects as keys, on the jam and mix screens. |
| `help_screen.h/.cpp` | `HelpScreen`: the keys and mouse moves. |
| `notice.h/.cpp` | `Notice`: a short message for a moment, on any screen. |
| `library_screen.h/.cpp` | `LibraryScreen`: all songs: listen, fix, split in 6, delete, add. |
| `mix_screen.h/.cpp` | `MixScreen`: record, export, hold effects, how the mix plays. |
| `song_list_view.h/.cpp` | `SongListView`: search box, Sort key, folding groups, scrolling. |
| `song_picker.h/.cpp` | `SongPicker`: which songs of the library the project uses. |
| `settings_screen.h/.cpp` | Theme, fonts, text size, guitar and piano columns, sound delay, credits. |
| `map_layout.h/.cpp` | Where a song sits on the map and its colour: tempo folded into 80-160 BPM (log scale), key by its place on the circle of fifths (relative keys share a row), energy shade blue to red. Pure functions, unit tested. |
| `library_map.h/.cpp` | `LibraryMap`: the "Map" window. Dots per song; click one to grab a stem (whole song or a section) and the others light up by their best part's fit score against it. Cached until the library or the grab changes. |
| `visual_state.h/.cpp` | `VisualState`: heard beat + slot levels -> the numbers the shader draws from (beat flash, Beat 1 pulse, one band per used slot that jumps up and falls slowly). Pure, unit tested. |
| `visuals.h/.cpp` | `Visuals`: the SDL GPU pipeline for the background: one full-screen triangle drawn before ImGui. DXIL only for now. |
| `shaders/visuals.hlsl` | The background shader. Compiled at build time by dxc (`cmake/Shaders.cmake`) into an embedded header; its `Params` must match `VisualParams`. |
