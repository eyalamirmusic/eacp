add_library(eacp-canvas STATIC)

target_sources(eacp-canvas PRIVATE
        AlphaCanvas.cpp
        Clip.cpp
        ClipBounds.cpp
        Color.cpp
        ColorCanvas.cpp
        Coverage.cpp
        Edges.cpp
        Flatten.cpp
        Glyph.cpp
        Gradient.cpp
        Hairline.cpp
        Image.cpp
        ImageCaster.cpp
        ImageReduction.cpp
        Mask.cpp
        ParallelRasterizer.cpp
        Path.cpp
        Rasterizer.cpp
        RectRaster.cpp
        Shadow.cpp
        Stroke.cpp
        TransformedImage.cpp)

target_link_libraries(eacp-canvas PUBLIC eacp-core)

set_default_target_setting(eacp-canvas)
eacp_enable_unity_build(eacp-canvas)
eacp_force_optimization(eacp-canvas)
add_ide_sources(eacp-canvas)
