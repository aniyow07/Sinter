# sinter_project: saved projects (one small file each). JUCE (JSON, recycle bin) stays private.

add_library(sinter_project STATIC
  project.cpp
  project.h
  project_store.cpp
  project_store.h)
sinter_configure_target(sinter_project)

target_link_libraries(sinter_project PRIVATE sinter_juce)
