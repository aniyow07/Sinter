# sinter: the executable. Window, main loop and UI only; real work lives in the modules.

add_executable(sinter WIN32
  main.cpp
  dev_panel.cpp
  dev_panel_project.cpp
  dev_panel.h
  effects_window.cpp
  effects_window.h
  sinter.rc)  # the icon (tools/make_icon.py)
sinter_configure_target(sinter)

target_link_libraries(sinter PRIVATE sinter_audio sinter_analysis sinter_library sinter_session sinter_ui imgui)
# Not installed, the app reads its models and fonts from the source tree (common/app_files.h).
target_compile_definitions(sinter PRIVATE SINTER_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
