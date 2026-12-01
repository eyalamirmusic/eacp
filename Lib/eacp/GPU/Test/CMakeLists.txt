# What eacp's own test binaries link to stay at zero shader warnings: it turns
# setShaderWarningsAsErrors on before main(), so a warning throws and fails the
# case that compiled it, whether the binary runs under ctest or by hand. Not
# part of any library an app links.
add_library(eacp-gpu-shader-warnings-as-errors OBJECT ShaderWarningsAsErrors.cpp)
target_link_libraries(eacp-gpu-shader-warnings-as-errors PUBLIC eacp-gpu-codegen)
target_include_directories(eacp-gpu-shader-warnings-as-errors
        PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_default_target_setting(eacp-gpu-shader-warnings-as-errors)

function(eacp_shader_warnings_as_errors target)
    target_link_libraries(${target} PRIVATE eacp-gpu-shader-warnings-as-errors)
endfunction()
