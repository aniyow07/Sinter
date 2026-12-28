# sinter_common: building blocks every other module may use.
# Rule: no third-party dependencies here, so anything can link it.

add_library(sinter_common STATIC
  app_files.cpp
  app_files.h
  audio_clock.h
  audio_ring.h
  realtime_guard.cpp
  realtime_guard.h
  spsc_queue.h)
sinter_configure_target(sinter_common)

# The allocation guard is on in Debug builds only; release builds compile it out.
target_compile_definitions(sinter_common PUBLIC $<$<CONFIG:Debug>:SINTER_REALTIME_GUARD=1>)
