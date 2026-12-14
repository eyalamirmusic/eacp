add_library(eacp-ui STATIC)

# A lightweight component tier hosted in a single GPUView, drawn through its own
# distance-field shape batcher and eacp-text's glyph batcher. Portable C++ over
# the GPU module's public API - no APPLE/WIN32 branches - because everything
# per-platform is already below it in the GPU and text modules.
target_link_libraries(eacp-ui PUBLIC eacp-gpu eacp-gpuwidgets eacp-text)

target_sources(eacp-ui PRIVATE
        Common.cpp
        Component/Component.cpp
        Component/GPUComponent.cpp
        DragAndDrop/DragAndDrop.cpp
        Gestures/Gesture.cpp
        Gestures/Gestures.cpp
        Graphics/Graphics.cpp
        Host/ComponentHost.cpp
        Host/ComponentHostShaders.cpp
        Render/CoverageAtlas.cpp
        Render/DrawList.cpp
        Render/DrawPlayer.cpp
        Render/Gradient.cpp
        Render/GradientRamps.cpp
        Render/GradientShader.cpp
        Render/ImageBatch.cpp
        Render/ImageCache.cpp
        Render/ImageTexture.cpp
        Render/Layer.cpp
        Render/LayerRenderer.cpp
        Render/MaskCache.cpp
        Render/MeshBatch.cpp
        Render/PathShape.cpp
        Render/ShapeBatch.cpp
        Render/ShapeBuilder.cpp
        Widgets/ComboBox.cpp
        Widgets/ListBox.cpp
        Widgets/MenuBarComponent.cpp
        Widgets/PopupMenu.cpp
        Widgets/Tabs.cpp
        Widgets/Theme.cpp
        Widgets/TouchScroller.cpp
        Widgets/Viewport.cpp
        Widgets/Widgets.cpp)

# The one per-platform file: what draws setApplicationMenuBar's bar on desktop
# Linux, where eacp-graphics has no text to draw it with. It registers itself
# when the program starts and nothing calls into it, so every link of eacp-ui
# is told to keep it.
if (LINUX)
    target_sources(eacp-ui PRIVATE Widgets/MenuBarPresenter-Linux.cpp)
    target_link_options(eacp-ui INTERFACE "LINKER:--undefined=eacpUILinuxMenuBar")
endif ()

set_default_target_setting(eacp-ui)
eacp_enable_unity_build(eacp-ui)
add_ide_sources(eacp-ui)

# The one widget that knows the network: a view of the OnlineResources
# registry. Its own target so eacp-ui stays free of eacp-network, and an app
# with no downloads links nothing for them.
add_library(eacp-ui-network STATIC)
target_sources(eacp-ui-network PRIVATE
        Network/OnlineResourceMonitor.cpp
        Network/OnlineResourceMonitorWindow.cpp)
target_link_libraries(eacp-ui-network PUBLIC eacp-ui eacp-network)

set_default_target_setting(eacp-ui-network)
eacp_enable_unity_build(eacp-ui-network)
add_ide_sources(eacp-ui-network)
