# ONNX Runtime (runs the exported stem models) and the NVIDIA libraries its CUDA provider needs.
#
#   onnxruntime::onnxruntime   imported target: headers + onnxruntime.lib / onnxruntime.dll
#   SINTER_RUNTIME_DLLS        every DLL that must sit next to sinter.exe for the GPU path
#
# Sources (pinned, hash-checked, downloaded into build/<preset>/_deps):
#   - ONNX Runtime 1.32.0 GPU (CUDA 13): Microsoft's official NuGet package (a zip).
#   - cuDNN 9.28.1.4 for CUDA 13: NVIDIA's official Python wheel (also a zip; we only take the DLLs).
#   - cuBLAS (CUDA 13): from the CUDA Toolkit installed on this PC ($CUDA_PATH).
# Without a usable GPU, ONNX Runtime falls back to its CPU provider (see separation/onnx_model.cpp).

include(FetchContent)

FetchContent_Declare(onnxruntime
  URL      https://globalcdn.nuget.org/packages/microsoft.ml.onnxruntime.gpu.windows.1.32.0.nupkg
  URL_HASH SHA256=485c1af4e5719d7336c2f1cdf6d3342a3fcec88d3bad9621e33a283fff77c4c7
  DOWNLOAD_NAME onnxruntime-gpu-1.32.0.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR none)   # no CMake project inside: only unpack

FetchContent_Declare(cudnn
  URL      https://files.pythonhosted.org/packages/48/9c/26e6bdd31c97c389aa565b49c916be0dec17dd61dad6cd33fee286d1b946/nvidia_cudnn_cu13-9.28.1.4-py3-none-win_amd64.whl
  URL_HASH SHA256=73d874c6bd8a1c75ca040228f77c4e163efe9bab3b65bd85914e2b7334ac68ee
  DOWNLOAD_NAME cudnn-9.28.1.4-cuda13.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR none)

FetchContent_MakeAvailable(onnxruntime cudnn)

set(_ort_native ${onnxruntime_SOURCE_DIR}/runtimes/win-x64/native)
add_library(onnxruntime::onnxruntime SHARED IMPORTED GLOBAL)
set_target_properties(onnxruntime::onnxruntime PROPERTIES
  IMPORTED_LOCATION             ${_ort_native}/onnxruntime.dll
  IMPORTED_IMPLIB               ${_ort_native}/onnxruntime.lib
  INTERFACE_INCLUDE_DIRECTORIES ${onnxruntime_SOURCE_DIR}/buildTransitive/native/include)

file(GLOB _cudnn_dlls ${cudnn_SOURCE_DIR}/nvidia/cu13/bin/*.dll ${cudnn_SOURCE_DIR}/nvidia/cudnn/bin/*.dll)
if(NOT _cudnn_dlls)
  message(WARNING "cuDNN DLLs not found in ${cudnn_SOURCE_DIR}; the GPU path will fall back to the CPU.")
endif()

set(_cuda_dlls "")
set(_cuda_bin "$ENV{CUDA_PATH}/bin/x64")
foreach(_dll cublas64_13.dll cublasLt64_13.dll)
  if(EXISTS "${_cuda_bin}/${_dll}")
    list(APPEND _cuda_dlls "${_cuda_bin}/${_dll}")
  else()
    message(WARNING "${_dll} not found in ${_cuda_bin} (CUDA Toolkit 13); the GPU path will fall back to the CPU.")
  endif()
endforeach()

set(SINTER_RUNTIME_DLLS
  ${_ort_native}/onnxruntime.dll
  ${_ort_native}/onnxruntime_providers_shared.dll
  ${_ort_native}/onnxruntime_providers_cuda.dll
  ${_cudnn_dlls}
  ${_cuda_dlls})

# Copy them next to the programs once at configure time (they never change for a given pin).
file(MAKE_DIRECTORY ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
file(COPY ${SINTER_RUNTIME_DLLS} DESTINATION ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
