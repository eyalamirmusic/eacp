#pragma once

#include <eacp/Core/Utils/Strings.h>
#include <eacp/GPU/Device/Device.h>

#include <string>
#include <string_view>

namespace eacp::Testing
{
inline bool isOnAdapter(std::string_view partOfLowerCaseName)
{
    auto name = Strings::toLower(GPU::Device::shared().name());
    return name.find(partOfLowerCaseName) != std::string::npos;
}

// Moves a quad's corners to the nearest 1/16 of a pixel, so what is drawn at another
// fraction lands up to 1/32 of a pixel off.
inline bool isOnSwiftShader()
{
    return isOnAdapter("swiftshader");
}

// Mesa's lavapipe. It blends 8-bit texels with 8-bit weights and rounds to 8 bits, and
// the mip level it finds from derivatives is up to 0.05 too low.
inline bool isOnLlvmpipe()
{
    return isOnAdapter("llvmpipe");
}

// Direct3D's software renderer. It filters with weights in steps of 1/256, cut down
// along u where the width is a power of two and along v where both sides are, and
// rounded to the nearest elsewhere: a texture and its transpose can differ by a step.
// Even where they agree, the order of the axes moves a sample by up to 1/128 of a level.
inline bool isOnWarp()
{
    return isOnAdapter("basic render driver");
}
} // namespace eacp::Testing
