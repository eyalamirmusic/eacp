# Example galleries: the demos of a group compiled into one executable that runs
# any of them, rather than one executable each, whose links were most of what
# building the examples cost. Apps/GPU/CMakeLists.txt is the model:
#
#   eacp_add_gallery(GPUGallery DESCRIPTION "...")
#   eacp_add_demo(GPUGallery Triangle SOURCES Triangle/Main.cpp LINKS eacp-gpu
#           DESCRIPTION "The hello-world triangle.")
#
#   if (EACP_HAS_TEXT)
#       eacp_add_demo(GPUGallery GlyphAtlas ...)
#   endif ()
#
# A demo source defines EACP_DEMO(<demo>) in place of main() (Apps/Gallery/Demo.h).
# `<gallery> --demo <demo> [args...]` runs one, `--list` prints them, and with no
# argument the list is printed and the first demo runs; on the web the page takes
# the same arguments, as ?arg=--demo&arg=<demo>, and the web gallery's list shows
# each demo as an entry of its own.
#
# EACP_STANDALONE_DEMOS builds each demo as an executable of its own instead,
# named after it, with a generated main(): what a debugger wants for one demo.
# Android and iOS are always built that way, since an app started from the home
# screen has no command line to pick a demo with, and so is a demo with
# precompiled shaders (eacp_add_demo's SHADERS).
option(EACP_STANDALONE_DEMOS "Build each gallery demo as an executable of its own" OFF)

if (ANDROID OR IOS OR EACP_STANDALONE_DEMOS)
    set(EACP_GALLERY_STANDALONE ON)
else ()
    set(EACP_GALLERY_STANDALONE OFF)
endif ()

# The bundle, subsystem and warning settings every example takes: a windowed one
# is a macOS bundle and a Windows GUI-subsystem app, a CONSOLE one neither.
function(eacp_demo_app_settings target console)
    if (NOT console)
        set_target_properties(${target} PROPERTIES MACOSX_BUNDLE TRUE)
        eacp_set_gui_subsystem(${target})
    endif ()

    set_default_target_setting(${target})
endfunction()

# eacp_add_gallery(<gallery> [CONSOLE] [NESTED_PUMP] [DESCRIPTION <text>]
#                  [ICON <png>] [DISPLAY_NAME <name>])
#
# CONSOLE says the demos print rather than open a window, and NESTED_PUMP that
# they block in their body (eacp_add_app's two flags, which the web reads);
# every demo of the gallery shares them, so demos that differ go in galleries
# of their own. Under EACP_STANDALONE_DEMOS no gallery target is made, and the
# flags go to each demo's own executable.
function(eacp_add_gallery gallery)
    cmake_parse_arguments(GALLERY "CONSOLE;NESTED_PUMP"
            "DESCRIPTION;ICON;DISPLAY_NAME" "" ${ARGN})

    set(flags "")

    foreach (flag CONSOLE NESTED_PUMP)
        if (GALLERY_${flag})
            list(APPEND flags ${flag})
        endif ()
    endforeach ()

    set_property(GLOBAL PROPERTY EACP_GALLERY_${gallery}_FLAGS "${flags}")
    set_property(GLOBAL PROPERTY EACP_GALLERY_${gallery}_DEMOS "")

    if (EACP_GALLERY_STANDALONE)
        return()
    endif ()

    set(identity "")

    foreach (key DESCRIPTION ICON DISPLAY_NAME)
        if (GALLERY_${key})
            list(APPEND identity ${key} "${GALLERY_${key}}")
        endif ()
    endforeach ()

    eacp_add_app(${gallery} ${flags} ${identity})
    target_link_libraries(${gallery} PRIVATE eacp-gallery)
    eacp_demo_app_settings(${gallery} "${GALLERY_CONSOLE}")
    eacp_enable_unity_build(${gallery})

    cmake_language(EVAL CODE
            "cmake_language(DEFER CALL eacp_finish_gallery [==[${gallery}]==])")
endfunction()

# eacp_add_demo(<gallery> <demo> SOURCES <files>... [LINKS <targets>...]
#               [SHADERS <shader TUs>...] [DESCRIPTION <text>]
#               [ICON <png>] [DISPLAY_NAME <name>] [BUNDLE_ID <id>])
#
# Adds <demo>, whose sources define EACP_DEMO(<demo>), to the gallery, which
# links what the demo links. SHADERS are its eacp_add_precompiled_shaders
# sources, and a demo with them is always an executable of its own, with the
# gallery's flags: blobs embedded in a gallery would have every other demo in
# it report each shader it compiles as a precompiled one missing, and fail
# under EACP_REQUIRE_PRECOMPILED_SHADERS. DESCRIPTION is what --list and the
# web gallery show. ICON, DISPLAY_NAME and BUNDLE_ID are
# the standalone executable's (eacp_add_app's); in a gallery the gallery's own
# hold. Call it in the directory that made the gallery, where per-demo gating
# on the capability variables goes too.
function(eacp_add_demo gallery demo)
    cmake_parse_arguments(DEMO "" "DESCRIPTION;ICON;DISPLAY_NAME;BUNDLE_ID"
            "SOURCES;LINKS;SHADERS" ${ARGN})

    if (NOT DEMO_SOURCES)
        message(FATAL_ERROR "eacp_add_demo(${gallery} ${demo}): SOURCES is required")
    endif ()

    get_property(known GLOBAL PROPERTY EACP_GALLERY_${gallery}_FLAGS SET)

    if (NOT known)
        message(FATAL_ERROR "eacp_add_demo(${gallery} ${demo}): no "
                "eacp_add_gallery(${gallery}) before it")
    endif ()

    get_property(flags GLOBAL PROPERTY EACP_GALLERY_${gallery}_FLAGS)
    set_property(GLOBAL PROPERTY EACP_DEMO_${demo}_GALLERY ${gallery})
    set_property(GLOBAL PROPERTY EACP_DEMO_${demo}_DESCRIPTION "${DEMO_DESCRIPTION}")

    if (EACP_GALLERY_STANDALONE OR DEMO_SHADERS)
        set_property(GLOBAL PROPERTY EACP_DEMO_${demo}_STANDALONE TRUE)
        set(main "${CMAKE_CURRENT_BINARY_DIR}/${demo}-Demo/Main.cpp")
        eacp_write_demo_main("${main}" ${demo})

        set(identity "")

        foreach (key DESCRIPTION ICON DISPLAY_NAME BUNDLE_ID)
            if (DEMO_${key})
                list(APPEND identity ${key} "${DEMO_${key}}")
            endif ()
        endforeach ()

        eacp_add_app(${demo} ${DEMO_SOURCES} "${main}" ${flags} ${identity})
        target_link_libraries(${demo} PRIVATE eacp-gallery ${DEMO_LINKS})

        set(console OFF)

        if ("CONSOLE" IN_LIST flags)
            set(console ON)
        endif ()

        eacp_demo_app_settings(${demo} ${console})

        if (DEMO_SHADERS)
            eacp_add_precompiled_shaders(${demo} SOURCES ${DEMO_SHADERS})
        endif ()

        return()
    endif ()

    set_property(GLOBAL APPEND PROPERTY EACP_GALLERY_${gallery}_DEMOS ${demo})
    target_sources(${gallery} PRIVATE ${DEMO_SOURCES})
    target_link_libraries(${gallery} PRIVATE ${DEMO_LINKS})

    # Read by the web gallery's list, which shows each demo as an entry.
    set_property(TARGET ${gallery} APPEND PROPERTY EACP_GALLERY_DEMOS ${demo})
endfunction()

# eacp_demo_target(<out_var> <demo>)
#
# The target <demo> is built into: its gallery, or its own executable when it
# is standalone. For what a demo adds to its target beyond eacp_add_demo's
# arguments, such as res_embed_add.
function(eacp_demo_target out_var demo)
    get_property(gallery GLOBAL PROPERTY EACP_DEMO_${demo}_GALLERY)
    get_property(standalone GLOBAL PROPERTY EACP_DEMO_${demo}_STANDALONE)

    if (NOT gallery)
        message(FATAL_ERROR "eacp_demo_target: no demo ${demo}")
    endif ()

    if (standalone)
        set(${out_var} ${demo} PARENT_SCOPE)
    else ()
        set(${out_var} ${gallery} PARENT_SCOPE)
    endif ()
endfunction()

# eacp_demo_launch(<target_var> <arguments_var> <demo>)
#
# The executable that runs <demo> and the arguments that pick it (--demo <demo>
# in a gallery, none standalone), for a test that runs the demo. Both empty when
# no such demo was added, as when its gating left it out.
function(eacp_demo_launch target_var arguments_var demo)
    get_property(gallery GLOBAL PROPERTY EACP_DEMO_${demo}_GALLERY)
    get_property(standalone GLOBAL PROPERTY EACP_DEMO_${demo}_STANDALONE)

    if (NOT gallery)
        set(${target_var} "" PARENT_SCOPE)
        set(${arguments_var} "" PARENT_SCOPE)
    elseif (standalone)
        set(${target_var} ${demo} PARENT_SCOPE)
        set(${arguments_var} "" PARENT_SCOPE)
    else ()
        set(${target_var} ${gallery} PARENT_SCOPE)
        set(${arguments_var} --demo ${demo} PARENT_SCOPE)
    endif ()
endfunction()

# A demo's own main(), for EACP_STANDALONE_DEMOS.
function(eacp_write_demo_main file demo)
    get_property(description GLOBAL PROPERTY EACP_DEMO_${demo}_DESCRIPTION)
    file(CONFIGURE OUTPUT "${file}" @ONLY CONTENT [==[
#include <Gallery/Demo.h>

namespace @demo@Demo
{
int runDemo(int argc, char** argv);
}

int main(int argc, char** argv)
{
    static constexpr auto demo =
        eacp::Gallery::Demo {"@demo@", R"eacp(@description@)eacp", @demo@Demo::runDemo};

    return eacp::Gallery::runStandalone(demo, argc, argv);
}
]==])
endfunction()

# Run once the gallery's directory is done, when every demo is added: writes
# the gallery's main() and its demo table, in the order the demos were added.
function(eacp_finish_gallery gallery)
    get_property(demos GLOBAL PROPERTY EACP_GALLERY_${gallery}_DEMOS)
    list(LENGTH demos count)

    set(declarations "")
    set(entries "")

    foreach (demo IN LISTS demos)
        get_property(description GLOBAL PROPERTY EACP_DEMO_${demo}_DESCRIPTION)
        string(APPEND declarations
                "namespace ${demo}Demo\n{\nint runDemo(int argc, char** argv);\n}\n\n")
        string(APPEND entries "        eacp::Gallery::Demo {\"${demo}\",\n"
                "                             R\"eacp(${description})eacp\",\n"
                "                             ${demo}Demo::runDemo},\n")
    endforeach ()

    set(main "${CMAKE_CURRENT_BINARY_DIR}/${gallery}-Gallery/Main.cpp")
    file(CONFIGURE OUTPUT "${main}" @ONLY CONTENT [==[
#include <Gallery/Demo.h>

#include <array>

@declarations@int main(int argc, char** argv)
{
    static constexpr auto demos = std::array<eacp::Gallery::Demo, @count@> {
@entries@    };

    return eacp::Gallery::runGallery("@gallery@", demos, argc, argv);
}
]==])

    target_sources(${gallery} PRIVATE "${main}")
endfunction()
