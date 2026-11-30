# What eacp's own test binaries and examples link to stay at zero shader
# warnings: it installs a shader compilation handler before main() that prints
# any warning or error a compiler reports and ends the process with a non-zero
# exit. Not part of any library an app links.
add_library(eacp-gpu-shader-diagnostics-check OBJECT FailOnShaderDiagnostics.cpp)
target_link_libraries(eacp-gpu-shader-diagnostics-check PUBLIC eacp-gpu-codegen)
target_include_directories(eacp-gpu-shader-diagnostics-check
        PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_default_target_setting(eacp-gpu-shader-diagnostics-check)

function(eacp_fail_on_shader_diagnostics target)
    target_link_libraries(${target} PRIVATE eacp-gpu-shader-diagnostics-check)
endfunction()
