#include "SystemChrome.h"

namespace eacp::Graphics
{
namespace
{
std::uint8_t interfaceOrientationBit(InterfaceOrientation orientation)
{
    return (std::uint8_t) (1u << (unsigned) orientation);
}
} // namespace

InterfaceOrientations::InterfaceOrientations(
    std::initializer_list<InterfaceOrientation> list)
{
    for (auto orientation: list)
        bits |= interfaceOrientationBit(orientation);
}

InterfaceOrientations InterfaceOrientations::all()
{
    return {InterfaceOrientation::Portrait,
            InterfaceOrientation::PortraitUpsideDown,
            InterfaceOrientation::LandscapeLeft,
            InterfaceOrientation::LandscapeRight};
}

InterfaceOrientations InterfaceOrientations::allButUpsideDown()
{
    return {InterfaceOrientation::Portrait,
            InterfaceOrientation::LandscapeLeft,
            InterfaceOrientation::LandscapeRight};
}

InterfaceOrientations InterfaceOrientations::portrait()
{
    return {InterfaceOrientation::Portrait};
}

InterfaceOrientations InterfaceOrientations::landscape()
{
    return {InterfaceOrientation::LandscapeLeft,
            InterfaceOrientation::LandscapeRight};
}

bool InterfaceOrientations::contains(InterfaceOrientation orientation) const
{
    return (bits & interfaceOrientationBit(orientation)) != 0;
}

bool InterfaceOrientations::isEmpty() const
{
    return bits == 0;
}

InterfaceOrientations
    InterfaceOrientations::with(InterfaceOrientation orientation) const
{
    auto result = *this;
    result.bits |= interfaceOrientationBit(orientation);
    return result;
}

InterfaceOrientations
    InterfaceOrientations::intersection(InterfaceOrientations other) const
{
    auto result = InterfaceOrientations {};
    result.bits = bits & other.bits;
    return result;
}

InterfaceOrientations
    InterfaceOrientations::within(InterfaceOrientations allowedByApp) const
{
    auto overlap = intersection(allowedByApp);
    return overlap.isEmpty() ? allowedByApp : overlap;
}

bool InterfaceOrientations::operator==(const InterfaceOrientations& other) const
{
    return bits == other.bits;
}

ScreenEdges ScreenEdges::all()
{
    return {true, true, true, true};
}

bool ScreenEdges::any() const
{
    return top || left || bottom || right;
}

bool ScreenEdges::operator==(const ScreenEdges& other) const
{
    return top == other.top && left == other.left && bottom == other.bottom
           && right == other.right;
}
} // namespace eacp::Graphics
