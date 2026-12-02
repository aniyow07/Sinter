# sinter_audio: the sound device and everything that runs on the audio thread.
# JUCE stays private to this module: public headers must not include JUCE.

add_library(sinter_audio STATIC
  audio_file.cpp
  audio_file.h
  audio_output.cpp
  audio_output.h
  audio_writer.cpp
  audio_writer.h
  beat_clock.cpp
  beat_clock.h
  exporter.cpp
  exporter.h
  mixer.cpp
  mixer.h
  part_renderer.cpp
  part_renderer.h
  player.cpp
  player.h
  realtime_source.h
  recorder.cpp
  recorder.h
  tone_generator.cpp
  tone_generator.h)
sinter_configure_target(sinter_audio)

target_link_libraries(sinter_audio
  PUBLIC  sinter_common sinter_dsp
  PRIVATE sinter_juce)  # JUCE modules and their settings: cmake/Dependencies.cmake
if(WIN32)
  target_link_libraries(sinter_audio PRIVATE avrt)  # "Pro Audio" thread priority for the render worker
endif()
