# The generated kernels of one app, added by eacp_add_cpu_kernels with
# kernel_app, kernel_generator and kernel_objects set. In a directory of its own
# because eacp_force_optimization edits the directory's Debug flags under MSVC.

# Fixed because the kernels are counted only once the generator runs, at build
# time. A shard no kernel falls in is a file with no code.
set(shard_count 8)

set(output_dir "${CMAKE_CURRENT_BINARY_DIR}")
set(stamp "${output_dir}/generated.stamp")
set(report "${output_dir}/InterpretedKernels.txt")
set(registrations "${output_dir}/KernelRegistrations.cpp")
string(MAKE_C_IDENTIFIER "${kernel_objects}" kernel_set)
set(shards "")
math(EXPR last_shard "${shard_count} - 1")

foreach (shard RANGE ${last_shard})
    list(APPEND shards "${output_dir}/Kernels${shard}.cpp")
endforeach ()

# The generator leaves an unchanged file untouched, so it does not recompile.
add_custom_command(
        OUTPUT "${stamp}"
        BYPRODUCTS ${shards} "${registrations}" "${report}"
        COMMAND ${kernel_generator} --out "${output_dir}" --shards ${shard_count}
                --set ${kernel_set}
        COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
        DEPENDS ${kernel_generator}
        COMMENT "Generating CPU kernels for ${kernel_app}"
        VERBATIM)

add_library(${kernel_objects} OBJECT "${stamp}" "${registrations}")
target_link_libraries(${kernel_objects} PRIVATE eacp-cpu-compute ESIMD)
esimd_target_kernel_sources(${kernel_objects} ${shards})
target_compile_features(${kernel_objects} PRIVATE cxx_std_20)
set_target_properties(${kernel_objects} PROPERTIES
        CXX_SCAN_FOR_MODULES OFF
        MSVC_RUNTIME_CHECKS ""
        POSITION_INDEPENDENT_CODE ON
        UNITY_BUILD OFF)
set_default_target_setting(${kernel_objects})

# eacp-cpu-compute's own flags, which the interpreter's results depend on.
eacp_force_optimization(${kernel_objects})

if (MSVC)
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(${kernel_objects} PRIVATE /clang:-fno-math-errno)
    endif ()
else ()
    target_compile_options(${kernel_objects} PRIVATE -fno-math-errno)
endif ()
