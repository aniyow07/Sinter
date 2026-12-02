# Shaders: HLSL compiled at build time by dxc into C headers (byte arrays), so no shader files
# ship beside sinter.exe. DXIL only for now (SDL GPU's D3D12 backend, its first choice on
# Windows); the Windows SDK's dxc has no SPIR-V output, so Vulkan/macOS need another compiler later.
#
#   sinter_add_shader(<target> <file.hlsl> <entry> <profile> <variable>)
# writes ${CMAKE_CURRENT_BINARY_DIR}/shaders/<variable>.h (const unsigned char <variable>[])
# and adds that folder to <target>'s include path.

find_program(SINTER_DXC dxc
  HINTS "$ENV{WindowsSdkVerBinPath}x64" "$ENV{WindowsSdkBinPath}x64"
  DOC "DirectX shader compiler (Windows SDK)")
if(NOT SINTER_DXC)
  message(FATAL_ERROR "dxc.exe not found: install the Windows SDK (comes with VS Build Tools) or set SINTER_DXC.")
endif()

function(sinter_add_shader target source entry profile variable)
  set(out_dir ${CMAKE_CURRENT_BINARY_DIR}/shaders)
  set(out ${out_dir}/${variable}.h)
  get_filename_component(abs ${source} ABSOLUTE)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${out_dir}
    COMMAND ${SINTER_DXC} -nologo -T ${profile} -E ${entry} -O3 -WX -Vn ${variable} -Fh ${out} ${abs}
    DEPENDS ${abs}
    COMMENT "dxc ${profile} ${entry} -> ${variable}.h"
    VERBATIM)
  target_sources(${target} PRIVATE ${out})
  target_include_directories(${target} PRIVATE ${out_dir})
endfunction()
