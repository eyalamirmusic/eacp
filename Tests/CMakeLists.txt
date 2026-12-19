set(CMAKE_FOLDER Tests)

find_package(NanoTest REQUIRED)

set(NANO_TEST_GROUP_BY PREFIX)
set(CMAKE_UNITY_BUILD ${EACP_UNITY_BUILD_TESTS})

# The hand-written shaders a suite carries, one file per dialect, embedded and
# keyed by their path under DIRECTORY (default: the suite's Shaders/), which
# TestShaders.h reads back. FILES embeds those paths alone, for a suite that
# shares a few of another's.
function(eacp_embed_test_shaders target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "DIRECTORY" "FILES")

    if (NOT ARG_DIRECTORY)
        set(ARG_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Shaders")
    endif ()

    if (ARG_FILES)
        list(TRANSFORM ARG_FILES PREPEND "${ARG_DIRECTORY}/" OUTPUT_VARIABLE shaders)
    else ()
        file(GLOB_RECURSE shaders CONFIGURE_DEPENDS
                "${ARG_DIRECTORY}/*.metal"
                "${ARG_DIRECTORY}/*.hlsl"
                "${ARG_DIRECTORY}/*.glsl"
                "${ARG_DIRECTORY}/*.wgsl")
    endif ()

    res_embed_add(${target}
            FILES ${shaders}
            BASE_DIRECTORY "${ARG_DIRECTORY}"
            NAMESPACE TestShaders
            CATEGORY TestShaders
            TU_COUNT 8)
endfunction()

# Labels a NanoTest suite's ctest entries `nightly`, which CI runs only on its
# nightly schedule: the named GROUPS, or every entry when none is named. Call
# after the suite's nano_add_executable, in the same directory. On the web the
# entries eacp_web_discover_tests registers per group or case are labelled
# instead (Web/DiscoverTests.cmake); other cross builds register none.
function(eacp_nightly_tests target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "GROUPS")

    if (EMSCRIPTEN)
        if (NOT ARG_GROUPS)
            set(ARG_GROUPS "*")
        endif ()

        set_target_properties(${target} PROPERTIES
                EACP_WEB_NIGHTLY_GROUPS "${ARG_GROUPS}")
        return()
    endif ()

    if (CMAKE_CROSSCOMPILING)
        return()
    endif ()

    set(nightly_file "${CMAKE_CURRENT_BINARY_DIR}/${target}Nightly.cmake")

    if (ARG_GROUPS)
        string(JOIN "\" \"" groups ${ARG_GROUPS})
        file(WRITE "${nightly_file}"
                "foreach (name IN ITEMS \"${groups}\")\n"
                "    if (name IN_LIST ${target}_TESTS)\n"
                "        set_tests_properties(\"\${name}\" PROPERTIES LABELS nightly)\n"
                "    endif ()\n"
                "endforeach ()\n")
    else ()
        file(WRITE "${nightly_file}"
                "set_tests_properties(\${${target}_TESTS} PROPERTIES LABELS nightly)\n")
    endif ()

    set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${nightly_file}")
endfunction()

add_subdirectory(Core)

if (APPLE)
    add_subdirectory(ObjC)
endif ()

# Configure-time checks of the Apple setup; they need Xcode, not a target.
if (CMAKE_HOST_APPLE)
    add_subdirectory(AppleSetup)
endif ()

# A host project configured with this build's compiler, which the web's em++
# cannot stand in for; nor does the web precompile.
if (NOT EMSCRIPTEN)
    add_subdirectory(PrecompiledShaders)
endif ()

add_subdirectory(Network)

if (TARGET eacp-export-list)
    add_subdirectory(ExportList)
endif ()

# Windows dev mode through eacp_add_hot_reload itself; macOS and Linux are
# covered by the lower layers' suites and the in-tree examples.
if (WIN32)
    add_subdirectory(HotReload)
endif ()

add_subdirectory(Spirv)

if (EACP_HAS_DRAW)
    add_subdirectory(Graphics)
    add_subdirectory(Share)
endif ()

# Always added: the shader codegen tests are pure string generation, and the
# directory returns before the device suites unless EACP_HAS_GPU.
if (NOT IOS)
    add_subdirectory(GPU)
    add_subdirectory(CpuCompute)
endif ()

# Always added: the graph and MIL writer tests are bytes in and bytes out, and
# the directory returns before the Core ML suite unless EACP_HAS_COREML.
if (NOT IOS)
    add_subdirectory(ML)
endif ()

if (EACP_HAS_GPU AND NOT IOS)
    add_subdirectory(GPUWidgets)
endif ()

if (EACP_HAS_TEXT AND NOT IOS)
    add_subdirectory(Text)
    add_subdirectory(UI)

    # The parse layer and the geometry it builds. Above UI in the list because
    # SVGComponent is a UI::Component, and none of these needs a window.
    add_subdirectory(SVG)
endif ()

if (EACP_HAS_CAPTURE AND NOT IOS)
    add_subdirectory(Camera)
endif ()

# The video playback stack above the Decoder interface — frame queueing,
# playhead-to-frame selection, the clock — is portable C++, so these run
# against a synthetic decoder with no media file and no codec involved.
if (EACP_HAS_CAPTURE AND NOT ANDROID)
    add_subdirectory(Video)
endif ()

# Hand pose: Vision on Apple, the unsupported fallback everywhere else.
if (EACP_HAS_DRAW AND NOT IOS AND NOT EMSCRIPTEN)
    add_subdirectory(Vision)
endif ()

# Codegen tests exercise eacp's WebView events/hooks format registrations,
# so they only run on the platforms where the WebView library (and its
# eacp-webview-codegen object lib) are built.
if (EACP_HAS_WEBVIEW)
    add_subdirectory(Codegen)
endif ()

# Always added: ScriptHostTests needs no web runtime and no graphics. The
# directory returns after it unless EACP_HAS_WEBVIEW.
add_subdirectory(WebView)

# One ctest entry per case group, through node, for every suite the web builds,
# in place of the one whole-suite entry each, which ctest is told to ignore.
# The suites wait in nested pumps (runEventLoopUntil and what is built on it),
# so they link the JSPI half of the loop, and run on node's file system.
if (EMSCRIPTEN)
    eacp_web_link_options(node_link_options NODE_FILESYSTEM)
    set(web_suites "")

    foreach (suite CoreTests NetworkTests GPUCodegenTests CpuComputeTests
            MLGraphTests ScriptHostTests GraphicsTests ShareTests GPUWidgetsTests
            UITests SVGTests)
        if (TARGET ${suite})
            target_link_options(${suite} PRIVATE ${node_link_options})
            target_link_libraries(${suite} PRIVATE eacp-core-nested-pump)
            eacp_web_discover_tests(${suite})
            list(APPEND web_suites ${suite})
        endif ()
    endforeach ()

    # Discovered by their own directories, into headless Chrome rather than node.
    foreach (suite GPUTests GPUNoPumpTests TextTests SVGImageTests)
        if (TARGET ${suite})
            list(APPEND web_suites ${suite})
        endif ()
    endforeach ()

    file(WRITE "${CMAKE_BINARY_DIR}/CTestCustom.cmake"
            "set(CTEST_CUSTOM_TESTS_IGNORE ${web_suites})\n")

    if (TARGET CpuComputeBench)
        target_link_options(CpuComputeBench PRIVATE ${node_link_options})
    endif ()

    # The demos whose headless entry runs on every push, one a feature: 2D
    # drawing, text, images, a WebGPU render, GPU compute, widgets and input,
    # a console demo and an animation. Every other demo's headless entry,
    # including one added later, is labelled `nightly`.
    set(EACP_WEB_SMOKE_DEMOS RetainedShapes KeyInspector Images Teapot Compute
            WidgetGallery Console RotatingTriangle)

    # One example's entries, named after it: the gallery that runs it with it
    # picked when it is a demo (eacp_demo_launch, Apps/Gallery/Gallery.cmake),
    # else its own executable, or nothing when neither was built. Apps is
    # configured before Tests, so every demo is known here. ARGUMENTS follow
    # the ones that pick the demo. NAME replaces the example's own as the
    # entries' name, for a second run of it with other ARGUMENTS; NIGHTLY
    # labels them `nightly`, as it does a demo's headless entry when the demo
    # is not in EACP_WEB_SMOKE_DEMOS.
    function(eacp_web_add_example_tests example)
        cmake_parse_arguments(PARSE_ARGV 1 EXAMPLE "NIGHTLY"
                "NAME;COMPANION;RUN_FOR" "ARGUMENTS")

        if (NOT EXAMPLE_NAME)
            set(EXAMPLE_NAME ${example})
        endif ()

        set(target "")
        set(arguments "")

        if (COMMAND eacp_demo_launch)
            eacp_demo_launch(target arguments ${example})
        endif ()

        set(nightly_names "")

        if (EXAMPLE_NIGHTLY)
            set(nightly_names ${EXAMPLE_NAME} ${EXAMPLE_NAME}Headless)
        elseif (target AND NOT example IN_LIST EACP_WEB_SMOKE_DEMOS)
            set(nightly_names ${EXAMPLE_NAME}Headless)
        endif ()

        if (NOT target AND TARGET ${example})
            set(target ${example})
        endif ()

        if (NOT target)
            return()
        endif ()

        set(options NAME ${EXAMPLE_NAME})
        list(APPEND arguments ${EXAMPLE_ARGUMENTS})

        if (arguments)
            list(APPEND options ARGUMENTS ${arguments})
        endif ()

        if (EXAMPLE_COMPANION)
            list(APPEND options COMPANION "${EXAMPLE_COMPANION}")
        endif ()

        if (EXAMPLE_RUN_FOR)
            list(APPEND options RUN_FOR ${EXAMPLE_RUN_FOR})
        endif ()

        eacp_web_add_app_tests(${target} ${options})

        foreach (name IN LISTS nightly_names)
            if (TEST ${name})
                set_tests_properties(${name} PROPERTIES LABELS nightly)
            endif ()
        endforeach ()
    endfunction()

    # The example apps and the quit harnesses, built without JSPI as an app
    # is. HelloNetwork in a browser shows the browser's own rules - CORS,
    # forbidden headers, opaque redirects - that the node-run cases cannot; a
    # harness checks that a real exit with work in flight stays clean, and
    # NoPumpWaitHarness that a refused wait keeps its contract. Console and
    # ZipDemo are examples of every platform, run unchanged (in ConsoleGallery,
    # which links JSPI for its nested-pump demos).
    # The GPU examples that compute and exit: under node, the path a page with
    # no WebGPU takes (no device, said once); in headless Chrome, the kernels
    # on the real device, failing on any validation error it reports.
    # CpuCompute's threaded row stands down without threads. PathBench, a
    # benchmark taking half a minute on an M4 Max, is left out.
    foreach (example HelloLoop QuitWithTimerHarness QuitWithFetchHarness
            NoPumpWaitHarness ZipDemo WebWindowHarness WebPageCanvasHarness
            Compute CpuCompute)
        eacp_web_add_example_tests(${example})
    endforeach ()

    # Console's four ticks a second apart, twenty a second here. AsyncCompute
    # at its own size - eight million elements, forty million iterations of
    # CPU work beside each dispatch - takes up to 9 s on SwiftShader, so each
    # push runs it small and the nightly run at that size as AsyncComputeFull.
    eacp_web_add_example_tests(Console ARGUMENTS --ticks-per-second 20)
    eacp_web_add_example_tests(AsyncCompute
            ARGUMENTS --elements 65536 --cpu-iterations 1000000)
    eacp_web_add_example_tests(AsyncCompute NAME AsyncComputeFull NIGHTLY)

    # The app data directory, kept in IndexedDB across a reload of the page.
    eacp_web_add_example_tests(PersistentStorageHarness)

    # Files dropped on a window's canvas and picked through <input type=file>.
    eacp_web_add_example_tests(WebFilesHarness)

    # The thread modes from one eacp-core. A THREADS page is served
    # cross-origin isolated (Launch.mjs --isolated), for SharedArrayBuffer.
    eacp_web_add_example_tests(WebNoThreadsHarness)

    if (TARGET WebThreadsHarness)
        set(names WebThreadsHarness)
        set(modes node)

        if (EACP_WEB_CHROME)
            list(APPEND names WebThreadsHarnessHeadless)
            list(APPEND modes headless)
        endif ()

        foreach (name mode IN ZIP_LISTS names modes)
            eacp_web_launch_command(command WebThreadsHarness ${mode})
            add_test(NAME ${name}
                    COMMAND ${command}
                    WORKING_DIRECTORY "$<TARGET_FILE_DIR:WebThreadsHarness>")
            set_tests_properties(${name} PROPERTIES
                    FAIL_REGULAR_EXPRESSION "Aborted;aborted:;Assertion failed;FAIL"
                    TIMEOUT 60)

            if (mode STREQUAL "headless")
                eacp_web_require_shared_chrome(${name} WebThreadsHarness)
            endif ()
        endforeach ()
    endif ()

    # A WEB_THREADS demo's threaded twin, run as its Gallery copy is below.
    if (TARGET ParallelFractalThreads)
        eacp_web_add_app_tests(ParallelFractalThreads RUN_FOR 1)

        if (NOT ParallelFractalThreads IN_LIST EACP_WEB_SMOKE_DEMOS)
            set_tests_properties(ParallelFractalThreadsHeadless
                    PROPERTIES LABELS nightly)
        endif ()
    endif ()

    # Every windowed demo of the web's Gallery, in headless Chrome alone: run
    # for a second, it must report no error and present a frame of more than
    # one colour (eacp_web_add_app_tests RUN_FOR). A demo added to the
    # gallery is tested here, nightly, with no line of its own. ShaderWarmUp
    # compiles and raymarches one shape a scene rather than 24: on the runner's
    # SwiftShader the default took 35 s to over a minute, and four took 3-8 s;
    # the nightly run has four as ShaderWarmUpFullHeadless.
    get_property(windowed_demos GLOBAL PROPERTY EACP_GALLERY_Gallery_DEMOS)

    foreach (demo IN LISTS windowed_demos)
        set(demo_arguments "")

        if (demo STREQUAL "ShaderWarmUp")
            set(demo_arguments ARGUMENTS --complexity 1)
            eacp_web_add_example_tests(${demo} NAME ShaderWarmUpFull NIGHTLY
                    RUN_FOR 1 ARGUMENTS --complexity 4)
        endif ()

        eacp_web_add_example_tests(${demo} RUN_FOR 1 ${demo_arguments})
    endforeach ()

    # The network examples: HelloNetwork, and the others, which block in main()
    # through the nested pump. Their <app>-run talks to the public hosts they
    # default to; their ctest entries get the test server as a companion, whose
    # URL they take as their last argument, so the entries run offline.
    foreach (example HelloNetwork OnlineResourceDemo Http BasicHttp)
        eacp_web_add_example_tests(${example} COMPANION
                "${PROJECT_SOURCE_DIR}/Tests/Network/Web/TestServer.mjs")
    endforeach ()

    # A C++ exception out of a main() suspended in a nested pump must abort at
    # once with its message, under node and in a page, rather than leave the
    # runtime alive.
    if (TARGET ThrowFromMainHarness)
        set(names ThrowFromMainHarness)
        set(modes node)

        if (EACP_WEB_CHROME)
            list(APPEND names ThrowFromMainHarnessHeadless)
            list(APPEND modes headless)
        endif ()

        foreach (name mode IN ZIP_LISTS names modes)
            eacp_web_launch_command(command ThrowFromMainHarness ${mode})
            add_test(NAME ${name}
                    COMMAND ${command}
                    WORKING_DIRECTORY "$<TARGET_FILE_DIR:ThrowFromMainHarness>")
            set_tests_properties(${name} PROPERTIES
                    PASS_REGULAR_EXPRESSION
                    "Aborted\\(uncaught exception: std::runtime_error: ThrowFromMainHarness threw on purpose\\)"
                    TIMEOUT 20)

            if (mode STREQUAL "headless")
                eacp_web_require_shared_chrome(${name} ThrowFromMainHarness)
            endif ()
        endforeach ()
    endif ()
endif ()

# The example gallery's launcher, headless: the demos grouped by module, and a
# child of the gallery's own executable captured into a console view, its
# output in order and its exit code (Apps/Gallery/Launcher/Launcher.h).
if (TARGET Gallery AND EACP_HAS_TEXT AND NOT EMSCRIPTEN)
    add_test(NAME GallerySelfTest COMMAND Gallery --self-test)
    set_tests_properties(GallerySelfTest PROPERTIES TIMEOUT 120)
endif ()

# Every test binary that can compile a shader treats a compiler warning as an
# error, which fails the case that compiled it (Lib/eacp/GPU/Test).
foreach (test_target IN ITEMS
        GPUCodegenTests GPUTests GPUWidgetsTests GPUWidgetsValidationTests
        TextTests NoCompositionTests UITests SVGTests SVGImageTests
        CameraTests VideoTests MLTests WebViewTests WebViewPresentTests)
    if (TARGET ${test_target})
        eacp_shader_warnings_as_errors(${test_target})
    endif ()
endforeach ()

# The suites that check with eacp-test-support (Lib/eacp/TestSupport).
foreach (test_target IN ITEMS
        CoreTests EmbeddedViewTests GPUCodegenTests GPUTests GraphicsTests
        NativeChildSurfaceTests NetworkTests NoCompositionTests SVGImageTests
        SVGTests TextTests UITests VideoTests WebViewGtkTests WebViewPresentTests
        WebViewTests)
    if (TARGET ${test_target})
        target_link_libraries(${test_target} PRIVATE eacp-test-support)
    endif ()
endforeach ()
