add_library(eacp-text STATIC
        Bidi.cpp
        Font.cpp
        GlyphAtlas.cpp
        GlyphRasterizer.cpp
        GlyphRenderer.cpp
        ShelfPacker.cpp
        TextRenderer.cpp
        UnicodeBidiTables.cpp
        UnicodeEmoji.cpp
        Utf8.cpp)

if (APPLE)
    target_sources(eacp-text PRIVATE
            CanvasGlyphs.cpp
            CanvasGlyphs-Apple.cpp
            GlyphRasterizer-Apple.mm)
    target_link_libraries(eacp-text PRIVATE
            eacp-canvas "-framework CoreText" "-framework CoreGraphics")
elseif (WIN32)
    target_sources(eacp-text PRIVATE
            CanvasGlyphs.cpp
            CanvasGlyphs-Windows.cpp
            GlyphRasterizer-Windows.cpp)
    target_link_libraries(eacp-text PRIVATE eacp-canvas dwrite)
elseif (ANDROID)
    target_sources(eacp-text PRIVATE GlyphRasterizer-Android.cpp)
    target_link_libraries(eacp-text PRIVATE jnigraphics)
elseif (EMSCRIPTEN)
    option(EACP_WEB_DEFAULT_FONTS
            "Embed DejaVu Sans and DejaVu Sans Mono in every web app linking eacp-text"
            ON)

    target_sources(eacp-text PRIVATE
            CanvasGlyphs.cpp
            CanvasGlyphs-Linux.cpp
            GlyphRasterizer-Linux.cpp
            FontDiscovery-Web.cpp)

    target_link_libraries(eacp-text PRIVATE eacp-canvas)
    target_compile_options(eacp-text PRIVATE --use-port=freetype --use-port=harfbuzz)
    target_link_options(eacp-text INTERFACE --use-port=freetype --use-port=harfbuzz)

    if (EACP_WEB_DEFAULT_FONTS)
        set(dejavu "${PROJECT_SOURCE_DIR}/ThirdParty/DejaVu")

        res_embed_add(eacp-text
                FILES
                    "${dejavu}/DejaVuSans.ttf"
                    "${dejavu}/DejaVuSans-Bold.ttf"
                    "${dejavu}/DejaVuSansMono.ttf"
                    "${dejavu}/DejaVuSansMono-Bold.ttf"
                NAMESPACE EacpTextFonts
                CATEGORY  EacpTextFonts)
    endif ()
elseif (UNIX)
    include(FindLinuxText)

    target_sources(eacp-text PRIVATE
            CanvasGlyphs.cpp
            CanvasGlyphs-Linux.cpp
            GlyphRasterizer-Linux.cpp
            FontDiscovery-Linux.cpp)

    target_link_libraries(eacp-text PRIVATE eacp-canvas eacp-linux-text)
endif ()

target_link_libraries(eacp-text PUBLIC eacp-gpu eacp-gpuwidgets)

set_default_target_setting(eacp-text)
eacp_enable_unity_build(eacp-text)
add_ide_sources(eacp-text)
