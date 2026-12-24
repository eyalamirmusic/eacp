eacp_add_app(CallerOwnedLoop CONSOLE Main.cpp
        DESCRIPTION "A GPU view rendered from a loop in main(), with its frame times.")
target_link_libraries(CallerOwnedLoop PRIVATE eacp-gpu)
set_default_target_setting(CallerOwnedLoop)
