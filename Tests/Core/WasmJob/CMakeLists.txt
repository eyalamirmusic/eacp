# The module the jobs run, a WASI program from the compiler in use, embedded
# in each executable here since a page has no file to read it from.
add_executable(WasmJobProgram WasmJobProgram-Web.cpp)
set_target_properties(WasmJobProgram PROPERTIES
        SUFFIX .wasm
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Program")
# Optimised in every configuration, so that its endless recursion runs out of
# the engine's stack and not of the one in its own memory.
target_compile_options(WasmJobProgram PRIVATE -O2)
target_link_options(WasmJobProgram PRIVATE -sSTANDALONE_WASM
        -sERROR_ON_UNDEFINED_SYMBOLS=0 -sWARN_ON_UNDEFINED_SYMBOLS=0)

function(eacp_embed_wasm_job_program target)
    res_embed_add(${target}
            SCAN_DIR "${CMAKE_CURRENT_BINARY_DIR}/Program"
            DEPENDS WasmJobProgram
            NAMESPACE WasmJobProgram
            CATEGORY WasmJobProgram)
endfunction()

# One suite in both places a job can run: each group a page in headless
# Chrome, and the whole of it under node as WasmJobNode.
nano_add_executable(WasmJobTests SOURCES WasmJobTests-Web.cpp TARGETS eacp-core)
eacp_embed_wasm_job_program(WasmJobTests)
eacp_web_link_options(wasm_job_link_options)
target_link_options(WasmJobTests PRIVATE ${wasm_job_link_options})
target_link_libraries(WasmJobTests PRIVATE eacp-core-nested-pump)
eacp_web_discover_tests(WasmJobTests HEADLESS)

add_test(NAME WasmJobNode
        COMMAND ${EACP_WEB_TEST_NODE} "$<TARGET_FILE:WasmJobTests>")

# Jobs in an executable linked as an app is, in each thread mode
# (Tests/CMakeLists.txt registers them).
set(wasm_job_harnesses WasmJobHarness)

if (EACP_WEB_ATOMICS)
    list(APPEND wasm_job_harnesses WasmJobThreadsHarness)
endif ()

foreach (harness IN LISTS wasm_job_harnesses)
    add_executable(${harness} WasmJobHarness-Web.cpp)
    target_link_libraries(${harness} PRIVATE eacp-core)
    eacp_embed_wasm_job_program(${harness})
endforeach ()

eacp_web_executable(WasmJobHarness NO_GALLERY)

if (TARGET WasmJobThreadsHarness)
    eacp_web_executable(WasmJobThreadsHarness THREADS NO_GALLERY)
endif ()
