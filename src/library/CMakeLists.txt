# sinter_library: the user's songs (SQLite) and their cached stems, imported on a background worker.
# SQLite and JUCE stay private to this module: public headers must not include them.

add_library(sinter_library STATIC
  fit_part.cpp
  fit_part.h
  library.cpp
  library.h
  library_db.cpp
  library_db.h
  model_files.cpp
  model_files.h
  overrides.cpp
  overrides.h
  role.h
  roles.cpp
  roles.h
  pad_wave.cpp
  pad_wave.h
  song_list.cpp
  song_list.h
  stem_cache.cpp
  stem_cache.h
  suggestions.cpp
  suggestions.h)
sinter_configure_target(sinter_library)

target_link_libraries(sinter_library
  PUBLIC  sinter_common sinter_audio sinter_separation
  PUBLIC  sinter_analysis  # library_db.h: analysis::FeatureFrames
  PRIVATE SQLite::SQLite3 sinter_juce)  # juce_cryptography: SHA-256
