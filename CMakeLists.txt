cmake_minimum_required(VERSION 4.0)

project(sinter VERSION 0.1.1 LANGUAGES C CXX)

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

# All programs (sinter.exe, sinter_tests.exe) land in build/<preset>/bin.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

list(APPEND CMAKE_MODULE_PATH ${PROJECT_SOURCE_DIR}/cmake)
include(Dependencies)
include(OnnxRuntime)    # ONNX Runtime + the CUDA/cuDNN DLLs for the GPU path
include(SinterTarget)

# One static library per src/ folder; each folder's CMakeLists.txt says what it may depend on.
add_subdirectory(src/common)   # sinter_common: realtime guard, lock-free queues (no third-party deps)
add_subdirectory(src/dsp)      # sinter_dsp:    realtime-safe signal processing (ramps; later EQ, stretch)
add_subdirectory(src/audio)    # sinter_audio:  sound device, audio callback, file decoding, player (JUCE)
add_subdirectory(src/separation) # sinter_separation: song -> stems with the ONNX networks (ONNX Runtime)
add_subdirectory(src/analysis) # sinter_analysis: beats and Beat 1 (Beat This!); later key, sections
add_subdirectory(src/library)  # sinter_library: songs (SQLite) + stem cache + import worker
add_subdirectory(src/project) # sinter_project: saved projects (one small file each)
add_subdirectory(src/session) # sinter_session: the mix being made and the open project, without UI
add_subdirectory(src/ui)       # sinter_ui:     ImGui panels: the library map
add_subdirectory(src/convert) # sinter_convert: original Demucs files -> ONNX, for the setup wizard
add_subdirectory(src/tools)    # sinter_split:  command-line developer tools
add_subdirectory(src/app)      # sinter:        the executable (SDL3 window, ImGui)

include(Package)               # what the setup wizard installs

enable_testing()
add_subdirectory(tests)
