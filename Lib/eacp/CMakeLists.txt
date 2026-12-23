add_subdirectory(Core)
add_subdirectory(Network)

# A CPU rasterizer matching CoreGraphics' coverage, portable C++ on eacp-core.
add_subdirectory(Canvas)

# The build-time tool that lists what a Windows hot-reload app exports to its
# module (CMake/EacpExportList.cmake), and the library its tests link.
if (WIN32 AND NOT CMAKE_CROSSCOMPILING)
    add_subdirectory(ExportList)
endif ()

# Always added: it builds the shader codegen library (eacp-gpu-codegen), which
# is pure string generation, and returns before eacp-gpu when there is no GPU.
add_subdirectory(GPU)

# Always added: it builds the page bridge (eacp-webview-bridge), which speaks
# to a ScriptHost over Network's RPC, and returns before eacp-webview when
# there is no web runtime.
add_subdirectory(WebView)

# Always added: it builds the graph builder and the MIL writers (eacp-ml-graph),
# bytes in and bytes out, and returns before eacp-ml when there is no Core ML.
add_subdirectory(ML)

if (EACP_HAS_DRAW)
    add_subdirectory(Graphics)

    # The share sheet and the photo library: Apple's, and an `unsupported`
    # answer everywhere else.
    add_subdirectory(Share)
endif ()

if (EACP_HAS_GPU)
    # Portable C++ on top of eacp-gpu, which the GPU directory above built.
    add_subdirectory(GPUWidgets)

    # Batched textured quads, also on eacp-gpu alone - no glyphs involved.
    add_subdirectory(Sprites)

    # eacp-canvas's coverage and blending as compute kernels.
    add_subdirectory(CanvasGPU)
endif ()

if (EACP_HAS_TEXT)
    # Glyph rasterization + atlas caching, on top of the GPU module.
    add_subdirectory(Text)

    # Lightweight component tier: a whole widget tree in one GPUView, drawn
    # through the sprite and glyph batchers.
    add_subdirectory(UI)

    # After UI, because a document now builds into either tier: native shape
    # layers, or a component tree drawn through the coverage rasterizer.
    add_subdirectory(SVG)
endif ()

if (EACP_HAS_CAPTURE)
    add_subdirectory(Camera)
    add_subdirectory(CameraView)

    if (NOT ANDROID)
        add_subdirectory(Video)
        add_subdirectory(VideoView)
    endif ()
endif ()

if (EACP_HAS_DRAW)
    # After Camera, which it links where capture exists. Vision on Apple, an
    # empty fallback everywhere else.
    add_subdirectory(Vision)
endif ()

# Last: its parts link eacp-graphics and eacp-gpu where those were built.
add_subdirectory(TestSupport)
