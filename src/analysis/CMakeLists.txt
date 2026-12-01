# sinter_analysis: musical analysis of a song (beats and Beat 1, key and tuning, sections, stem features).
# Background threads only. Uses the ONNX model wrapper and STFT from sinter_separation.

add_library(sinter_analysis STATIC
  beat_model.cpp
  beat_model.h
  beat_decoder.cpp
  beat_tracker.cpp
  beat_tracker.h
  features.cpp
  features.h
  fit_score.cpp
  fit_score.h
  key_detector.cpp
  key_detector.h
  key_model.cpp
  key_model.h
  section_finder.cpp
  section_finder.h
  section_model.cpp
  section_model.h)
sinter_configure_target(sinter_analysis)

target_link_libraries(sinter_analysis
  PUBLIC  sinter_common sinter_separation
  PRIVATE sinter_audio sinter_juce)  # resample, FFT
