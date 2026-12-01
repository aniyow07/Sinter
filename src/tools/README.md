# tools

Command-line developer tools. Not part of the app.

| Program | What it does |
| --- | --- |
| `sinter_split` | Splits a song into `vocals/drums/bass/other.wav` with the C++ pipeline (`separation/`). `sinter_split <song> [--out <dir>] [--seconds N] [--cpu]`. Default output: `data/stems/<song name>/`. |
| `sinter_sections` | Finds a song's sections with the C++ SongFormer pipeline (as the library does at import) and compares them with `data/golden/sections/<song name>/` if it is there. `sinter_sections <song>... [--cpu] [--dump <dir>]`. |
