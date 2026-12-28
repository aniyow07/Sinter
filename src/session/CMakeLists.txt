# sinter_session: what the user is working on, without any UI: the mix and the open project.

add_library(sinter_session STATIC
  app_settings.cpp
  app_settings.h
  mix_session.cpp
  mix_session.h
  pad_grid.cpp
  pad_grid.h
  part_lock.cpp
  part_lock.h
  project_session.cpp
  project_session.h
  scene_chain.cpp
  scene_chain.h
  section_memory.cpp
  section_memory.h
  shuffle.cpp
  shuffle.h
  undo_history.cpp
  undo_history.h
  vocal_end.cpp
  vocal_end.h)
sinter_configure_target(sinter_session)

target_link_libraries(sinter_session
  PUBLIC sinter_audio sinter_library sinter_project
  PRIVATE sinter_dsp sinter_analysis sinter_juce)
