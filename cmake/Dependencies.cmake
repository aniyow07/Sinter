# Third-party libraries, each pinned to an exact release tag.
# FetchContent downloads them into build/<preset>/_deps; nothing is installed system-wide.
# To add a library: declare it here with a pinned tag, then link it only from the module that needs it.

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# SDL3: window, input, GPU. Static so sinter.exe needs no DLL beside it.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
  GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
  GIT_TAG        release-3.4.20
  GIT_SHALLOW    TRUE)

# Dear ImGui: controls. Has no CMake of its own; the `imgui` target is defined below.
FetchContent_Declare(imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG        v1.93.1
  GIT_SHALLOW    TRUE)

# JUCE: audio modules only (no JUCE GUI).
FetchContent_Declare(JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG        9.0.6
  GIT_SHALLOW    TRUE)

# doctest: unit tests (tests/ only, never linked into the app).
set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
FetchContent_Declare(doctest
  GIT_REPOSITORY https://github.com/doctest/doctest.git
  GIT_TAG        v2.5.3
  GIT_SHALLOW    TRUE)

FetchContent_MakeAvailable(SDL3 imgui JUCE doctest)

add_library(imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp)
target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC SDL3::SDL3-static)

# sinter_juce: every JUCE module Sinter uses, compiled once. JUCE modules are source-only
# INTERFACE targets: linked into two of our libraries they would be compiled twice and
# clash at link time. Modules link this PRIVATE and keep JUCE out of their public headers.
add_library(sinter_juce STATIC)
target_link_libraries(sinter_juce
  PRIVATE juce::juce_audio_devices juce::juce_audio_formats juce::juce_audio_basics
          juce::juce_core juce::juce_events juce::juce_dsp juce::juce_cryptography)
target_compile_definitions(sinter_juce PUBLIC
  JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
  JUCE_STANDALONE_APPLICATION=1
  JUCE_USE_CURL=0
  JUCE_WEB_BROWSER=0
  JUCE_DISPLAY_SPLASH_SCREEN=0
  JUCE_WASAPI=1
  JUCE_DIRECTSOUND=0
  JUCE_ASIO=0)
target_compile_features(sinter_juce PUBLIC cxx_std_20)
# Consumers see the JUCE headers and module settings, not the sources.
target_include_directories(sinter_juce INTERFACE $<TARGET_PROPERTY:sinter_juce,INCLUDE_DIRECTORIES>)
target_compile_definitions(sinter_juce INTERFACE $<TARGET_PROPERTY:sinter_juce,COMPILE_DEFINITIONS>)

# SQLite: the song library database. The official single-file amalgamation, compiled as a
# static library. SHA3-256 on sqlite.org/download.html: 92281c86...df28e30 (matches this zip).
FetchContent_Declare(sqlite3
  URL      https://www.sqlite.org/2026/sqlite-amalgamation-3540100.zip
  URL_HASH SHA256=0a9c8e34352dad46006aa82836d5383bff9dc6bc9ce5a60553c05aa30e6ad1f9
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(sqlite3)
add_library(sqlite3 STATIC ${sqlite3_SOURCE_DIR}/sqlite3.c)
target_include_directories(sqlite3 SYSTEM PUBLIC ${sqlite3_SOURCE_DIR})
target_compile_definitions(sqlite3 PRIVATE
  SQLITE_DQS=0                 # no double-quoted string literals
  SQLITE_DEFAULT_FOREIGN_KEYS=1
  SQLITE_OMIT_LOAD_EXTENSION
  SQLITE_THREADSAFE=1)
add_library(SQLite::SQLite3 ALIAS sqlite3)

# Signalsmith Stretch (MIT): time-stretch and pitch-shift for the render-ahead worker.
# Header-only; needs Signalsmith Linear (MIT, its FFT and STFT), pinned here so the
# stretch library does not fetch its own copy. Used only inside src/dsp/stretcher.cpp.
FetchContent_Declare(signalsmith-linear
  GIT_REPOSITORY https://github.com/Signalsmith-Audio/linear.git
  GIT_TAG        de55e6a50ffcf6f8f43f649692d94691c7025151  # 0.6.4
  GIT_SHALLOW    FALSE)
FetchContent_Declare(signalsmith-stretch
  GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
  GIT_TAG        a670068d9aeb64913331d5cc29337b19a457a7df  # 1.4.0
  GIT_SHALLOW    FALSE)
FetchContent_MakeAvailable(signalsmith-linear signalsmith-stretch)
