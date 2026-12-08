#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <string_view>

// One demo of a gallery executable: what eacp_add_demo (Apps/Gallery/Gallery.cmake)
// lists, and what a demo source defines in place of main():
//
//   namespace TriangleDemo
//   {
//   struct TriangleView final : GPU::GPUView { ... };
//   }
//
//   EACP_DEMO(Triangle)
//   {
//       return Graphics::runWindowedApp<TriangleView>();
//   }
//
// The body is the old main()'s, argc and argv included, and its names resolve
// in the demo's own namespace, <Name>Demo, which keeps every demo of a gallery
// apart from the others in one executable.

namespace eacp::Gallery
{
using DemoMain = int (*)(int argc, char** argv);

struct Demo
{
    std::string_view name;
    std::string_view description;
    DemoMain run = nullptr;
};

// The gallery's main(): `--demo <name>` runs that demo with the arguments after
// it, `--list` prints the demos, and with neither the list is printed and the
// first demo runs.
int runGallery(std::string_view galleryName,
               Span<const Demo> demos,
               int argc,
               char** argv);

// The main() of a demo built as an executable of its own (EACP_STANDALONE_DEMOS).
int runStandalone(const Demo& demo, int argc, char** argv);
} // namespace eacp::Gallery

#define EACP_DEMO(Name)                                                          \
    namespace Name##Demo                                                         \
    {                                                                            \
    int runDemo(int argc, char** argv);                                          \
    }                                                                            \
    int Name##Demo::runDemo([[maybe_unused]] int argc,                           \
                            [[maybe_unused]] char** argv)
