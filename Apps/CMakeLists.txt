set(CMAKE_FOLDER Examples)

if (ANDROID)
    add_subdirectory(Android)
    add_subdirectory(GPU)
    add_subdirectory(UI)
    add_subdirectory(SVG)
    add_subdirectory(Camera)
    return ()
endif ()

add_subdirectory(Console)
add_subdirectory(Network)

# Core ML is Apple's; the spike is a macOS console app.
if (EACP_HAS_COREML AND NOT IOS)
    add_subdirectory(ML)
endif ()

if (EACP_HAS_GPU)
    add_subdirectory(GPU)

    # Every host and plugin under here draws a GPUView, so a window and a
    # device are the whole of what the pairs need.
    add_subdirectory(Plugins)
endif ()

# This one paints through the platform's own 2D stack.
if (EACP_HAS_CONTEXT)
    add_subdirectory(Graphics)
endif ()

# The component tier draws itself in one GPUView through the glyph and sprite
# batchers, so a window and a rasterizer are the whole of what it needs.
if (EACP_HAS_TEXT)
    add_subdirectory(UI)
    add_subdirectory(SVG)

    # Video decode + playback through the GPU display stack. No WebView needed.
    if (EACP_HAS_CAPTURE AND NOT IOS)
        add_subdirectory(Video)
    endif ()

    if (EACP_HAS_WEBVIEW)
        add_subdirectory(WebView)
        add_subdirectory(Mixed)
    endif ()
endif ()

if (EACP_HAS_CAPTURE)
    add_subdirectory(Camera)
endif ()

# Every example executable under here ends on a shader compiler warning or
# error (Lib/eacp/GPU/Test), so the examples stay at zero too.
function(eacp_fail_examples_on_shader_diagnostics directory)
    get_property(targets DIRECTORY ${directory} PROPERTY BUILDSYSTEM_TARGETS)

    foreach (target IN LISTS targets)
        get_target_property(type ${target} TYPE)

        if (type STREQUAL "EXECUTABLE")
            eacp_fail_on_shader_diagnostics(${target})
        endif ()
    endforeach ()

    get_property(subdirectories DIRECTORY ${directory} PROPERTY SUBDIRECTORIES)

    foreach (subdirectory IN LISTS subdirectories)
        eacp_fail_examples_on_shader_diagnostics(${subdirectory})
    endforeach ()
endfunction()

if (EACP_HAS_GPU)
    eacp_fail_examples_on_shader_diagnostics(${CMAKE_CURRENT_SOURCE_DIR})
endif ()
