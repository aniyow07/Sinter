# What the setup wizard puts on a PC, collected in one folder:
#
#   cmake --install build/release --component app --prefix build/installer/app
#
# (tools/build_installer.ps1 does this and then builds the wizard.) Everything is there except the
# models, which the wizard downloads, and NVIDIA's DLLs, which it gets from NVIDIA or from the PC:
# they may not be shared under an open-source licence.

set(_app DESTINATION . COMPONENT app)

install(TARGETS sinter sinter_convert_demucs RUNTIME ${_app})
install(FILES ${_ort_native}/onnxruntime.dll ${_ort_native}/onnxruntime_providers_shared.dll
              ${_ort_native}/onnxruntime_providers_cuda.dll ${_app})

# The Visual C++ runtime, beside the programs: a PC without developer tools may not have it.
set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT app)
set(CMAKE_INSTALL_UCRT_LIBRARIES OFF)  # part of Windows 10 and 11
include(InstallRequiredSystemLibraries)

install(DIRECTORY ${PROJECT_SOURCE_DIR}/assets/fonts/ DESTINATION fonts COMPONENT app)

# The settings beside the models, and the recipes for the Demucs converter. Made by tools/export
# and not in git: the install step stops if one is missing.
foreach(_model mel_band_roformer_kim htdemucs_ft htdemucs_6s)
  install(FILES ${PROJECT_SOURCE_DIR}/models/${_model}.json DESTINATION models COMPONENT app)
endforeach()
install(FILES ${PROJECT_SOURCE_DIR}/models/htdemucs_ft.recipe ${PROJECT_SOURCE_DIR}/models/htdemucs_6s.recipe
        DESTINATION recipes COMPONENT app)

# Licences: Sinter's, and of everything inside the programs.
install(FILES ${PROJECT_SOURCE_DIR}/LICENSE ${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md
              "${PROJECT_SOURCE_DIR}/installer/licences/Mel-Band RoFormer.txt" DESTINATION licences COMPONENT app)
foreach(_licence
    "JUCE.md|${juce_SOURCE_DIR}/LICENSE.md"
    "SDL.txt|${sdl3_SOURCE_DIR}/LICENSE.txt"
    "Dear ImGui.txt|${imgui_SOURCE_DIR}/LICENSE.txt"
    "Signalsmith Stretch.txt|${signalsmith-stretch_SOURCE_DIR}/LICENSE.txt"
    "Signalsmith Linear.txt|${signalsmith-linear_SOURCE_DIR}/LICENSE.txt"
    "ONNX Runtime.txt|${onnxruntime_SOURCE_DIR}/LICENSE"
    "ONNX Runtime, third-party notices.txt|${onnxruntime_SOURCE_DIR}/ThirdPartyNotices.txt")
  string(REPLACE "|" ";" _pair "${_licence}")
  list(GET _pair 0 _name)
  list(GET _pair 1 _file)
  install(FILES "${_file}" DESTINATION licences RENAME "${_name}" COMPONENT app)
endforeach()
