set(CMAKE_FOLDER Examples/ML)

# The spike stays an executable of its own: its macOS 14.4 deployment target
# and ARC flags would otherwise apply to the whole gallery.
add_subdirectory(Spike)

eacp_add_demo(MLProjection CONSOLE
        SOURCES Projection/Main.cpp
        LINKS eacp-ml
        DESCRIPTION "A projection and softmax built with ML::Graph, timed on Core ML.")
