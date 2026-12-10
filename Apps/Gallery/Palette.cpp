#include "Palette.h"

#include <array>

namespace eacp::Gallery
{
namespace
{
constexpr auto palette = std::to_array<Graphics::Color>({
    {0.95f, 0.36f, 0.42f},
    {0.36f, 0.72f, 0.98f},
    {0.52f, 0.86f, 0.46f},
    {0.98f, 0.76f, 0.30f},
    {0.74f, 0.52f, 0.98f},
    {0.30f, 0.88f, 0.82f},
    {0.98f, 0.56f, 0.24f},
    {0.94f, 0.50f, 0.82f},
});
} // namespace

Graphics::Color paletteColour(int index)
{
    constexpr auto count = (int) palette.size();
    return palette[(size_t) (((index % count) + count) % count)];
}
} // namespace eacp::Gallery
