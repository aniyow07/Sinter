# sinter_ui: ImGui panels (the library map) and the beat visuals (SDL GPU shaders). UI thread only.

add_library(sinter_ui STATIC
  library_map.cpp
  library_map.h
  map_layout.cpp
  map_layout.h
  visual_state.cpp
  visual_state.h
  visuals.cpp
  visuals.h
  shaders/visuals.hlsl)
sinter_configure_target(sinter_ui)

target_link_libraries(sinter_ui
  PUBLIC  sinter_library sinter_analysis
  PRIVATE imgui)  # imgui brings SDL3 (GPU API for the visuals)

sinter_add_shader(sinter_ui shaders/visuals.hlsl VSMain vs_6_0 kVisualsVertex)
sinter_add_shader(sinter_ui shaders/visuals.hlsl PSMain ps_6_0 kVisualsFragment)
