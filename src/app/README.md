# app

The `sinter` executable: SDL3 window, SDL GPU device, ImGui frame loop. Keep
this thin: it wires modules together and draws UI, but owns no engine logic.

| File | What it is |
| --- | --- |
| `main.cpp` | Creates the window, GPU device, audio modules; runs the main loop. |
| `dev_panel_project.cpp` | `DevPanel`, the projects part: open, autosave, missing songs. |
| `dev_panel.h/.cpp` | Temporary Step 1 test bench (song player, tone, device info, debug buttons). Replaced by the real UI later. |
