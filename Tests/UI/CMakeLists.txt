nano_add_executable(UITests
        SOURCES
            CanvasBoxShadowTests.cpp
            CanvasImageTests.cpp
            CanvasLayerTests.cpp
            CanvasMaskTests.cpp
            CanvasPaintTests.cpp
            CanvasShadowStateTests.cpp
            CanvasTextTests.cpp
            CanvasTransformTests.cpp
            CanvasTransparencyLayerTests.cpp
            ClipMaskTests.cpp
            ClippedFillTests.cpp
            ColorCanvasComponentTests.cpp
            ComboBoxTests.cpp
            ComponentRemovalTests.cpp
            CoverageAtlasTests.cpp
            CursorTests.cpp
            DrawListTests.cpp
            DragAndDropTests.cpp
            FileDragTests.cpp
            FileDropTests.cpp
            GestureTests.cpp
            GlyphEngineTests.cpp
            GPUComponentTests.cpp
            GradientRampsTests.cpp
            GradientTests.cpp
            HostForTests.cpp
            ImageBatchTests.cpp
            KeyboardTests.cpp
            ListBoxTests.cpp
            MagnifyTests.cpp
            MaskCacheTests.cpp
            MaskPlacementTests.cpp
            MenuBarComponentTests.cpp
            LayerTests.cpp
            ModuleShaderTests.cpp
            MouseEventTests.cpp
            OnlineResourceMonitorTests.cpp
            OverlayViewTests.cpp
            PathRendererTests.cpp
            PopupMenuTests.cpp
            PublicHeaderTests.cpp
            RepaintTests.cpp
            RetainedShapeTests.cpp
            RoundedShapeTests.cpp
            SafePointerTests.cpp
            ShadowTests.cpp
            ShapeBuilderTests.cpp
            SliderTests.cpp
            TabsTests.cpp
            TextEditorTests.cpp
            TextSpacingTests.cpp
            ThemeTests.cpp
            TouchScrollTests.cpp
            ViewportTests.cpp
        TARGETS eacp-ui eacp-canvas eacp-canvas-gpu eacp-sprites eacp-ui-network)

set_source_files_properties(PublicHeaderTests.cpp PROPERTIES
        SKIP_UNITY_BUILD_INCLUSION ON)

# A window still open when its process exits, closed from an exit handler or an
# earlier static's destructor, which ExitTests runs as a child: exit can only be
# seen from outside, and the web launches no process.
if (NOT EMSCRIPTEN)
    target_sources(UITests PRIVATE ExitTests.cpp)

    add_executable(ExitHarness ExitHarness.cpp)
    target_link_libraries(ExitHarness PRIVATE eacp-ui)

    target_compile_definitions(UITests PRIVATE
            EACP_EXIT_HARNESS="$<TARGET_FILE:ExitHarness>")
    add_dependencies(UITests ExitHarness)
endif ()

# ModuleShaderTests emits every shader this tier builds as GLSL and compiles it
# with glslang wherever eacp-spirv is built. The helper comes from Tests/GPU.
eacp_enable_glsl_compile_checks(UITests)

# The device cases need WebGPU, so on the web the suite runs in headless Chrome
# as GPUTests does, one page per group.
if (EMSCRIPTEN)
    target_sources(UITests PRIVATE DevicePresenceTests-Web.cpp)

    eacp_web_link_options(ui_web_link_options)
    target_link_options(UITests PRIVATE ${ui_web_link_options})
    target_link_libraries(UITests PRIVATE eacp-core-nested-pump)
    set_target_properties(UITests PROPERTIES EACP_WEB_NESTED_PUMP TRUE)
    eacp_web_discover_tests(UITests HEADLESS)
endif ()
