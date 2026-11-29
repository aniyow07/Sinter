cmake_minimum_required(VERSION 4.0)

project(sinter VERSION 0.0.1 LANGUAGES CXX)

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

# No targets yet (Step 0 is Python only).
