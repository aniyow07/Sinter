# sinter_dsp: signal-processing building blocks: ramps, the stretch wrapper (later EQ, drum
# slicer). Signalsmith Stretch stays private to stretcher.cpp.

add_library(sinter_dsp STATIC
  beat_warp.cpp
  beat_warp.h
  dj_filter.h
  ducker.h
  echo_out.h
  effects/auto_wah.h
  effects/backspin.h
  effects/crush.h
  effects/echo.h
  effects/echo_throw.h
  effects/effect.h
  effects/filters.h
  effects/flanger.h
  effects/freeze.h
  effects/gate.h
  effects/history.h
  effects/lo_fi.h
  effects/metal.h
  effects/phaser.h
  effects/ping_pong.h
  effects/reverb.cpp
  effects/reverb.h
  effects/reverse.h
  effects/slice_loop.h
  effects/slicer.h
  effects/stutter.h
  effects/svf.h
  effects/tape_stop.h
  effects/telephone.h
  hold_effects.cpp
  hold_effects.h
  key_shift.h
  kill_eq.h
  limiter.cpp
  limiter.h
  low_cut.h
  slot_shaper.h
  loudness.cpp
  loudness.h
  linear_ramp.h
  stretcher.cpp
  stretcher.h)
sinter_configure_target(sinter_dsp)
target_link_libraries(sinter_dsp
  PUBLIC  sinter_common
  PRIVATE signalsmith-stretch)
