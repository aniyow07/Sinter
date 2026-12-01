# sinter_ui: ImGui panels (the library map; later the real UI and visuals). UI thread only.

add_library(sinter_ui STATIC
  library_map.cpp
  library_map.h
  map_layout.cpp
  map_layout.h)
sinter_configure_target(sinter_ui)

target_link_libraries(sinter_ui
  PUBLIC  sinter_library sinter_analysis
  PRIVATE imgui)
