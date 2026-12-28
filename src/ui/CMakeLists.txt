# sinter_ui: ImGui panels (the library map) and the beat visuals (SDL GPU shaders). UI thread only.

add_library(sinter_ui STATIC
  effect_keys.cpp
  effect_keys.h
  effect_tabs.cpp
  effect_tabs.h
  fonts.cpp
  fonts.h
  hardware.cpp
  hardware.h
  help_screen.cpp
  help_screen.h
  jam_screen.cpp
  jam_screen.h
  layout.h
  library_map.cpp
  library_map.h
  library_screen.cpp
  library_screen.h
  map_layout.cpp
  map_layout.h
  mix_screen.cpp
  mix_screen.h
  nav_bar.cpp
  nav_bar.h
  notice.cpp
  notice.h
  now_playing.cpp
  now_playing.h
  pages.cpp
  pages.h
  scene_keys.cpp
  scene_keys.h
  settings_screen.cpp
  settings_screen.h
  song_list_view.cpp
  song_list_view.h
  song_picker.cpp
  song_picker.h
  start_screen.cpp
  start_screen.h
  theme.cpp
  theme.h
  visual_state.cpp
  visual_state.h
  visuals.cpp
  visuals.h
  shaders/visuals.hlsl)
sinter_configure_target(sinter_ui)

target_link_libraries(sinter_ui
  PUBLIC  sinter_session sinter_library sinter_analysis
  PUBLIC  imgui)  # imgui brings SDL3 (GPU API for the visuals)

sinter_add_shader(sinter_ui shaders/visuals.hlsl VSMain vs_6_0 kVisualsVertex)
sinter_add_shader(sinter_ui shaders/visuals.hlsl PSMain ps_6_0 kVisualsFragment)
