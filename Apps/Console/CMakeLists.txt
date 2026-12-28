# The console demos, in the example gallery under Console
# (Apps/Gallery/Gallery.cmake). Console stays the first demo of the first
# module: the launcher's --live self-test launches it, so it is quick and
# offline.

eacp_add_demo(Console CONSOLE
        SOURCES Console/Main.cpp
        LINKS eacp-core
        BUNDLE_ID com.eacp.consoleapp
        DISPLAY_NAME "Console App"
        DESCRIPTION "A Timer that logs four ticks and quits.")

eacp_add_demo(ZipDemo CONSOLE
        SOURCES Zip/Main.cpp
        LINKS eacp-core
        DESCRIPTION "A zip archive built in memory, written, read back and unpacked.")

# The body blocks in OnlineResource::fetch, which waits in a nested pump.
eacp_add_demo(OnlineResourceDemo CONSOLE NESTED_PUMP
        SOURCES OnlineResource/Main.cpp
        LINKS eacp-network
        DESCRIPTION "Fetches one file once through OnlineResource, blocking in its body.")

# Runs until stopped unless given --seconds. The web reports no figures.
eacp_add_demo(MachineUsage CONSOLE
        SOURCES MachineUsage/Main.cpp
        LINKS eacp-core
        DISPLAY_NAME "Machine Usage"
        DESCRIPTION "This process's and the machine's CPU and memory, once a second.")
