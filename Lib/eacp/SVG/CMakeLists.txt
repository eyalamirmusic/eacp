add_library(eacp-svg STATIC)

target_sources(eacp-svg PRIVATE
        NumberReader.cpp
        SVGAttributes.cpp
        SVGClip.cpp
        SVGComponent.cpp
        SVGElement.cpp
        SVGGeometry.cpp
        SVGGradient.cpp
        SVGImage.cpp
        SVGImageHost.cpp
        SVGPathParser.cpp
        XMLParser.cpp)

target_link_libraries(eacp-svg PUBLIC eacp-graphics eacp-ui)

set_default_target_setting(eacp-svg)
eacp_enable_unity_build(eacp-svg)
add_ide_sources(eacp-svg)
