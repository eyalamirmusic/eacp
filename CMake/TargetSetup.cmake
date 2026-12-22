include(AppleSetup)

# Published at include time rather than from eacp_default_setup(), which only
# runs when eacp is the top-level project: a project that fetches eacp gets
# the same bundle templates its own apps do.
set(EACP_MACOS_PLIST "${CMAKE_CURRENT_LIST_DIR}/macOSBundleInfo.plist.in"
        CACHE INTERNAL "eacp macOS bundle Info.plist template")
set(EACP_IOS_PLIST "${CMAKE_CURRENT_LIST_DIR}/iOSBundleInfo.plist.in"
        CACHE INTERNAL "eacp iOS bundle Info.plist template")

# Include-time too: eacp's libraries take INTERPROCEDURAL_OPTIMIZATION_RELEASE,
# which under Clang makes their archives bitcode that GNU ld reads only on a -flto
# link. Fat objects let a plain executable link them (ELF only, so Linux).
# The LTO mode stays the client's: -ffat-lto-objects goes after whatever
# CMAKE_<LANG>_COMPILE_OPTIONS_IPO the including directory holds (full or thin),
# since a build that mixes the two breaks dynamic_cast across them (duplicate
# typeinfo). eacp_default_setup() picks full LTO when eacp is the top-level build.
if (LINUX AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    foreach (lang C CXX)
        if (NOT "-ffat-lto-objects" IN_LIST CMAKE_${lang}_COMPILE_OPTIONS_IPO)
            list(APPEND CMAKE_${lang}_COMPILE_OPTIONS_IPO -ffat-lto-objects)
        endif ()
    endforeach ()
endif ()

# GCC exempts the main file's own types from -Wsubobject-linkage, and in a unity
# batch every source is an include, so each anonymous-namespace member warns.
# Directory-scoped because the test executables never pass through
# set_default_warnings_level.
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(
            "$<$<AND:$<COMPILE_LANGUAGE:CXX>,$<BOOL:$<TARGET_PROPERTY:UNITY_BUILD>>>:-Wno-subobject-linkage>")
endif ()

function(eacp_bundle_plist_template out_var)
    if (IOS)
        set(${out_var} "${EACP_IOS_PLIST}" PARENT_SCOPE)
    else ()
        set(${out_var} "${EACP_MACOS_PLIST}" PARENT_SCOPE)
    endif ()
endfunction()

if (ANDROID)
    include("${CMAKE_CURRENT_LIST_DIR}/Android.cmake")
endif ()

# eacp_add_app(<target> <sources>... [BUNDLE_ID <id>] [DISPLAY_NAME <name>]
#              [VERSION <x.y.z>] [VERSION_CODE <n>] [ICON <png>]
#              [ORIENTATION <orientation>...]
#              [IPAD_ORIENTATION <orientation>...]
#              [DEVICE_FAMILY iphone|ipad...] [PERMISSIONS <name>...])
#
# One app with one identity everywhere: com.eacp.<target>, named <target>, at the
# project's version, build 1, unless told otherwise. An executable whose bundle
# properties and at-rest icon these set, or on Android the shared library
# NativeActivity loads, with a module in the Android Studio project
# (eacp_add_android_app, which reads the rest).
#
# ORIENTATION limits a phone app to the orientations named, on iOS
# (UISupportedInterfaceOrientations) and Android (screenOrientation): portrait,
# portrait-upside-down, landscape (either way up) or all four. Unset, the device
# rotates it. "portrait landscape" is every orientation but upside down.
# IPAD_ORIENTATION is the same for an iPad (UISupportedInterfaceOrientations~ipad),
# which otherwise takes ORIENTATION's; an iPad app that allows multitasking
# must list all four. DEVICE_FAMILY is the iOS devices the app runs on as its
# own (UIDeviceFamily, and Xcode's TARGETED_DEVICE_FAMILY); unset, iPhone
# only, which an iPad runs in a phone-sized window.
#
# PERMISSIONS are Android's, CAMERA being android.permission.CAMERA and a name
# with a dot taken as it is, and land in the manifest beside INTERNET; the
# dangerous ones still have to be asked for at run time.
#
# DESCRIPTION is one line saying what the app shows, kept as the target's
# EACP_APP_DESCRIPTION property; the web page and gallery are what read it. On the web
# the app is also an eacp_web_executable, given NESTED_PUMP, CONSOLE, THREADS
# and COMPANION, which only that branch reads (CMake/Web.cmake).
function(eacp_add_app target)
    cmake_parse_arguments(APP "NESTED_PUMP;CONSOLE;THREADS"
            "BUNDLE_ID;DISPLAY_NAME;VERSION;VERSION_CODE;ICON;DESCRIPTION;COMPANION"
            "PERMISSIONS;ORIENTATION;IPAD_ORIENTATION;DEVICE_FAMILY" ${ARGN})

    eacp_interface_orientations(orientations
            "eacp_add_app(${target}): ORIENTATION" ${APP_ORIENTATION})
    eacp_interface_orientations(ipad_orientations
            "eacp_add_app(${target}): IPAD_ORIENTATION" ${APP_IPAD_ORIENTATION})
    eacp_device_families(families
            "eacp_add_app(${target}): DEVICE_FAMILY" ${APP_DEVICE_FAMILY})

    string(TOLOWER "com.eacp.${target}" default_BUNDLE_ID)
    set(default_DISPLAY_NAME "${target}")
    set(default_VERSION "${PROJECT_VERSION}")
    set(default_VERSION_CODE 1)

    foreach (key BUNDLE_ID DISPLAY_NAME VERSION VERSION_CODE)
        if (NOT APP_${key})
            set(APP_${key} "${default_${key}}")
        endif ()
    endforeach ()

    if (NOT APP_VERSION)
        set(APP_VERSION 0.0.0)
    endif ()

    if (ANDROID)
        add_library(${target} SHARED ${APP_UNPARSED_ARGUMENTS})
    else ()
        add_executable(${target} ${APP_UNPARSED_ARGUMENTS})
    endif ()

    set_target_properties(${target} PROPERTIES
            MACOSX_BUNDLE_BUNDLE_NAME "${APP_DISPLAY_NAME}"
            MACOSX_BUNDLE_GUI_IDENTIFIER "${APP_BUNDLE_ID}"
            XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${APP_BUNDLE_ID}"
            XCODE_ATTRIBUTE_MARKETING_VERSION "${APP_VERSION}"
            XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION "${APP_VERSION_CODE}"
            EACP_APP_VERSION "${APP_VERSION}"
            EACP_APP_VERSION_CODE "${APP_VERSION_CODE}"
            EACP_APP_DESCRIPTION "${APP_DESCRIPTION}")

    if (EMSCRIPTEN)
        set(web_arguments "")

        foreach (flag NESTED_PUMP CONSOLE THREADS)
            if (APP_${flag})
                list(APPEND web_arguments ${flag})
            endif ()
        endforeach ()

        if (APP_COMPANION)
            list(APPEND web_arguments COMPANION "${APP_COMPANION}")
        endif ()

        eacp_web_executable(${target} ${web_arguments})
    endif ()

    if (ANDROID)
        eacp_add_android_app(${target})
    elseif (APP_ICON)
        eacp_set_app_icon(${target} IMAGE "${APP_ICON}")
    endif ()

    if (NOT IOS)
        return()
    endif ()

    if (orientations)
        eacp_add_plist_entries(${target}
                UISupportedInterfaceOrientations ARRAY "${orientations}")
    endif ()

    if (ipad_orientations)
        eacp_add_plist_entries(${target}
                UISupportedInterfaceOrientations~ipad ARRAY "${ipad_orientations}")
    endif ()

    if (families)
        eacp_add_plist_entries(${target} UIDeviceFamily ARRAY INTEGER "${families}")
        string(REPLACE ";" "," targeted "${families}")
        set_target_properties(${target} PROPERTIES
                XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "${targeted}")
    endif ()
endfunction()

# The UIInterfaceOrientation names of eacp_add_app's ORIENTATION words, in
# UIKit's order and each once, into <out_var>; a word that is not one is an
# error headed <caller>.
function(eacp_interface_orientations out_var caller)
    set(portrait UIInterfaceOrientationPortrait)
    set(portrait-upside-down UIInterfaceOrientationPortraitUpsideDown)
    set(landscape UIInterfaceOrientationLandscapeLeft
            UIInterfaceOrientationLandscapeRight)
    set(named "")

    foreach (word IN LISTS ARGN)
        if (word STREQUAL "all")
            list(APPEND named ${portrait} ${portrait-upside-down} ${landscape})
        elseif (word MATCHES "^(portrait|portrait-upside-down|landscape)$")
            list(APPEND named ${${word}})
        else ()
            message(FATAL_ERROR "${caller} is portrait, portrait-upside-down, "
                    "landscape or all, not '${word}'")
        endif ()
    endforeach ()

    set(orientations "")

    foreach (name ${portrait} ${portrait-upside-down} ${landscape})
        if (name IN_LIST named)
            list(APPEND orientations ${name})
        endif ()
    endforeach ()

    set(${out_var} "${orientations}" PARENT_SCOPE)
endfunction()

# The UIDeviceFamily numbers of eacp_add_app's DEVICE_FAMILY words (iphone 1,
# ipad 2), each once, into <out_var>; another word is an error headed <caller>.
function(eacp_device_families out_var caller)
    set(families "")

    foreach (word IN LISTS ARGN)
        if (word STREQUAL "iphone")
            list(APPEND families 1)
        elseif (word STREQUAL "ipad")
            list(APPEND families 2)
        else ()
            message(FATAL_ERROR "${caller} is iphone or ipad, not '${word}'")
        endif ()
    endforeach ()

    list(REMOVE_DUPLICATES families)
    list(SORT families)
    set(${out_var} "${families}" PARENT_SCOPE)
endfunction()

function(set_default_warnings_level target)
    if (MSVC)
        target_compile_options(${target} PRIVATE /W4)
    elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif ()

    # A 64-bit count assigned into an int is silent under -Wall -Wextra, and it
    # is exactly the bug the GPU buffer API's byte counts were widened to stop,
    # so the one warning that catches it is on wherever it exists. Clang only:
    # GCC has no equivalent short of -Wconversion, which is a far larger and
    # much noisier set, and MSVC already reports it as C4244 under /W4. A
    # narrowing that is genuinely intended is written as a cast with a comment.
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT MSVC)
        target_compile_options(${target} PRIVATE -Wshorten-64-to-32)
    endif ()
endfunction()

# For a vendored dependency, whose warnings are not ours to fix and whose noise is
# how eacp's own warnings get missed. The flag is appended after the dependency
# set its own, so it wins. Targets with no compile line of their own are skipped.
function(silence_target_warnings target)
    get_target_property(type ${target} TYPE)

    if (type STREQUAL "INTERFACE_LIBRARY" OR type STREQUAL "UTILITY")
        return()
    endif ()

    if (MSVC)
        target_compile_options(${target} PRIVATE /w)
    elseif (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(${target} PRIVATE -w)
    endif ()
endfunction()

# The bundle plist is eacp's template unless the target already has one, so
# an app's own plist, or eacp_add_plist_entries, may come before or after.
function(set_default_target_setting target)
    set_default_warnings_level(${target})
    set_target_properties(${target} PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)

    if (APPLE)
        get_target_property(plist ${target} MACOSX_BUNDLE_INFO_PLIST)

        if (NOT plist)
            eacp_bundle_plist_template(template)
            set_target_properties(${target} PROPERTIES
                    MACOSX_BUNDLE_INFO_PLIST "${template}")
        endif ()
    endif ()
endfunction()

function(eacp_plist_string value out_var)
    string(REPLACE "&" "&amp;" value "${value}")
    string(REPLACE "<" "&lt;" value "${value}")
    string(REPLACE ">" "&gt;" value "${value}")
    set(${out_var} "<string>${value}</string>" PARENT_SCOPE)
endfunction()

function(eacp_plist_array out_var)
    set(array "<array>\n")

    foreach (item IN LISTS ARGN)
        eacp_plist_string("${item}" element)
        string(APPEND array "\t\t${element}\n")
    endforeach ()

    set(${out_var} "${array}\t</array>" PARENT_SCOPE)
endfunction()

function(eacp_plist_integer_array out_var)
    set(array "<array>\n")

    foreach (item IN LISTS ARGN)
        string(APPEND array "\t\t<integer>${item}</integer>\n")
    endforeach ()

    set(${out_var} "${array}\t</array>" PARENT_SCOPE)
endfunction()

# eacp_plist_element(<value> <out_var> [ARRAY] [INTEGER])
#
# Without either: TRUE and FALSE are booleans, a list of more than one item an
# array of strings, anything else a string. ARRAY makes it an array whatever
# the count, and INTEGER makes the item or items integers.
function(eacp_plist_element value out_var)
    cmake_parse_arguments(ARG "ARRAY;INTEGER" "" "" ${ARGN})
    list(LENGTH value count)

    if (ARG_INTEGER AND (ARG_ARRAY OR count GREATER 1))
        eacp_plist_integer_array(element ${value})
    elseif (ARG_INTEGER)
        set(element "<integer>${value}</integer>")
    elseif (ARG_ARRAY OR count GREATER 1)
        eacp_plist_array(element ${value})
    elseif (value STREQUAL "TRUE")
        set(element "<true/>")
    elseif (value STREQUAL "FALSE")
        set(element "<false/>")
    else ()
        eacp_plist_string("${value}" element)
    endif ()

    set(${out_var} "${element}" PARENT_SCOPE)
endfunction()

# eacp_plist_parse_entries(<prefix> <caller> <list_var>)
#
# Reads eacp_add_plist_entries' entries, <key> [ARRAY] [INTEGER] <value>
# repeated, from the list <list_var> names, into <prefix>_COUNT, and for each
# n below it <prefix>_KEY_<n> and <prefix>_XML_<n>, the value's element, in
# the calling scope. A malformed entry is an error headed <caller>. The list
# goes by name because an empty value (ARRAY "") would not survive being
# passed as arguments.
function(eacp_plist_parse_entries prefix caller list_var)
    set(words "${${list_var}}")
    list(LENGTH words count)

    if (count EQUAL 0)
        message(FATAL_ERROR "${caller}: expects key value pairs")
    endif ()

    set(i 0)
    set(n 0)

    while (i LESS count)
        list(GET words ${i} key)
        math(EXPR i "${i} + 1")
        set(types "")

        while (i LESS count)
            list(GET words ${i} word)

            if (NOT word MATCHES "^(ARRAY|INTEGER)$" OR word IN_LIST types)
                break()
            endif ()

            list(APPEND types ${word})
            math(EXPR i "${i} + 1")
        endwhile ()

        if (NOT i LESS count)
            message(FATAL_ERROR "${caller}: ${key} has no value")
        endif ()

        list(GET words ${i} value)
        math(EXPR i "${i} + 1")

        if ("INTEGER" IN_LIST types)
            foreach (item IN LISTS value)
                if (NOT item MATCHES "^-?[0-9]+$")
                    message(FATAL_ERROR "${caller}: ${key} is INTEGER, and "
                            "'${item}' is not an integer")
                endif ()
            endforeach ()
        endif ()

        eacp_plist_element("${value}" element ${types})
        set(${prefix}_KEY_${n} "${key}" PARENT_SCOPE)
        set(${prefix}_XML_${n} "${element}" PARENT_SCOPE)
        math(EXPR n "${n} + 1")
    endwhile ()

    set(${prefix}_COUNT ${n} PARENT_SCOPE)
endfunction()

# Adds keys to an app's Info.plist on top of eacp's template for the platform,
# so an app that needs a usage description or LSUIElement does not carry a
# copy of the whole file. Each entry is a key and a value, with ARRAY, INTEGER
# or both between them when the value needs them:
#
# - TRUE and FALSE become booleans, a list of more than one item an array of
#   strings, anything else a string.
# - ARRAY makes the value an array however many items it has, one or none
#   included (UIBackgroundModes ARRAY audio).
# - INTEGER makes the value an integer, or with a list or ARRAY an array of
#   integers (UIDeviceFamily INTEGER "1;2"); an item that is not a whole
#   number is an error.
#
# So a string value that is the word ARRAY or INTEGER cannot be given here.
# Calls accumulate, and may come before or after set_default_target_setting.
# A no-op off Apple.
#
#   eacp_add_plist_entries(MyApp
#           NSCameraUsageDescription "Shows the camera in a GPU view."
#           LSUIElement TRUE
#           UIBackgroundModes ARRAY audio
#           UIDeviceFamily ARRAY INTEGER "1;2")
function(eacp_add_plist_entries target)
    if (NOT APPLE)
        return()
    endif ()

    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "")
    eacp_plist_parse_entries(plist "eacp_add_plist_entries(${target})"
            ARG_UNPARSED_ARGUMENTS)
    eacp_plist_entries_xml(entries plist)
    eacp_append_plist_xml(${target} "${entries}")
endfunction()

# The <key>/value XML of the entries eacp_plist_parse_entries read into
# <prefix>, into <out_var>.
function(eacp_plist_entries_xml out_var prefix)
    set(entries "")

    if (${prefix}_COUNT GREATER 0)
        math(EXPR last "${${prefix}_COUNT} - 1")

        foreach (n RANGE ${last})
            string(APPEND entries
                    "\t<key>${${prefix}_KEY_${n}}</key>\n\t${${prefix}_XML_${n}}\n")
        endforeach ()
    endif ()

    set(${out_var} "${entries}" PARENT_SCOPE)
endfunction()

# Appends raw <key>/value XML to the target's plist entries and rewrites its
# Info.plist template: what eacp_add_plist_entries and eacp_add_app's
# ORIENTATION, IPAD_ORIENTATION and DEVICE_FAMILY add go through it, and an
# app may call it for a value they cannot express (a dictionary, a date).
function(eacp_append_plist_xml target xml)
    get_target_property(entries ${target} EACP_PLIST_ENTRIES)

    if (NOT entries)
        set(entries "")
    endif ()

    string(APPEND entries "${xml}")
    set_target_properties(${target} PROPERTIES EACP_PLIST_ENTRIES "${entries}")

    eacp_bundle_plist_template(template)
    file(READ "${template}" plist)
    string(REPLACE "</dict>\n</plist>" "${entries}</dict>\n</plist>" plist
            "${plist}")

    set(generated "${CMAKE_CURRENT_BINARY_DIR}/${target}-Info.plist.in")
    file(WRITE "${generated}" "${plist}")
    set_target_properties(${target} PROPERTIES
            MACOSX_BUNDLE_INFO_PLIST "${generated}")
endfunction()

function(eacp_enable_unity_build target)
    if (EACP_UNITY_BUILD)
        set_target_properties(${target} PROPERTIES
                UNITY_BUILD ON
                CXX_SCAN_FOR_MODULES OFF)
    endif ()
endfunction()

# Force a target to compile at the platform's maximum *speed* optimization in
# EVERY configuration -- including Debug -- without enabling fast-math: IEEE FP
# semantics and bit-exact results are preserved (no multiply-add contraction).
# Intended for hot numeric / SIMD kernels that are pointless at -O0 / -Od. Debug
# info (-g / /Zi) is left untouched, so the target stays debuggable, just fast.
#
# Removing cl's Debug-only /RTC1 and /Od edits the *directory-scoped* Debug flags
# (hence PARENT_SCOPE), so keep each force-optimized target in its own
# subdirectory -- the usual case. The rest of the project keeps the defaults.
# Under MSVC the target is not scanned for C++ modules, so it cannot use them.
function(eacp_force_optimization target)
    # The flags below are not the ones the shared PCH image was created under,
    # and MSVC rejects a mismatch outright.
    eacp_skip_pch(${target})

    if (MSVC)
        # The cl/clang-cl Debug defaults fight optimization: /RTC1 is a hard
        # error under any /O level (D8016) and /Od warns when overridden by /O2
        # (D9025). Strip both before forcing the level below.
        # Both languages: the vendored libraries (ThirdParty/miniz, which is C,
        # and ThirdParty/fmt) are forced the same way, and cl's C Debug
        # defaults carry the same two flags.
        foreach (lang C CXX)
            string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_${lang}_FLAGS_DEBUG
                    "${CMAKE_${lang}_FLAGS_DEBUG}")
            string(REGEX REPLACE "/Od" "" CMAKE_${lang}_FLAGS_DEBUG
                    "${CMAKE_${lang}_FLAGS_DEBUG}")
            set(CMAKE_${lang}_FLAGS_DEBUG "${CMAKE_${lang}_FLAGS_DEBUG}"
                    PARENT_SCOPE)
        endforeach ()

        # A scanned target gets its own `import std` BMI target (CMake 4.5),
        # built under the target's options, so /O2 below, but under the
        # directory flags and MSVC_RUNTIME_CHECKS of wherever CMake first made
        # the std module, so /RTC1 too: D8016 in Debug. eacp's force-optimized
        # targets import no modules, so they skip the scan; a project's own
        # targets keep theirs.
        set_target_properties(${target} PROPERTIES CXX_SCAN_FOR_MODULES OFF)

        # clang-cl reports CXX_COMPILER_ID==Clang but parses the MSVC-style
        # driver, so its GCC-style flags must tunnel through /clang: or they are
        # silently dropped -- and a dropped -ffp-contract=off lets clang-cl fuse
        # FMA, breaking bit-exactness. Real cl has no /O3 (tops out at /O2) and
        # never contracts FP by default (/fp:precise).
        if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            target_compile_options(${target} PRIVATE
                    /clang:-O3 /clang:-ffp-contract=off)
        else ()
            target_compile_options(${target} PRIVATE /O2)
        endif ()
    else ()
        target_compile_options(${target} PRIVATE -O3 -ffp-contract=off)
    endif ()
endfunction()

# Stamps an app's name, company and the enclosing project's version into the
# binary two ways: the native metadata the OS reads (macOS bundle plist keys /
# a Windows VERSIONINFO resource), and an AppInfo.json embedded via ResEmbed
# that Platform::getAppName()/getCompanyName()/getAppVersion()/getAppId() read
# back at runtime. The id, in the JSON only, is MACOSX_BUNDLE_GUI_IDENTIFIER
# (eacp_add_app's BUNDLE_ID), else empty. The name comes from
# MACOSX_BUNDLE_BUNDLE_NAME (apps set it before calling us) or the target name;
# the company from the target's EACP_COMPANY_NAME property, else the
# EACP_COMPANY_NAME variable, else empty; the version from eacp_add_app's
# VERSION, else ${PROJECT_VERSION}, else 0.0.0, and the build from its
# VERSION_CODE, else the version. Name and company are what
# FilePath::appSupportDirectory() puts the app's own folder under.
function(eacp_embed_app_info target)
    get_target_property(app_name ${target} MACOSX_BUNDLE_BUNDLE_NAME)
    if (NOT app_name)
        set(app_name "${target}")
    endif ()

    get_target_property(company_name ${target} EACP_COMPANY_NAME)
    if (NOT company_name)
        set(company_name "${EACP_COMPANY_NAME}")
    endif ()

    get_target_property(app_id ${target} MACOSX_BUNDLE_GUI_IDENTIFIER)
    if (NOT app_id)
        set(app_id "")
    endif ()

    get_target_property(app_version ${target} EACP_APP_VERSION)
    if (NOT app_version)
        set(app_version "${PROJECT_VERSION}")
    endif ()
    if (NOT app_version)
        set(app_version "0.0.0")
    endif ()

    get_target_property(build ${target} EACP_APP_VERSION_CODE)
    if (NOT build)
        set(build "${app_version}")
    endif ()

    if (APPLE)
        set_target_properties(${target} PROPERTIES
                MACOSX_BUNDLE_SHORT_VERSION_STRING "${app_version}"
                MACOSX_BUNDLE_BUNDLE_VERSION "${build}"
                MACOSX_BUNDLE_LONG_VERSION_STRING "${app_version}")
    elseif (WIN32)
        # VERSIONINFO's FILEVERSION/PRODUCTVERSION need four numeric fields; the
        # version may have fewer, so the missing ones are 0.
        string(REGEX MATCHALL "[0-9]+" fields "${app_version}")
        list(APPEND fields 0 0 0 0)
        list(SUBLIST fields 0 4 fields)
        list(JOIN fields "," numeric_version)

        # Resource ids are per-type, so id 1 here does not clash with the
        # id-1 ICON that eacp_set_app_icon emits.
        set(version_rc "${CMAKE_CURRENT_BINARY_DIR}/${target}-version.rc")
        file(CONFIGURE OUTPUT "${version_rc}" @ONLY CONTENT [==[
1 VERSIONINFO
FILEVERSION @numeric_version@
PRODUCTVERSION @numeric_version@
FILEOS 0x40004L
FILETYPE 0x1L
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "040904b0"
        BEGIN
            VALUE "ProductName", "@app_name@"
            VALUE "FileVersion", "@app_version@"
            VALUE "ProductVersion", "@app_version@"
        END
    END
    BLOCK "VarFileInfo"
    BEGIN
        VALUE "Translation", 0x409, 1200
    END
END
]==])
        target_sources(${target} PRIVATE "${version_rc}")
    endif ()

    # The ResEmbed runtime key is the file basename, so the file must be named
    # exactly AppInfo.json; a per-target subdir keeps sibling targets isolated.
    set(app_info_json "${CMAKE_CURRENT_BINARY_DIR}/${target}-AppInfo/AppInfo.json")
    file(CONFIGURE OUTPUT "${app_info_json}" @ONLY CONTENT [==[
{
    "name": "@app_name@",
    "company": "@company_name@",
    "version": "@app_version@",
    "id": "@app_id@"
}
]==])
    res_embed_add(${target}
            FILES     "${app_info_json}"
            NAMESPACE AppInfo
            CATEGORY  AppInfo)
endfunction()

# Mark an executable as a windowed GUI app so launching it never pops a console
# window on Windows — the cross-platform analogue of MACOSX_BUNDLE on Apple. It
# also stamps the app name and project version into the binary via
# eacp_embed_app_info. Call this on any eacp app that owns a window
# (graphics/tray/webview apps) rather than a console.
function(eacp_set_gui_subsystem target)
    set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE TRUE)
    # WIN32_EXECUTABLE selects /SUBSYSTEM:WINDOWS, whose default MSVC entry point
    # is WinMainCRTStartup (it expects WinMain). eacp apps use a standard
    # int main(), so redirect the entry to the console CRT startup — it still
    # parses argv and calls main(), just without a console attached.
    if (MSVC)
        target_link_options(${target} PRIVATE "/ENTRY:mainCRTStartup")
    endif ()

    eacp_embed_app_info(${target})
endfunction()

# Gives an app its at-rest icon — the one Finder, Explorer and a
# not-yet-running Dock/taskbar tile draw. Those are rendered by processes
# that never execute the binary, so a runtime WindowOptions::applicationIcon
# cannot supply them: macOS reads the bundle's .icns (named by
# CFBundleIconFile), Windows reads an ICON resource compiled into the .exe.
# Apps either point IMAGE at one source PNG/JPEG and let the build generate the
# right container for the platform being built, or supply the platform-native
# files directly:
#
#   eacp_set_app_icon(MyApp IMAGE "${CMAKE_CURRENT_SOURCE_DIR}/Icon.png")
#
#   eacp_set_app_icon(MyApp
#           ICNS "${CMAKE_CURRENT_SOURCE_DIR}/Icon.icns"
#           ICO  "${CMAKE_CURRENT_SOURCE_DIR}/Icon.ico")
#
# IMAGE runs eacp-icon-tool at build time to emit .icns on macOS / .ico on
# Windows, and wins over a prebuilt ICNS/ICO for that platform. Any argument
# may be omitted for a platform the app doesn't ship on. Explorer picks the
# ICON resource with the lowest ID for the at-rest icon, hence resource id 1 in
# the generated .rc.
function(eacp_set_app_icon target)
    cmake_parse_arguments(ARG "" "ICNS;ICO;IMAGE" "" ${ARGN})

    # A source image generates the current platform's container into the build
    # tree; feed it into the same wiring the prebuilt paths use below.
    if (ARG_IMAGE)
        get_filename_component(image "${ARG_IMAGE}" ABSOLUTE)

        if (APPLE AND NOT IOS)
            set(generated_icns "${CMAKE_CURRENT_BINARY_DIR}/${target}.icns")
            add_custom_command(
                    OUTPUT "${generated_icns}"
                    COMMAND eacp-icon-tool --format icns
                            --in "${image}" --out "${generated_icns}"
                    DEPENDS eacp-icon-tool "${image}"
                    VERBATIM)
            set(ARG_ICNS "${generated_icns}")
        elseif (WIN32)
            set(generated_ico "${CMAKE_CURRENT_BINARY_DIR}/${target}.ico")
            add_custom_command(
                    OUTPUT "${generated_ico}"
                    COMMAND eacp-icon-tool --format ico
                            --in "${image}" --out "${generated_ico}"
                    DEPENDS eacp-icon-tool "${image}"
                    VERBATIM)
            # The .rc references the .ico via OBJECT_DEPENDS rather than
            # compiling it, so list the generated file as a non-compiled source
            # to make CMake schedule its custom command.
            set_source_files_properties("${generated_ico}" PROPERTIES
                    GENERATED TRUE HEADER_FILE_ONLY TRUE)
            target_sources(${target} PRIVATE "${generated_ico}")
            set(ARG_ICO "${generated_ico}")
        endif ()
    endif ()

    if (APPLE AND NOT IOS AND ARG_ICNS)
        get_filename_component(icns "${ARG_ICNS}" ABSOLUTE)
        get_filename_component(icns_name "${icns}" NAME)

        target_sources(${target} PRIVATE "${icns}")
        set_source_files_properties("${icns}" PROPERTIES
                MACOSX_PACKAGE_LOCATION Resources)
        set_target_properties(${target} PROPERTIES
                MACOSX_BUNDLE_ICON_FILE "${icns_name}")
    endif ()

    if (WIN32 AND ARG_ICO)
        # get_filename_component normalises to forward slashes, which rc.exe
        # accepts and which don't act as escape characters in the .rc string.
        get_filename_component(ico "${ARG_ICO}" ABSOLUTE)
        set(rc_file "${CMAKE_CURRENT_BINARY_DIR}/${target}-icon.rc")

        file(CONFIGURE OUTPUT "${rc_file}" CONTENT "1 ICON \"${ico}\"\n")
        target_sources(${target} PRIVATE "${rc_file}")
        set_source_files_properties("${rc_file}" PROPERTIES
                OBJECT_DEPENDS "${ico}")
    endif ()
endfunction()

function(add_ide_sources target)
    file(GLOB_RECURSE ALL_HEADERS
            "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
    )

    if (ALL_HEADERS)
        target_sources(${target} PRIVATE ${ALL_HEADERS})
        set_source_files_properties(${ALL_HEADERS} PROPERTIES HEADER_FILE_ONLY TRUE)
    endif ()
endfunction()

function(eacp_default_setup)
    set(CMAKE_CXX_SCAN_FOR_MODULES OFF PARENT_SCOPE)
    add_compile_definitions(_LIBCPP_REMOVE_TRANSITIVE_INCLUDES)
    eacp_setup_apple()

    # Full LTO in Release when eacp is the top-level build, for every language;
    # -DCMAKE_CXX_COMPILE_OPTIONS_IPO=-flto=thin picks ThinLTO instead. Set in
    # the caller's scope (eacp's root, before it adds any target), and with the
    # fat objects the include-time block above adds under Linux Clang.
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        if (DEFINED CACHE{CMAKE_CXX_COMPILE_OPTIONS_IPO})
            set(ltoMode "$CACHE{CMAKE_CXX_COMPILE_OPTIONS_IPO}")
        else ()
            set(ltoMode -flto=full)
        endif ()

        if (LINUX AND NOT "-ffat-lto-objects" IN_LIST ltoMode)
            list(APPEND ltoMode -ffat-lto-objects)
        endif ()

        foreach (lang C CXX OBJC OBJCXX)
            set(CMAKE_${lang}_COMPILE_OPTIONS_IPO ${ltoMode} PARENT_SCOPE)
        endforeach ()

        # The Xcode generator ignores those options and sets LLVM_LTO from
        # CMake's internal _CMAKE_LTO_THIN, which Clang.cmake turns on.
        if (ltoMode MATCHES "thin")
            set(_CMAKE_LTO_THIN TRUE PARENT_SCOPE)
        else ()
            set(_CMAKE_LTO_THIN FALSE PARENT_SCOPE)
        endif ()
    endif ()
endfunction()
