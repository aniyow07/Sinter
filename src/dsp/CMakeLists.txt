# sinter_dsp: small signal-processing building blocks (ramps now; EQ, stretch wrapper,
# drum slicer later). Header-only for now. Must stay realtime safe.

add_library(sinter_dsp INTERFACE)
target_sources(sinter_dsp INTERFACE
  FILE_SET HEADERS BASE_DIRS ${PROJECT_SOURCE_DIR}/src FILES
  linear_ramp.h)
target_compile_features(sinter_dsp INTERFACE cxx_std_20)
target_link_libraries(sinter_dsp INTERFACE sinter_common)
