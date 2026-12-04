# sinter_separation: splits a song into stems with the exported ONNX networks
# (Mel-Band RoFormer Kim -> vocals, htdemucs_ft -> drums, bass, other; opt-in htdemucs_6s -> guitar,
# piano). Background threads only.
# ONNX Runtime stays private to this module: public headers must not include it.

add_library(sinter_separation STATIC
  demucs.cpp
  demucs.h
  model_config.cpp
  model_config.h
  onnx_model.cpp
  onnx_model.h
  planar.h
  roformer.cpp
  roformer.h
  stem_splitter.cpp
  stem_splitter.h
  stft.cpp
  stft.h
  wiener_share.cpp
  wiener_share.h)
sinter_configure_target(sinter_separation)

target_link_libraries(sinter_separation
  PUBLIC  sinter_common
  PRIVATE onnxruntime::onnxruntime sinter_juce)  # juce_dsp: FFT
