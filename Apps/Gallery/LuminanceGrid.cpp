#include "LuminanceGrid.h"

#include <eacp/Core/Utils/Console.h>

#include <algorithm>
#include <string_view>

namespace eacp::Gallery
{
namespace
{
char rampCharacter(float level)
{
    constexpr auto ramp = std::string_view {" .:-=+*#%@"};
    constexpr auto last = (int) ramp.size() - 1;

    auto step = (int) (level * ((float) last + 0.999f));
    return ramp[(size_t) std::clamp(step, 0, last)];
}
} // namespace

Vector<std::string> luminanceGrid(int width,
                                  int height,
                                  const std::function<float(int, int)>& levelAt)
{
    auto rows = Vector<std::string> {};
    rows.reserve(height);

    for (auto y = 0; y < height; ++y)
    {
        auto row = std::string {};
        row.reserve((size_t) width);

        for (auto x = 0; x < width; ++x)
            row += rampCharacter(levelAt(x, y));

        rows.add(std::move(row));
    }

    return rows;
}

void printLuminanceGrid(int width,
                        int height,
                        const std::function<float(int, int)>& levelAt)
{
    for (const auto& row: luminanceGrid(width, height, levelAt))
        Console::print(row);
}
} // namespace eacp::Gallery
