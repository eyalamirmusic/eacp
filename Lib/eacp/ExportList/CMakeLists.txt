add_library(eacp-export-list STATIC
        Archive.cpp
        Coff.cpp
        ExportList.cpp
        Undecorate-Windows.cpp)

target_link_libraries(eacp-export-list PUBLIC eacp-core)
target_link_libraries(eacp-export-list PRIVATE dbghelp)
set_default_warnings_level(eacp-export-list)

eacp_force_optimization(eacp-export-list)
add_ide_sources(eacp-export-list)

add_executable(eacp-export-list-tool Main.cpp)
target_link_libraries(eacp-export-list-tool PRIVATE eacp-export-list)
set_default_warnings_level(eacp-export-list-tool)
eacp_force_optimization(eacp-export-list-tool)
