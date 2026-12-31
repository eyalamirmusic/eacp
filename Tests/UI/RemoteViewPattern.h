#pragma once

#include <eacp/UI/Common.h>

// What RemoteViewHarness draws and RemoteViewTests looks for.
namespace RemoteViewPattern
{
constexpr auto smallSide = 40.f;
constexpr auto largeSide = 60.f;
constexpr auto cornerSide = 10.f;

inline const auto initial = eacp::Graphics::Color {1.f, 0.f, 0.f, 1.f};
inline const auto changed = eacp::Graphics::Color {0.f, 1.f, 0.f, 1.f};
inline const auto corner = eacp::Graphics::Color {0.f, 0.f, 1.f, 1.f};

// The input mode's components, in a view of smallSide.
inline const auto button = eacp::Graphics::Rect {0.f, 0.f, 20.f, 40.f};
inline const auto firstField = eacp::Graphics::Rect {20.f, 0.f, 20.f, 20.f};
inline const auto secondField = eacp::Graphics::Rect {20.f, 20.f, 20.f, 20.f};

inline eacp::Graphics::Rect cornerOf(const eacp::Graphics::Rect& bounds)
{
    return {bounds.w - cornerSide, bounds.h - cornerSide, cornerSide, cornerSide};
}
} // namespace RemoteViewPattern
