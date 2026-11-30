# sinter: the executable. Window, main loop and UI only; real work lives in the modules.

add_executable(sinter WIN32
  main.cpp
  dev_panel.cpp
  dev_panel.h)
sinter_configure_target(sinter)

target_link_libraries(sinter PRIVATE sinter_audio imgui)
