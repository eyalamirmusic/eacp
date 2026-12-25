# The packer and the atlas are portable logic, driven here by a stub glyph
# source rather than by an installed font — no GPU device and no platform text
# stack involved, so these run and mean the same thing everywhere eacp-text
# builds.
nano_add_executable(TextTests
        NO_MAIN
        SOURCES
            ShelfPackerTests.cpp
            GlyphAtlasTests.cpp
            GlyphRasterizerTests.cpp
            ShapingTests.cpp
            TextRenderingTests.cpp
            TextRendererTests.cpp
            GlyphRendererTests.cpp
            MemoryFontTests.cpp
            VariableFontTests.cpp
            FontPresenceTests.cpp
            EmojiPresentationTests.cpp
            BidiTests.cpp
            CanvasEngineTests.cpp
            CanvasFontInstanceTests.cpp
            TestMain.cpp
        TARGETS eacp-text)

res_embed_add(TextTests
        FILES
            "${PROJECT_SOURCE_DIR}/ThirdParty/DejaVu/DejaVuSans.ttf"
            "${PROJECT_SOURCE_DIR}/Apps/GPU/VariableFont/InterVariable-Subset.ttf"
        NAMESPACE TextTestFonts
        CATEGORY TextTestFonts)

# The end-to-end rendering tests draw through the sprite renderer.
target_link_libraries(TextTests PRIVATE eacp-sprites)

if (NOT ANDROID)
    target_sources(TextTests PRIVATE CanvasMaskTests.cpp)
endif ()

# Text drawn by the renderer against the same line drawn by CoreGraphics.
if (APPLE)
    target_sources(TextTests PRIVATE
            CanvasGlyphTests-Apple.cpp
            CoreGraphicsMatchTests-Apple.cpp)
    target_link_libraries(TextTests PRIVATE
            "-framework CoreText" "-framework CoreGraphics")
endif ()

# The shared font registry (memory fonts + PostScript-name resolution) is a
# Windows construction — CoreText gives the Apple side both for free.
if (WIN32)
    target_sources(TextTests PRIVATE
            CanvasEngine-WindowsTests.cpp
            CanvasItalic-WindowsTests.cpp
            FontResolution-WindowsTests.cpp
            PlatformItalic-WindowsTests.cpp
            RenderingDevice-WindowsTests.cpp)
endif ()

# Text and off-screen snapshots with no DirectComposition device, the state a
# session with no desktop compositor (a service, a CI runner, session 0 over
# ssh) is in. Its own binary, because its main has to set
# EACP_DCOMP_UNAVAILABLE before the process-wide compositor is first built.
if (WIN32)
    nano_add_executable(NoCompositionTests
            NO_MAIN
            SOURCES
                NoComposition-WindowsTests.cpp
            TARGETS eacp-text)
endif ()

# Which face the emoji property makes the rasterizer choose, and the visual
# order the bidi pass shapes a mixed-direction line in, are the Linux backend's
# own rules; CoreText and DirectWrite decide both for themselves.
if (LINUX)
    target_sources(TextTests PRIVATE
            BitmapStrike-LinuxTests.cpp
            EmojiPresentation-LinuxTests.cpp
            Bidi-LinuxTests.cpp)
endif ()

# The web shapes through the same rasterizer, in the DejaVu Sans it embeds; it
# has no colour emoji face for the presentation rule to choose. The suite draws
# through WebGPU, so it runs in headless Chrome as GPUTests does, one page per
# group; a page has no environment, so the fonts are required whenever the
# build embeds them rather than when EACP_REQUIRE_FONTS says so.
if (EMSCRIPTEN)
    target_sources(TextTests PRIVATE Bidi-LinuxTests.cpp)
    target_compile_definitions(TextTests PRIVATE
            EACP_TEST_BUNDLED_FONTS=$<BOOL:${EACP_WEB_DEFAULT_FONTS}>)

    eacp_web_link_options(text_web_link_options)
    target_link_options(TextTests PRIVATE ${text_web_link_options})
    target_link_libraries(TextTests PRIVATE eacp-core-nested-pump)
    set_target_properties(TextTests PROPERTIES EACP_WEB_NESTED_PUMP TRUE)
    eacp_web_discover_tests(TextTests HEADLESS)
endif ()
