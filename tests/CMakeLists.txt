# sinter_tests: unit tests for every module (doctest). Run: ctest --preset debug
# To add tests: create tests/<module>/test_<thing>.cpp and list it below.

add_executable(sinter_tests
  test_main.cpp
  analysis/test_beat_decoder.cpp
  analysis/test_beat_tracker.cpp
  analysis/test_features.cpp
  analysis/test_fit_score.cpp
  analysis/test_key_detector.cpp
  analysis/test_section_finder.cpp
  common/test_app_files.cpp
  common/test_audio_clock.cpp
  common/test_audio_ring.cpp
  common/test_spsc_queue.cpp
  common/test_realtime_guard.cpp
  convert/test_recipe.cpp
  dsp/test_beat_warp.cpp
  dsp/test_dj_filter.cpp
  dsp/test_echo_out.cpp
  dsp/test_hold_effects.cpp
  dsp/test_limiter.cpp
  dsp/test_linear_ramp.cpp
  dsp/test_loudness.cpp
  dsp/test_stretcher.cpp
  audio/test_audio_file.cpp
  audio/test_beat_clock.cpp
  audio/test_exporter.cpp
  audio/test_mixer.cpp
  audio/test_recorder.cpp
  audio/test_part_renderer.cpp
  audio/test_player.cpp
  audio/test_device_playback.cpp
  library/test_library.cpp
  library/test_library_db.cpp
  library/test_model_files.cpp
  library/test_overrides.cpp
  library/test_roles.cpp
  library/test_pad_wave.cpp
  library/test_song_list.cpp
  library/test_stem_cache.cpp
  library/test_suggestions.cpp
  project/test_project.cpp
  session/test_app_settings.cpp
  session/test_pad_grid.cpp
  session/test_part_lock.cpp
  session/test_scene_chain.cpp
  session/test_section_memory.cpp
  session/test_session.cpp
  session/test_shuffle.cpp
  session/test_vocal_end.cpp
  separation/test_onnx_model.cpp
  separation/test_stft.cpp
  separation/test_host.cpp
  separation/test_six_stems.cpp
  ui/test_effect_tabs.cpp
  ui/test_theme.cpp
  ui/test_map_layout.cpp
  ui/test_pages.cpp
  support/wav_writer.h)
sinter_configure_target(sinter_tests)

target_link_libraries(sinter_tests PRIVATE sinter_common sinter_convert sinter_dsp sinter_audio sinter_separation sinter_analysis sinter_library sinter_project sinter_session sinter_ui doctest::doctest)
target_include_directories(sinter_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_test(NAME sinter_tests COMMAND sinter_tests)
target_compile_definitions(sinter_tests PRIVATE _CRT_SECURE_NO_WARNINGS) # std::getenv in optional tests
target_compile_definitions(sinter_tests PRIVATE SINTER_SOURCE_DIR="${PROJECT_SOURCE_DIR}") # finds models/ (optional tests)
