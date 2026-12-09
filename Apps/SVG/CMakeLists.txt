set(CMAKE_FOLDER Examples/SVG)

# The SVG demo, in the example gallery under SVG (Apps/Gallery/Gallery.cmake).

eacp_add_demo(SVG
        SOURCES SVG/Main.cpp
        LINKS eacp-svg
        DESCRIPTION "An embedded SVG file parsed and drawn by an SVGComponent.")

eacp_demo_target(svg_target SVG)
res_embed_add(${svg_target}
        FILES SVG/example.svg
        NAMESPACE SVGDemoAssets
        CATEGORY SVGDemoAssets)
