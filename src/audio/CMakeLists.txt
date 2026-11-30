# sinter_audio: the sound device and everything that runs on the audio thread.
# JUCE stays private to this module: public headers must not include JUCE.

add_library(sinter_audio STATIC
  audio_file.cpp
  audio_file.h
  audio_output.cpp
  audio_output.h
  player.cpp
  player.h
  realtime_source.h
  tone_generator.cpp
  tone_generator.h)
sinter_configure_target(sinter_audio)

target_link_libraries(sinter_audio
  PUBLIC  sinter_common sinter_dsp
  PRIVATE juce::juce_audio_devices juce::juce_audio_formats juce::juce_audio_basics juce::juce_core juce::juce_events)

target_compile_definitions(sinter_audio PRIVATE
  JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
  JUCE_STANDALONE_APPLICATION=1
  JUCE_USE_CURL=0
  JUCE_WEB_BROWSER=0
  JUCE_DISPLAY_SPLASH_SCREEN=0
  JUCE_WASAPI=1
  JUCE_DIRECTSOUND=0
  JUCE_ASIO=0)
