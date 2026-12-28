# The example gallery: every module's demos compiled into one executable,
# `Gallery`, rather than one executable each, whose links were most of what
# building the examples cost. A module declares its demos in its own
# CMakeLists.txt (Apps/GPU/CMakeLists.txt is the model), each one line:
#
#   eacp_add_demo(Triangle SOURCES Triangle/Main.cpp LINKS eacp-gpu
#           DESCRIPTION "The hello-world triangle.")
#   eacp_add_demo(AsyncCompute CONSOLE NESTED_PUMP SOURCES ...)
#
# A demo source defines EACP_DEMO(<demo>) in place of main() (Apps/Gallery/Demo.h).
# Started with no argument the gallery opens its launcher window: the demos
# grouped by module, each launched as a child process of the gallery, a
# windowed one in its own window and a CONSOLE one with its output in a window
# of the launcher's (Apps/Gallery/Launcher). `Gallery --demo <demo> [args...]`
# runs one directly and `Gallery --list` prints them.
#
# On the web there are no child processes and the web gallery's index is the
# launcher, listing each demo as an entry of its own, which opens the page with
# ?arg=--demo&arg=<demo>. The demos go in two executables there, by what the
# page needs: `Gallery` the windowed ones, and `ConsoleGallery` the CONSOLE
# ones, which links the nested pump and so needs JSPI, so that a windowed demo
# does not ask the browser for it. A windowed NESTED_PUMP demo has no gallery
# on the web, and is a configure error there.
#
# Android and iOS build each demo as an app of its own instead, named after it,
# with a generated main(), since an app started from the home screen has no
# command line to pick a demo with. Everywhere else every demo is in a gallery.
if (ANDROID OR IOS)
    set(EACP_GALLERY_STANDALONE ON)
else ()
    set(EACP_GALLERY_STANDALONE OFF)
endif ()

# The launcher window is drawn by the component tier and starts each demo as a
# child process, so it is the desktop's: elsewhere the gallery with no
# argument prints the list and runs the first demo.
if (EACP_HAS_TEXT AND NOT EMSCRIPTEN AND NOT EACP_GALLERY_STANDALONE)
    set(EACP_GALLERY_LAUNCHER ON)
else ()
    set(EACP_GALLERY_LAUNCHER OFF)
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

# eacp_add_gallery_executables(<launcher sources>...)
#
# Called once, from Apps/Gallery, before any module adds a demo: makes Gallery
# (and ConsoleGallery on the web), and has their main()s written once the last
# module is done. A windowed app on the desktop, whatever its demos are, since
# each runs in a child of its own; the launcher sources are compiled in where
# EACP_GALLERY_LAUNCHER is on. Nothing on Android and iOS.
function(eacp_add_gallery_executables)
    if (EACP_GALLERY_STANDALONE)
        return()
    endif ()

    set(galleries Gallery)
    set_property(GLOBAL PROPERTY EACP_GALLERY_Gallery_FLAGS "")

    if (EMSCRIPTEN)
        list(APPEND galleries ConsoleGallery)
        set_property(GLOBAL PROPERTY EACP_GALLERY_ConsoleGallery_FLAGS
                "CONSOLE;NESTED_PUMP")
    endif ()

    set(icon "${PROJECT_SOURCE_DIR}/Apps/GPU/Teapot/Icon.png")

    # The web page lists the demos, which the modules add after this.
    set(EACP_WEB_FINISH_DIRECTORY "${PROJECT_SOURCE_DIR}/Apps")

    foreach (gallery IN LISTS galleries)
        get_property(flags GLOBAL PROPERTY EACP_GALLERY_${gallery}_FLAGS)
        set(console OFF)

        if ("CONSOLE" IN_LIST flags)
            set(console ON)
        endif ()

        eacp_add_app(${gallery} ${flags} ICON "${icon}"
                DESCRIPTION "eacp's examples: run one with --demo <name>.")
        target_link_libraries(${gallery} PRIVATE eacp-gallery)
        set_target_properties(${gallery} PROPERTIES EACP_IS_GALLERY TRUE)
        eacp_demo_app_settings(${gallery} ${console})
        eacp_enable_unity_build(${gallery})
        set_property(GLOBAL PROPERTY EACP_GALLERY_${gallery}_DEMOS "")
    endforeach ()

    if (EACP_GALLERY_LAUNCHER)
        target_sources(Gallery PRIVATE ${ARGN})
        target_link_libraries(Gallery PRIVATE eacp-ui)
    endif ()

    set_property(GLOBAL PROPERTY EACP_GALLERIES "${galleries}")
    cmake_language(DEFER DIRECTORY "${PROJECT_SOURCE_DIR}/Apps"
            CALL eacp_finish_galleries)
endfunction()

# The gallery a demo with these flags goes in, or empty on Android and iOS. On
# the web that is the gallery that is CONSOLE when the demo is and links its
# NESTED_PUMP when it has one: a plain CONSOLE demo goes in ConsoleGallery too,
# and a windowed NESTED_PUMP one in neither.
function(eacp_gallery_for_flags out_var flags)
    set(gallery "")

    if (NOT EACP_GALLERY_STANDALONE)
        get_property(galleries GLOBAL PROPERTY EACP_GALLERIES)

        foreach (candidate IN LISTS galleries)
            get_property(accepted GLOBAL PROPERTY EACP_GALLERY_${candidate}_FLAGS)

            if (NOT EMSCRIPTEN)
                set(gallery ${candidate})
                break()
            endif ()

            set(demo_console OFF)
            set(gallery_console OFF)

            if ("CONSOLE" IN_LIST flags)
                set(demo_console ON)
            endif ()

            if ("CONSOLE" IN_LIST accepted)
                set(gallery_console ON)
            endif ()

            if (demo_console STREQUAL gallery_console
                    AND (NOT "NESTED_PUMP" IN_LIST flags
                         OR "NESTED_PUMP" IN_LIST accepted))
                set(gallery ${candidate})
                break()
            endif ()
        endforeach ()
    endif ()

    set(${out_var} "${gallery}" PARENT_SCOPE)
endfunction()

# A module's demos for one gallery: an OBJECT library in the module's own
# directory, so what a demo adds there (res_embed_add, any per-directory custom
# command) attaches to it, and objects rather than an archive, so a
# self-registering source (res_embed's registration) is linked whether or not
# anything names it.
function(eacp_gallery_module_library out_var gallery module)
    set(library ${gallery}-${module})

    if (TARGET ${library})
        get_target_property(directory ${library} SOURCE_DIR)

        if (NOT directory STREQUAL CMAKE_CURRENT_SOURCE_DIR)
            message(FATAL_ERROR "eacp_add_demo: module ${module} already has "
                    "demos in ${directory}; give these a MODULE of their own")
        endif ()
    else ()
        add_library(${library} OBJECT)
        target_link_libraries(${library} PUBLIC eacp-gallery)
        target_link_libraries(${gallery} PRIVATE ${library})
        set_default_target_setting(${library})
        eacp_enable_unity_build(${library})
    endif ()

    set(${out_var} ${library} PARENT_SCOPE)
endfunction()

# A gallery demo's PLIST entries, kept for eacp_finish_galleries to give the
# gallery: each key once, whichever demo gave it, and a second demo giving it
# another value is an error, since the one executable can have only one. What
# is kept is each value's plist element, so ARRAY and INTEGER count in the
# comparison. The entries come as the name of the list holding them, as
# eacp_plist_parse_entries takes them.
function(eacp_gallery_add_plist_entries gallery demo list_var)
    if ("${${list_var}}" STREQUAL "")
        return()
    endif ()

    eacp_plist_parse_entries(plist "eacp_add_demo(${demo}): PLIST" ${list_var})
    math(EXPR last "${plist_COUNT} - 1")

    foreach (n RANGE ${last})
        set(key "${plist_KEY_${n}}")
        set(element "${plist_XML_${n}}")
        set(property EACP_GALLERY_${gallery}_PLIST_${key})
        get_property(known GLOBAL PROPERTY ${property} SET)

        if (NOT known)
            set_property(GLOBAL PROPERTY ${property} "${element}")
            set_property(GLOBAL PROPERTY ${property}_DEMO ${demo})
            set_property(GLOBAL APPEND PROPERTY EACP_GALLERY_${gallery}_PLIST_KEYS
                    ${key})
            continue()
        endif ()

        get_property(existing GLOBAL PROPERTY ${property})

        if (NOT existing STREQUAL element)
            get_property(owner GLOBAL PROPERTY ${property}_DEMO)
            string(REGEX REPLACE "[\n\t]" "" element "${element}")
            string(REGEX REPLACE "[\n\t]" "" existing "${existing}")
            message(FATAL_ERROR "eacp_add_demo(${demo}): PLIST ${key} is "
                    "${element}, but ${owner} gave ${gallery} ${existing}")
        endif ()
    endforeach ()
endfunction()

# The PLIST entries every demo of <gallery> gave, on its executable.
function(eacp_apply_gallery_plist gallery)
    get_property(keys GLOBAL PROPERTY EACP_GALLERY_${gallery}_PLIST_KEYS)

    if (NOT keys OR NOT APPLE)
        return()
    endif ()

    set(entries "")

    foreach (key IN LISTS keys)
        get_property(element GLOBAL PROPERTY EACP_GALLERY_${gallery}_PLIST_${key})
        string(APPEND entries "\t<key>${key}</key>\n\t${element}\n")
    endforeach ()

    eacp_append_plist_xml(${gallery} "${entries}")
endfunction()

# A gallery demo's SHADERS, kept for one eacp_add_precompiled_shaders call on
# its module's library, run once the module's directory is done, since that
# call makes one shader tool and one embedded set per target.
function(eacp_gallery_add_shaders library)
    set(property EACP_GALLERY_${library}_SHADERS)
    get_property(scheduled GLOBAL PROPERTY ${property} SET)

    if (NOT scheduled)
        # A deferred call reads its arguments when it runs, so the name goes in
        # as text, not as a variable of this scope.
        cmake_language(EVAL CODE
                "cmake_language(DEFER CALL eacp_precompile_gallery_shaders [[${library}]])")
    endif ()

    foreach (source IN LISTS ARGN)
        get_filename_component(path "${source}" ABSOLUTE)
        set_property(GLOBAL APPEND PROPERTY ${property} "${path}")
    endforeach ()
endfunction()

function(eacp_precompile_gallery_shaders library)
    get_property(sources GLOBAL PROPERTY EACP_GALLERY_${library}_SHADERS)
    eacp_add_precompiled_shaders(${library} SOURCES ${sources})
endfunction()

# A CPU_KERNELS demo's SHADERS, in its module library's one CPU kernel
# generator: the first such demo makes it and the others join it.
function(eacp_gallery_add_cpu_kernels library)
    if (NOT EACP_PRECOMPILE_SHADERS)
        return()
    endif ()

    if (TARGET ${library}-cpu-kernel-generator)
        target_sources(${library}-cpu-kernel-generator PRIVATE ${ARGN})
    else ()
        eacp_add_cpu_kernels(${library} SOURCES ${ARGN})
    endif ()
endfunction()

# eacp_add_demo(<demo> SOURCES <files>... [CONSOLE] [NESTED_PUMP] [X11]
#               [WEB_THREADS] [MODULE <module>] [LINKS <targets>...]
#               [SHADERS <shader TUs>... [CPU_KERNELS]]
#               [DESCRIPTION <text>] [ICON <png>] [DISPLAY_NAME <name>]
#               [BUNDLE_ID <id>] [ORIENTATION <orientation>...]
#               [PERMISSIONS <name>...]
#               [PLIST <key> [ARRAY] [INTEGER] <value>...])
#
# Adds <demo>, whose sources define EACP_DEMO(<demo>), to the gallery, under
# MODULE: the calling directory's name unless given, which is what the launcher
# groups by. Call it in the module's directory, where per-demo gating on the
# capability variables goes too.
#
# CONSOLE says the demo prints rather than opens a window, which the launcher
# shows its output for, and NESTED_PUMP that it blocks in its body
# (eacp_add_app's two flags; NESTED_PUMP matters on the web only). SHADERS are
# its eacp_add_precompiled_shaders sources, precompiled into its module's
# library together with every other SHADERS of that module once the module's
# directory is done; the gallery then has every demo report each shader it
# compiles at run time as a precompiled one missing, once per shader.
# CPU_KERNELS also compiles its SHADERS' compute kernels as C++ for the CPU
# backend (eacp_add_cpu_kernels), and no other demo's.
# DESCRIPTION is what the launcher, --list and the web gallery show. ICON,
# DISPLAY_NAME, BUNDLE_ID, ORIENTATION and PERMISSIONS are the app's on
# Android and iOS (eacp_add_app's), where every demo is an app of its own; a
# gallery ignores them.
#
# X11 says the demo needs the X11 preference a module it links asks for on
# Linux (the GTK WebView's, Docs/Linux.md, "WebView"): a gallery process
# running anything else, the launcher included, withdraws that preference so
# it stays on Wayland. It means nothing elsewhere.
#
# WEB_THREADS also builds, on the web only, <demo>Threads: the same sources as
# an app of its own linked THREADS, since the web Gallery has no threads.
#
# PLIST pairs are Info.plist entries (eacp_add_plist_entries): the demo's own
# app's on iOS, else its gallery's, gathered from every demo in it, where two
# demos may give the same key only with the same value.
function(eacp_add_demo demo)
    # PARSE_ARGV keeps a quoted list in PLIST one value, as an array.
    cmake_parse_arguments(PARSE_ARGV 1 DEMO
            "CONSOLE;NESTED_PUMP;X11;WEB_THREADS;CPU_KERNELS"
            "MODULE;DESCRIPTION;ICON;DISPLAY_NAME;BUNDLE_ID"
            "SOURCES;LINKS;SHADERS;PLIST;PERMISSIONS;ORIENTATION")

    if (NOT DEMO_SOURCES)
        message(FATAL_ERROR "eacp_add_demo(${demo}): SOURCES is required")
    endif ()

    if (DEMO_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "eacp_add_demo(${demo}): unknown arguments "
                "${DEMO_UNPARSED_ARGUMENTS}")
    endif ()

    if (DEMO_CPU_KERNELS AND NOT DEMO_SHADERS)
        message(FATAL_ERROR "eacp_add_demo(${demo}): CPU_KERNELS needs SHADERS")
    endif ()

    set(cpu_kernels "")

    if (DEMO_CPU_KERNELS)
        set(cpu_kernels CPU_KERNELS)
    endif ()

    get_property(taken GLOBAL PROPERTY EACP_DEMO_${demo}_MODULE SET)

    if (taken)
        message(FATAL_ERROR "eacp_add_demo(${demo}): a demo of that name exists")
    endif ()

    if (NOT DEMO_MODULE)
        get_filename_component(DEMO_MODULE "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
    endif ()

    set(flags "")

    foreach (flag CONSOLE NESTED_PUMP)
        if (DEMO_${flag})
            list(APPEND flags ${flag})
        endif ()
    endforeach ()

    set_property(GLOBAL PROPERTY EACP_DEMO_${demo}_MODULE "${DEMO_MODULE}")
    set_property(GLOBAL PROPERTY EACP_DEMO_${demo}_DESCRIPTION "${DEMO_DESCRIPTION}")
    set_property(GLOBAL PROPERTY EACP_DEMO_${demo}_CONSOLE "${DEMO_CONSOLE}")
    set_property(GLOBAL PROPERTY EACP_DEMO_${demo}_X11 "${DEMO_X11}")

    eacp_gallery_for_flags(gallery "${flags}")

    if (NOT gallery AND NOT EACP_GALLERY_STANDALONE)
        message(FATAL_ERROR "eacp_add_demo(${demo}): no gallery takes a "
                "windowed NESTED_PUMP demo on the web")
    endif ()

    if (EACP_GALLERY_STANDALONE)
        set_property(GLOBAL PROPERTY EACP_DEMO_${demo}_TARGET ${demo})
        set(main "${CMAKE_CURRENT_BINARY_DIR}/${demo}-Demo/Main.cpp")
        eacp_write_demo_main("${main}" ${demo})

        set(identity "")

        foreach (key DESCRIPTION ICON DISPLAY_NAME BUNDLE_ID)
            if (DEMO_${key})
                list(APPEND identity ${key} "${DEMO_${key}}")
            endif ()
        endforeach ()

        foreach (key ORIENTATION PERMISSIONS)
            if (DEMO_${key})
                list(APPEND identity ${key} ${DEMO_${key}})
            endif ()
        endforeach ()

        eacp_add_app(${demo} ${DEMO_SOURCES} "${main}" ${flags} ${identity})
        target_link_libraries(${demo} PRIVATE eacp-gallery ${DEMO_LINKS})
        eacp_demo_app_settings(${demo} "${DEMO_CONSOLE}")

        if (DEMO_PLIST)
            eacp_add_plist_entries(${demo} ${DEMO_PLIST})
        endif ()

        if (DEMO_SHADERS)
            eacp_add_precompiled_shaders(${demo} SOURCES ${DEMO_SHADERS}
                    ${cpu_kernels})
        endif ()

        return()
    endif ()

    eacp_gallery_add_plist_entries(${gallery} ${demo} DEMO_PLIST)
    eacp_gallery_module_library(library ${gallery} "${DEMO_MODULE}")
    target_sources(${library} PRIVATE ${DEMO_SOURCES})
    target_link_libraries(${library} PUBLIC ${DEMO_LINKS})

    if (DEMO_SHADERS)
        eacp_gallery_add_shaders(${library} ${DEMO_SHADERS})
    endif ()

    if (DEMO_CPU_KERNELS)
        eacp_gallery_add_cpu_kernels(${library} ${DEMO_SHADERS})
    endif ()

    set_property(GLOBAL PROPERTY EACP_DEMO_${demo}_TARGET ${library})
    set_property(GLOBAL PROPERTY EACP_DEMO_${demo}_GALLERY ${gallery})
    set_property(GLOBAL APPEND PROPERTY EACP_GALLERY_${gallery}_DEMOS ${demo})

    # Read by the web gallery's list, which shows each demo as an entry.
    set_property(TARGET ${gallery} APPEND PROPERTY EACP_GALLERY_DEMOS ${demo})

    if (DEMO_WEB_THREADS AND EMSCRIPTEN)
        eacp_add_threaded_web_demo(${demo} "${flags}")
    endif ()
endfunction()

# A WEB_THREADS demo's THREADS twin on the web; reads eacp_add_demo's DEMO_
# variables.
function(eacp_add_threaded_web_demo demo flags)
    set(app ${demo}Threads)
    set(main "${CMAKE_CURRENT_BINARY_DIR}/${app}-Demo/Main.cpp")
    eacp_write_demo_main("${main}" ${demo})

    set(description "${DEMO_DESCRIPTION}")

    if (description)
        set(description DESCRIPTION "${description} With threads.")
    endif ()

    eacp_add_app(${app} ${DEMO_SOURCES} "${main}" THREADS ${flags} ${description})
    target_link_libraries(${app} PRIVATE eacp-gallery ${DEMO_LINKS})
    eacp_demo_app_settings(${app} "${DEMO_CONSOLE}")

    if (DEMO_SHADERS)
        eacp_add_precompiled_shaders(${app} SOURCES ${DEMO_SHADERS} ${cpu_kernels})
    endif ()

    set_property(GLOBAL PROPERTY EACP_DEMO_${demo}_WEB_THREADS_TARGET ${app})
endfunction()

# eacp_demo_target(<out_var> <demo>)
#
# The target <demo>'s sources are compiled in: its module's library, or its own
# app on Android and iOS. For what a demo adds beyond
# eacp_add_demo's arguments, such as res_embed_add.
function(eacp_demo_target out_var demo)
    get_property(target GLOBAL PROPERTY EACP_DEMO_${demo}_TARGET)

    if (NOT target)
        message(FATAL_ERROR "eacp_demo_target: no demo ${demo}")
    endif ()

    set(${out_var} ${target} PARENT_SCOPE)
endfunction()

# eacp_demo_launch(<target_var> <arguments_var> <demo>)
#
# The executable that runs <demo> and the arguments that pick it (--demo <demo>
# in a gallery, none on Android and iOS), for a test that runs the demo. Both empty when
# no such demo was added, as when its gating left it out.
function(eacp_demo_launch target_var arguments_var demo)
    get_property(target GLOBAL PROPERTY EACP_DEMO_${demo}_TARGET)
    get_property(gallery GLOBAL PROPERTY EACP_DEMO_${demo}_GALLERY)

    if (gallery)
        set(${target_var} ${gallery} PARENT_SCOPE)
        set(${arguments_var} --demo ${demo} PARENT_SCOPE)
    else ()
        set(${target_var} "${target}" PARENT_SCOPE)
        set(${arguments_var} "" PARENT_SCOPE)
    endif ()
endfunction()

# The C++ for one entry of a demo table.
function(eacp_demo_entry out_var demo)
    get_property(description GLOBAL PROPERTY EACP_DEMO_${demo}_DESCRIPTION)
    get_property(module GLOBAL PROPERTY EACP_DEMO_${demo}_MODULE)
    get_property(console GLOBAL PROPERTY EACP_DEMO_${demo}_CONSOLE)
    get_property(x11 GLOBAL PROPERTY EACP_DEMO_${demo}_X11)

    set(kind Window)

    if (console)
        set(kind Console)
    endif ()

    set(needs_x11 false)

    if (x11)
        set(needs_x11 true)
    endif ()

    string(CONCAT entry "eacp::Gallery::Demo {\"${demo}\",\n"
            "                         R\"eacp(${description})eacp\",\n"
            "                         \"${module}\",\n"
            "                         eacp::Gallery::DemoKind::${kind},\n"
            "                         ${demo}Demo::runDemo,\n"
            "                         ${needs_x11}}")
    set(${out_var} "${entry}" PARENT_SCOPE)
endfunction()

# A demo's own main(), for its app on Android and iOS.
function(eacp_write_demo_main file demo)
    eacp_demo_entry(entry ${demo})
    file(CONFIGURE OUTPUT "${file}" @ONLY CONTENT [==[
#include <Gallery/Demo.h>

namespace @demo@Demo
{
int runDemo(int argc, char** argv);
}

int main(int argc, char** argv)
{
    static constexpr auto demo = @entry@;

    return eacp::Gallery::runStandalone(demo, argc, argv);
}
]==])
endfunction()

# Run once Apps is done, when every module has added its demos: writes each
# gallery's main() and its demo table, the modules in the order Apps adds them
# and each module's demos in the order it adds them.
function(eacp_finish_galleries)
    get_property(galleries GLOBAL PROPERTY EACP_GALLERIES)

    foreach (gallery IN LISTS galleries)
        eacp_write_gallery_main(${gallery})
        eacp_apply_gallery_plist(${gallery})
    endforeach ()
endfunction()

function(eacp_write_gallery_main gallery)
    get_property(demos GLOBAL PROPERTY EACP_GALLERY_${gallery}_DEMOS)
    list(LENGTH demos count)

    set(declarations "")
    set(entries "")

    foreach (demo IN LISTS demos)
        eacp_demo_entry(entry ${demo})
        string(APPEND declarations
                "namespace ${demo}Demo\n{\nint runDemo(int argc, char** argv);\n}\n\n")
        string(APPEND entries "        ${entry},\n")
    endforeach ()

    set(launcher_include "")
    set(launcher "")

    if (gallery STREQUAL "Gallery" AND EACP_GALLERY_LAUNCHER)
        set(launcher_include "#include <Gallery/Launcher/Launcher.h>\n")
        set(launcher ", eacp::Gallery::runLauncher")
    endif ()

    get_target_property(binary_dir ${gallery} BINARY_DIR)
    set(main "${binary_dir}/${gallery}-Main/Main.cpp")
    file(CONFIGURE OUTPUT "${main}" @ONLY CONTENT [==[
#include <Gallery/Demo.h>
@launcher_include@
#include <array>

@declarations@int main(int argc, char** argv)
{
    static constexpr auto demos = std::array<eacp::Gallery::Demo, @count@> {
@entries@    };

    return eacp::Gallery::runGallery("@gallery@", demos, argc, argv@launcher@);
}
]==])

    target_sources(${gallery} PRIVATE "${main}")
endfunction()
