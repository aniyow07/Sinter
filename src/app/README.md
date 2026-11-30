# app

The `sinter` executable: SDL3 window, SDL GPU device, ImGui frame loop. Keep
this thin: it wires modules together and draws UI, but owns no engine logic.
