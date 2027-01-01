add_library(eacp-ui STATIC)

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
        Render/PreparedImage.cpp
        Render/ShapeBatch.cpp
        Render/ShapeBuilder.cpp
        Widgets/ComboBox.cpp
        Widgets/EditorLines.cpp
        Widgets/ListBox.cpp
        Widgets/MenuBarComponent.cpp
        Widgets/PopupMenu.cpp
        Widgets/RubberBand.cpp
        Widgets/Tabs.cpp
        Widgets/Theme.cpp
        Widgets/TouchScroller.cpp
        Widgets/Viewport.cpp
        Widgets/Widgets.cpp)

if (LINUX)
    target_sources(eacp-ui PRIVATE Widgets/MenuBarPresenter-Linux.cpp)
    target_link_options(eacp-ui INTERFACE "LINKER:--undefined=eacpUILinuxMenuBar")
endif ()

set_default_target_setting(eacp-ui)
eacp_enable_unity_build(eacp-ui)
add_ide_sources(eacp-ui)

add_library(eacp-ui-network STATIC)
target_sources(eacp-ui-network PRIVATE
        Network/OnlineResourceMonitor.cpp
        Network/OnlineResourceMonitorWindow.cpp)
target_link_libraries(eacp-ui-network PUBLIC eacp-ui eacp-network)

if (EACP_HAS_THREADS AND EACP_HAS_SOCKETS AND NOT IOS AND NOT ANDROID)
    target_sources(eacp-ui-network PRIVATE
            Remote/RemoteInputQueue.cpp
            Remote/RemoteMessageWriter.cpp
            Remote/RemoteView.cpp
            Remote/RemoteViewClient.cpp
            Remote/RemoteViewMessages.cpp)
endif ()

set_default_target_setting(eacp-ui-network)
eacp_enable_unity_build(eacp-ui-network)
add_ide_sources(eacp-ui-network)
