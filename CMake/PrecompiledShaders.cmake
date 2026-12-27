option(EACP_PRECOMPILE_SHADERS
        "Compile the shaders of apps wired with eacp_add_precompiled_shaders at build time and embed the blobs. When OFF, those apps compile every shader at run time."
        ON)

set(EACP_PRECOMPILE_SHADER_BACKENDS "" CACHE STRING
        "The backends every eacp_add_precompiled_shaders call compiles for, from metal, dxbc, dxil and spirv, overriding each call's BACKENDS. Empty: the call's BACKENDS, else the target platform's own (metal on Apple, dxbc on Windows, spirv on Linux and Android).")

option(EACP_PRECOMPILE_DXIL
        "Precompile DXIL with DXC for Shader Model 6.0 devices wherever DXBC is precompiled, and embed both. OFF embeds DXBC alone, which every D3D12 device loads."
        ON)

set(EACP_PRECOMPILE_FXC_OPTIMIZATION "default" CACHE STRING
        "The level FXC compiles precompiled DXBC at: default, skip, 0, 1, 2 or 3. The runtime's level is separate: Fxc::setOptimization, or EACP_FXC_OPTIMIZATION in the environment.")
set_property(CACHE EACP_PRECOMPILE_FXC_OPTIMIZATION PROPERTY STRINGS default skip 0 1 2 3)

set(EACP_DXC_DIRECTORY "" CACHE PATH
        "The folder holding the dxcompiler.dll precompiled DXIL is compiled with. Empty: the DirectX Shader Compiler release below, downloaded once at configure time.")

# The release the runtime's Dxc::enableFromOnlineResource fetches too
# (Lib/eacp/GPU/Dxc), so the build and the runtime compile with one DXC.
# Cache entries rather than normal variables: eacp_add_precompiled_shaders runs
# in the consumer's directory, which a project that fetches eacp keeps outside
# the scope this file is included in.
set(EACP_DXC_RELEASE_TAG "v1.9.2609"
        CACHE INTERNAL "The DirectX Shader Compiler release eacp compiles DXIL with")
set(EACP_DXC_RELEASE_URL
        "https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.9.2609/dxc_2026_09_29.zip"
        CACHE INTERNAL "Where EACP_DXC_RELEASE_TAG downloads from")
set(EACP_DXC_RELEASE_SHA256
        "ad31b1fc8443175d204f77a611fdb3ef2ec42759bdc2f1167368de24a4a7e7f1"
        CACHE INTERNAL "The SHA-256 of EACP_DXC_RELEASE_URL's archive")

# EACP_SHADER_SET() names each set with __COUNTER__, which Clang 23 reports
# under -Wpedantic as a C2y extension; every compiler eacp builds with has it.
include(CheckCXXCompilerFlag)
check_cxx_compiler_flag(-Wc2y-extensions EACP_HAS_C2Y_EXTENSIONS_WARNING)

function(eacp_allow_counter_macro target)
    if (EACP_HAS_C2Y_EXTENSIONS_WARNING)
        target_compile_options(${target} PRIVATE -Wno-c2y-extensions)
    endif ()
endfunction()

# Whether `xcrun -sdk macosx metal` can run. An Xcode without its Metal Toolchain
# component still answers `xcrun --find metal`, so the compiler is asked for its
# version instead. Probed once per build directory; delete the cache entry after
# installing the toolchain.
function(eacp_probe_metal_toolchain out_var)
    if (NOT DEFINED EACP_METAL_TOOLCHAIN_FOUND)
        execute_process(
                COMMAND xcrun -sdk macosx metal --version
                RESULT_VARIABLE result
                OUTPUT_QUIET
                ERROR_QUIET)

        if (result EQUAL 0)
            set(found ON)
        else ()
            set(found OFF)
        endif ()

        set(EACP_METAL_TOOLCHAIN_FOUND ${found} CACHE INTERNAL
                "Whether xcrun -sdk macosx metal runs on this host")
    endif ()

    set(${out_var} ${EACP_METAL_TOOLCHAIN_FOUND} PARENT_SCOPE)
endfunction()

# The target platform's own backend: the one dialect its ShaderLibrary reads.
function(eacp_default_shader_backend out_var)
    if (APPLE)
        set(${out_var} metal PARENT_SCOPE)
    elseif (WIN32)
        set(${out_var} dxbc PARENT_SCOPE)
    else ()
        set(${out_var} spirv PARENT_SCOPE)
    endif ()
endfunction()

# Why this host cannot compile `backend`, or empty when it can.
function(eacp_shader_backend_unavailable_reason backend out_var)
    set(reason "")

    if (backend STREQUAL "metal")
        if (NOT APPLE)
            set(reason "Metal is compiled on a Mac only")
        else ()
            eacp_probe_metal_toolchain(metal_found)

            if (NOT metal_found)
                string(CONCAT reason
                        "the Metal Toolchain is not installed; install it with "
                        "xcodebuild -downloadComponent MetalToolchain, then "
                        "reconfigure with -UEACP_METAL_TOOLCHAIN_FOUND")
            endif ()
        endif ()
    elseif (backend STREQUAL "dxbc")
        if (NOT WIN32)
            set(reason "DXBC is compiled on a Windows host only")
        endif ()
    elseif (backend STREQUAL "dxil")
        if (NOT WIN32)
            set(reason "DXIL is compiled on a Windows host only")
        elseif (NOT EACP_PRECOMPILE_DXIL)
            set(reason "EACP_PRECOMPILE_DXIL is OFF")
        endif ()
    elseif (backend STREQUAL "spirv")
        if (NOT TARGET eacp-spirv)
            set(reason "eacp-spirv is not built (EACP_BUILD_SPIRV is OFF)")
        endif ()
    endif ()

    set(${out_var} "${reason}" PARENT_SCOPE)
endfunction()

# The backends an app's shaders are compiled for: EACP_PRECOMPILE_SHADER_BACKENDS
# when set, else the call's BACKENDS, else the platform's own, with dxil beside
# dxbc under EACP_PRECOMPILE_DXIL; each one this host cannot compile is dropped
# with a STATUS line saying why.
function(eacp_resolve_shader_backends app requested out_var)
    if (EACP_PRECOMPILE_SHADER_BACKENDS)
        set(requested ${EACP_PRECOMPILE_SHADER_BACKENDS})
    endif ()

    if (NOT requested)
        eacp_default_shader_backend(requested)
    endif ()

    string(TOLOWER "${requested}" requested)

    if (EACP_PRECOMPILE_DXIL AND "dxbc" IN_LIST requested)
        list(APPEND requested dxil)
    endif ()

    set(known metal dxbc dxil spirv)
    set(backends "")

    foreach (backend IN LISTS requested)
        if (NOT backend IN_LIST known)
            message(FATAL_ERROR "eacp_add_precompiled_shaders(${app}): unknown "
                    "backend '${backend}'; expected metal, dxbc, dxil or spirv")
        endif ()

        eacp_shader_backend_unavailable_reason(${backend} reason)

        if (reason)
            message(STATUS "${app}: not precompiling ${backend} shaders: ${reason}")
        else ()
            list(APPEND backends ${backend})
        endif ()
    endforeach ()

    list(REMOVE_DUPLICATES backends)
    set(${out_var} "${backends}" PARENT_SCOPE)
endfunction()

# The release's bin/ folder the shader host can load: the target's
# architecture, since the host is built for it.
function(eacp_dxc_architecture out_var)
    if (CMAKE_CXX_COMPILER_ARCHITECTURE_ID)
        set(architecture "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
    else ()
        set(architecture "${CMAKE_SYSTEM_PROCESSOR}")
    endif ()

    string(TOLOWER "${architecture}" architecture)

    if (architecture MATCHES "arm64|aarch64")
        set(${out_var} arm64 PARENT_SCOPE)
    elseif (architecture MATCHES "^(x86|i.86)$")
        set(${out_var} x86 PARENT_SCOPE)
    else ()
        set(${out_var} x64 PARENT_SCOPE)
    endif ()
endfunction()

function(eacp_dxc_unavailable app problem)
    message(FATAL_ERROR
            "eacp_add_precompiled_shaders(${app}): precompiled DXIL needs the "
            "DirectX Shader Compiler, and ${problem}. Point -DEACP_DXC_DIRECTORY "
            "at a folder holding dxcompiler.dll (a DXC release's bin/x64 or "
            "bin/arm64), or precompile DXBC alone with -DEACP_PRECOMPILE_DXIL=OFF.")
endfunction()

# The folder holding the dxcompiler.dll the shader host compiles DXIL with:
# EACP_DXC_DIRECTORY, else EACP_DXC_RELEASE downloaded once and unpacked under
# CPM_SOURCE_CACHE when set, else the build directory. Only the build loads it;
# an app that embeds DXIL never needs DXC on the user's machine.
function(eacp_locate_precompile_dxc app out_var)
    if (EACP_DXC_DIRECTORY)
        if (NOT EXISTS "${EACP_DXC_DIRECTORY}/dxcompiler.dll")
            eacp_dxc_unavailable(${app}
                    "EACP_DXC_DIRECTORY (${EACP_DXC_DIRECTORY}) holds no dxcompiler.dll")
        endif ()

        set(${out_var} "${EACP_DXC_DIRECTORY}" PARENT_SCOPE)
        return()
    endif ()

    if (CPM_SOURCE_CACHE)
        set(root "${CPM_SOURCE_CACHE}/eacp-dxc")
    else ()
        set(root "${CMAKE_BINARY_DIR}/_deps/eacp-dxc")
    endif ()

    eacp_dxc_architecture(architecture)
    set(release "${root}/${EACP_DXC_RELEASE_TAG}")
    set(directory "${release}/bin/${architecture}")

    if (NOT EXISTS "${directory}/dxcompiler.dll")
        set(archive "${root}/${EACP_DXC_RELEASE_TAG}.zip")
        message(STATUS "Downloading the DirectX Shader Compiler "
                "${EACP_DXC_RELEASE_TAG} for precompiled DXIL")

        file(DOWNLOAD "${EACP_DXC_RELEASE_URL}" "${archive}"
                STATUS status
                TLS_VERIFY ON)
        list(GET status 0 code)
        list(GET status 1 reason)

        if (NOT code EQUAL 0)
            file(REMOVE "${archive}")
            eacp_dxc_unavailable(${app}
                    "downloading ${EACP_DXC_RELEASE_URL} failed: ${reason}")
        endif ()

        file(SHA256 "${archive}" hash)

        if (NOT hash STREQUAL EACP_DXC_RELEASE_SHA256)
            file(REMOVE "${archive}")
            eacp_dxc_unavailable(${app}
                    "${EACP_DXC_RELEASE_URL} downloaded with SHA-256 ${hash}, not "
                    "${EACP_DXC_RELEASE_SHA256}")
        endif ()

        file(REMOVE_RECURSE "${release}")
        file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${release}")
        file(REMOVE "${archive}")

        if (NOT EXISTS "${directory}/dxcompiler.dll")
            eacp_dxc_unavailable(${app}
                    "the release unpacked into ${release} has no "
                    "bin/${architecture}/dxcompiler.dll")
        endif ()
    endif ()

    set(${out_var} "${directory}" PARENT_SCOPE)
endfunction()

# Adds sources written by emitRegisteredNativeKernel to a target that links
# ESIMD, compiled again for AVX2 where esimd_target_kernel_sources does so. Each
# kernel then registers the widest compile the CPU runs.
function(eacp_add_tiered_kernel_sources target)
    esimd_target_kernel_sources(${target} ${ARGN})
    esimd_target_supports_avx2(${target} is_tiered)

    if (is_tiered)
        string(MAKE_C_IDENTIFIER "${target}" kernel_set)
        target_compile_definitions(${target} PRIVATE
                EACP_TIERED_KERNEL_SET=${kernel_set})
    endif ()
endfunction()

# Generates C++ for every compute kernel of an app's shader sets at build time
# and compiles it into <app>, where each CpuCompute::Executor made for one of
# those kernels runs it instead of interpreting (GPU/README.md, "Compiling
# kernels for the CPU at build time"). A kernel the generator refuses is listed
# in <binary dir>/<app>-CpuKernels/InterpretedKernels.txt and interpreted.
#
# The objects are linked by name rather than archived, since nothing refers to
# them: into <app>, or, when <app> is a static library, into whatever links it.
function(eacp_add_cpu_kernels app)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "SOURCES;LINK")

    if (CMAKE_CROSSCOMPILING)
        message(STATUS "${app}: CPU kernels not generated when cross-compiling; "
                "the kernels will be interpreted")
        return()
    endif ()

    set(kernel_app ${app})
    set(kernel_generator ${app}-cpu-kernel-generator)
    set(kernel_objects ${app}-cpu-kernels)
    set(generator_main
            "${CMAKE_CURRENT_BINARY_DIR}/${app}-CpuKernelHost/CpuKernelHostMain.cpp")
    configure_file("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/CpuKernelHostMain.cpp.in"
            "${generator_main}" @ONLY)

    add_executable(${kernel_generator} "${generator_main}" ${ARG_SOURCES})
    target_link_libraries(${kernel_generator} PRIVATE eacp-cpu-compute ${ARG_LINK})

    # As for <app>-shaders, so that one LINK serves both tools.
    if (TARGET eacp-gpu)
        target_link_libraries(${kernel_generator} PRIVATE eacp-gpu)
    endif ()

    set_default_warnings_level(${kernel_generator})
    eacp_allow_counter_macro(${kernel_generator})
    set_target_properties(${kernel_generator} PROPERTIES EXCLUDE_FROM_ALL ON)

    add_subdirectory("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/CpuKernels"
            "${CMAKE_CURRENT_BINARY_DIR}/${app}-CpuKernels")

    target_link_libraries(${app} PRIVATE
            $<TARGET_OBJECTS:${kernel_objects}> eacp-cpu-compute)
    message(STATUS "${app}: CPU kernels generated at build time")
endfunction()

# Compiles an app's shaders at build time and embeds the blobs, which every
# ShaderLibrary then loads instead of compiling its source (GPU/README.md,
# "Compiling shaders at build time").
#
#   eacp_add_precompiled_shaders(<app>
#       SOURCES <shader TUs>...      built into the host tool; no main(). Their
#                                    EACP_SHADER_SET()s register themselves
#       [LINK <targets>...]          what those TUs link beyond eacp-gpu
#       [BACKENDS <metal|dxbc|dxil|spirv>...]  default: the platform's own
#       [METAL_SDKS <sdk>...]        default macosx
#       [METAL_MIN_OS <ver|sdk=ver>...]
#       [CPU_KERNELS])               also compile the kernels for the CPU backend
#
# Builds <app>-shaders, a host executable of the sources and the generated
# main, runs it into <binary dir>/<app>-PrecompiledShaders and embeds every blob
# it lists under the EacpShaders category, in a namespace of <app>'s own, so a
# static library and the app linking it can each call this. Editing a shader TU
# rebuilds the tool, which reruns it. EACP_PRECOMPILE_SHADER_BACKENDS overrides
# BACKENDS for every call, and EACP_PRECOMPILE_DXIL adds dxil wherever dxbc is
# compiled. Off with EACP_PRECOMPILE_SHADERS, when cross-compiling (iOS,
# Android), and when no requested backend can be compiled on this host: the app
# then compiles its shaders at run time.
#
# CPU_KERNELS also compiles C++ generated from the sets' compute kernels into
# <app> (eacp_add_cpu_kernels), with or without eacp-gpu or a shader backend.
function(eacp_add_precompiled_shaders app)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "CPU_KERNELS"
            "" "SOURCES;SHADER_SETS;LINK;BACKENDS;METAL_SDKS;METAL_MIN_OS")

    if (NOT ARG_SOURCES)
        message(FATAL_ERROR "eacp_add_precompiled_shaders(${app}): SOURCES is required")
    endif ()

    if (ARG_SHADER_SETS OR "SHADER_SETS" IN_LIST ARG_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR
                "eacp_add_precompiled_shaders(${app}): SHADER_SETS is gone. Drop "
                "it: each EACP_SHADER_SET() in SOURCES now registers itself, so "
                "write `EACP_SHADER_SET() { visit<MyShader>(); }` with no name "
                "(eacp/GPU/Codegen/ShaderSets.h).")
    endif ()

    if (NOT EACP_PRECOMPILE_SHADERS)
        message(STATUS "${app}: precompiled shaders OFF (EACP_PRECOMPILE_SHADERS)")
        return()
    endif ()

    if (ARG_CPU_KERNELS)
        eacp_add_cpu_kernels(${app} SOURCES ${ARG_SOURCES} LINK ${ARG_LINK})
    endif ()

    if (CMAKE_CROSSCOMPILING)
        message(STATUS "${app}: precompiled shaders skipped when cross-compiling; "
                "shaders compile at runtime")
        return()
    endif ()

    if (NOT TARGET eacp-shader-compiler OR NOT TARGET eacp-gpu)
        message(STATUS "${app}: no eacp-gpu; shaders compile at runtime")
        return()
    endif ()

    eacp_resolve_shader_backends(${app} "${ARG_BACKENDS}" backends)

    if (NOT backends)
        message(STATUS "${app}: no shader backend to precompile on this host; "
                "shaders compile at runtime")
        return()
    endif ()

    set(flags "")

    if ("metal" IN_LIST backends)
        if (NOT ARG_METAL_SDKS)
            set(ARG_METAL_SDKS macosx)
        endif ()

        if (NOT ARG_METAL_MIN_OS AND CMAKE_OSX_DEPLOYMENT_TARGET)
            set(ARG_METAL_MIN_OS "macosx=${CMAKE_OSX_DEPLOYMENT_TARGET}")
        endif ()

        foreach (sdk IN LISTS ARG_METAL_SDKS)
            list(APPEND flags --metal-sdk ${sdk})
        endforeach ()

        foreach (version IN LISTS ARG_METAL_MIN_OS)
            list(APPEND flags --metal-min-os ${version})
        endforeach ()
    else ()
        list(APPEND flags --no-metal)
    endif ()

    set(output_dir "${CMAKE_CURRENT_BINARY_DIR}/${app}-PrecompiledShaders")
    set(tool_inputs "")

    if (NOT "dxbc" IN_LIST backends)
        list(APPEND flags --no-dxbc)
    else ()
        list(APPEND flags --fxc-optimization ${EACP_PRECOMPILE_FXC_OPTIMIZATION})
    endif ()

    if ("dxil" IN_LIST backends)
        eacp_locate_precompile_dxc(${app} dxc_directory)
        list(APPEND flags --dxc "${dxc_directory}")
        list(APPEND tool_inputs "${dxc_directory}/dxcompiler.dll")
    endif ()

    if (NOT "spirv" IN_LIST backends)
        list(APPEND flags --no-spirv)
    endif ()

    list(JOIN backends ", " backend_names)
    message(STATUS "${app}: precompiled shaders (${backend_names})")

    # Neither directory may be named <app>-Shaders: beside the <app>-shaders
    # executable, a case-insensitive file system (macOS, Windows) sees one name.
    set(tool ${app}-shaders)
    set(tool_main "${CMAKE_CURRENT_BINARY_DIR}/${app}-ShaderHost/ShaderHostMain.cpp")
    configure_file("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ShaderHostMain.cpp.in"
            "${tool_main}" @ONLY)

    add_executable(${tool} "${tool_main}" ${ARG_SOURCES})
    target_link_libraries(${tool} PRIVATE eacp-shader-compiler eacp-gpu ${ARG_LINK})
    set_default_warnings_level(${tool})
    eacp_allow_counter_macro(${tool})
    set_target_properties(${tool} PROPERTIES EXCLUDE_FROM_ALL ON)

    set(manifest "${output_dir}/manifest.txt")

    add_custom_command(
            OUTPUT "${manifest}"
            COMMAND $<TARGET_FILE:${tool}>
                    --out "${output_dir}"
                    --manifest "${manifest}"
                    ${flags}
            DEPENDS ${tool} ${tool_inputs}
            COMMENT "Compiling shaders for ${app} (${backend_names})"
            VERBATIM)

    # Every set goes in the one category the runtime reads, each under a
    # namespace of its own: a library's set and that of the app linking it are
    # two registrations in one executable, where a shared namespace would be
    # one getter and one set of data symbols defined twice.
    string(MAKE_C_IDENTIFIER "EacpShaders_${app}" namespace)
    get_property(namespace_owner GLOBAL PROPERTY
            EACP_PRECOMPILED_SHADERS_NAMESPACE_${namespace})

    if (namespace_owner AND NOT namespace_owner STREQUAL app)
        message(FATAL_ERROR "eacp_add_precompiled_shaders(${app}): its "
                "embedded namespace, ${namespace}, is already ${namespace_owner}'s; "
                "rename one of the two targets")
    endif ()

    set_property(GLOBAL PROPERTY
            EACP_PRECOMPILED_SHADERS_NAMESPACE_${namespace} ${app})

    # MANIFEST mode depends on the manifest itself and, through its depfile,
    # on every blob the manifest lists.
    res_embed_add(${app}
            MANIFEST "${manifest}"
            BASE_DIRECTORY "${output_dir}"
            NAMESPACE ${namespace}
            CATEGORY EacpShaders)
endfunction()
