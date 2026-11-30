cmake_minimum_required(VERSION 4.0)

project(sinter VERSION 0.0.1 LANGUAGES C CXX)

# First target: Windows, 64-bit MSVC. Fail early in the wrong shell or with the wrong compiler.
if(NOT MSVC)
  message(FATAL_ERROR "Sinter builds with MSVC only. Use the x64 developer shell and a CMake preset.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
  message(FATAL_ERROR "Sinter needs the x64 MSVC compiler, got '${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}'. "
                      "Run Launch-VsDevShell.ps1 -Arch amd64 -HostArch amd64.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# Third-party libraries, pinned to exact release tags (downloaded into build/).
# ---------------------------------------------------------------------------
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# SDL3: window, input, GPU. Static so sinter.exe has no DLL next to it.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
  GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
  GIT_TAG        release-3.4.20
  GIT_SHALLOW    TRUE)

# Dear ImGui: controls. No CMake of its own; built below.
FetchContent_Declare(imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG        v1.93.1
  GIT_SHALLOW    TRUE)

# JUCE: audio modules only (no JUCE GUI).
FetchContent_Declare(JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG        9.0.6
  GIT_SHALLOW    TRUE)

FetchContent_MakeAvailable(SDL3 imgui JUCE)

add_library(imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC SDL3::SDL3-static)

# ---------------------------------------------------------------------------
# The app
# ---------------------------------------------------------------------------
add_executable(sinter WIN32
  src/app/main.cpp
  src/audio/audio_output.cpp)

target_include_directories(sinter PRIVATE src)

target_compile_definitions(sinter PRIVATE
  JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
  JUCE_STANDALONE_APPLICATION=1
  JUCE_USE_CURL=0
  JUCE_WEB_BROWSER=0
  JUCE_DISPLAY_SPLASH_SCREEN=0
  JUCE_WASAPI=1
  JUCE_DIRECTSOUND=0
  JUCE_ASIO=0)

target_compile_options(sinter PRIVATE /W4 /permissive- /utf-8 /bigobj)

target_link_libraries(sinter PRIVATE
  imgui
  juce::juce_audio_devices
  juce::juce_audio_basics
  juce::juce_core
  juce::juce_events)
