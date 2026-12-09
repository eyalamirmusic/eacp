set(CMAKE_FOLDER Examples/Plugins)

# Host and plugin each draw a GPUView, so a window and a device are the whole
# of what the pair needs - the same everywhere the graphics modules build. The
# plugins stay modules of their own; each host is a demo in the gallery, its
# plugin's path given to its source alone, since the module's demos share one
# library.
eacp_add_plugin(DemoPlugin DemoPlugin/Plugin.cpp)
target_link_libraries(DemoPlugin PRIVATE eacp-gpu)

eacp_add_demo(PluginHost
        SOURCES PluginHost/Main.cpp
        LINKS eacp-gpu
        DESCRIPTION "Loads a plugin with its own eacp copy, shows both windows, unloads it.")

eacp_demo_target(plugin_host_target PluginHost)
add_dependencies(${plugin_host_target} DemoPlugin)
set_property(SOURCE PluginHost/Main.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        DEMO_PLUGIN_PATH="$<TARGET_FILE:DemoPlugin>")

# A module links with undefined symbols allowed, so a missing platform source
# would surface as a failed dlopen in the host rather than as a link error
# here. This is only these plugins' own build, not a rule for every one of them.
if (LINUX)
    target_link_options(DemoPlugin PRIVATE LINKER:--no-undefined)
endif ()

# The X11 embedding path a DAW uses: a host window's id handed across a C ABI
# to a plugin copy that draws into it with the GPU and is pumped by the host's
# loop. The host resolves its own eacp symbols and the plugin resolves its
# own: the executable exports nothing and DynamicLibrary opens the module
# RTLD_LOCAL.
if (LINUX)
    eacp_add_plugin(X11Plugin X11Plugin/Plugin.cpp)
    target_link_libraries(X11Plugin PRIVATE eacp-gpu)
    target_link_options(X11Plugin PRIVATE LINKER:--no-undefined)

    eacp_add_demo(X11Host
            SOURCES X11Host/Main.cpp
            LINKS eacp-graphics
            DESCRIPTION "Embeds an X11 plugin's GPU view in a host window, as a DAW does.")

    eacp_demo_target(x11_host_target X11Host)
    add_dependencies(${x11_host_target} X11Plugin)
    set_property(SOURCE X11Host/Main.cpp APPEND PROPERTY COMPILE_DEFINITIONS
            X11_PLUGIN_PATH="$<TARGET_FILE:X11Plugin>")
endif ()
