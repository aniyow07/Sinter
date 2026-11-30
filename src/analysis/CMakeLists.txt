# sinter_analysis: musical analysis of a song (beats and Beat 1, key and tuning; sections later).
# Background threads only. Uses the ONNX model wrapper and STFT from sinter_separation.

add_library(sinter_analysis STATIC
  beat_model.cpp
  beat_model.h
  beat_tracker.cpp
  beat_tracker.h
  key_detector.cpp
  key_detector.h
  key_model.cpp
  key_model.h)
sinter_configure_target(sinter_analysis)

target_link_libraries(sinter_analysis
  PUBLIC  sinter_common sinter_separation
  PRIVATE sinter_audio sinter_juce)  # resample, FFT
