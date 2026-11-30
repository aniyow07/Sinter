# Shared settings for every Sinter target (libraries, app, tests).
# Call sinter_configure_target(<target>) right after add_library/add_executable.

function(sinter_configure_target target)
  target_compile_features(${target} PUBLIC cxx_std_20)
  target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /bigobj)
  # Headers are included by module path, e.g. #include "common/spsc_queue.h".
  target_include_directories(${target} PUBLIC ${PROJECT_SOURCE_DIR}/src)
endfunction()
