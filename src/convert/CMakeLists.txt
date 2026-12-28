# sinter_convert: turns Meta's original Demucs files into the ONNX networks the app runs, for the
# setup wizard. No other Sinter module and no third-party library: it must run before anything
# else is installed.

add_library(sinter_convert STATIC
  half_float.h
  recipe.cpp
  recipe.h
  sha256.cpp
  sha256.h)
sinter_configure_target(sinter_convert)
target_link_libraries(sinter_convert PRIVATE bcrypt)  # Windows' own SHA-256

add_executable(sinter_convert_demucs convert_main.cpp)
sinter_configure_target(sinter_convert_demucs)
target_link_libraries(sinter_convert_demucs PRIVATE sinter_convert)
