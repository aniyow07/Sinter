# app

The `sinter` executable: SDL3 window, SDL GPU device, ImGui frame loop. Keep
this thin: it wires modules together and draws UI, but owns no engine logic.

| File | What it is |
| --- | --- |
| `main.cpp` | Creates the window, GPU device, audio modules; runs the main loop. |
| `effects_window.h/.cpp` | The effect keys in a window of their own. |
| `dev_panel_project.cpp` | `DevPanel`, the projects row. |
| `dev_panel.h/.cpp` | `DevPanel`: owns the library, the mix and the open project; draws the hidden debug panel (F12). |
