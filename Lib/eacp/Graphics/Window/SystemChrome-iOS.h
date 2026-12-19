#pragma once

#include "SystemChrome.h"

#import <UIKit/UIKit.h>

#include <optional>

namespace eacp::Graphics
{
inline UIInterfaceOrientationMask
    uiOrientationMaskFrom(InterfaceOrientations orientations)
{
    auto mask = UIInterfaceOrientationMask {0};

    if (orientations.contains(InterfaceOrientation::Portrait))
        mask |= UIInterfaceOrientationMaskPortrait;

    if (orientations.contains(InterfaceOrientation::PortraitUpsideDown))
        mask |= UIInterfaceOrientationMaskPortraitUpsideDown;

    if (orientations.contains(InterfaceOrientation::LandscapeLeft))
        mask |= UIInterfaceOrientationMaskLandscapeLeft;

    if (orientations.contains(InterfaceOrientation::LandscapeRight))
        mask |= UIInterfaceOrientationMaskLandscapeRight;

    return mask;
}

inline std::optional<InterfaceOrientation>
    interfaceOrientationFrom(UIInterfaceOrientation orientation)
{
    switch (orientation)
    {
        case UIInterfaceOrientationPortrait:
            return InterfaceOrientation::Portrait;
        case UIInterfaceOrientationPortraitUpsideDown:
            return InterfaceOrientation::PortraitUpsideDown;
        case UIInterfaceOrientationLandscapeLeft:
            return InterfaceOrientation::LandscapeLeft;
        case UIInterfaceOrientationLandscapeRight:
            return InterfaceOrientation::LandscapeRight;
        case UIInterfaceOrientationUnknown:
            return {};
    }

    return {};
}

inline std::optional<InterfaceOrientation>
    interfaceOrientationNamed(NSString* plistName)
{
    if ([plistName isEqualToString:@"UIInterfaceOrientationPortrait"])
        return InterfaceOrientation::Portrait;

    if ([plistName isEqualToString:@"UIInterfaceOrientationPortraitUpsideDown"])
        return InterfaceOrientation::PortraitUpsideDown;

    if ([plistName isEqualToString:@"UIInterfaceOrientationLandscapeLeft"])
        return InterfaceOrientation::LandscapeLeft;

    if ([plistName isEqualToString:@"UIInterfaceOrientationLandscapeRight"])
        return InterfaceOrientation::LandscapeRight;

    return {};
}

// All orientations when the plist declares none.
inline InterfaceOrientations orientationsDeclaredIn(NSDictionary* infoPlist,
                                                    bool isPad)
{
    NSArray* names = nil;

    if (isPad)
        names = infoPlist[@"UISupportedInterfaceOrientations~ipad"];

    if (![names isKindOfClass:[NSArray class]])
        names = infoPlist[@"UISupportedInterfaceOrientations"];

    if (![names isKindOfClass:[NSArray class]])
        return InterfaceOrientations::all();

    auto declared = InterfaceOrientations {};

    for (id name in names)
    {
        if (![name isKindOfClass:[NSString class]])
            continue;

        if (auto orientation = interfaceOrientationNamed((NSString*) name))
            declared = declared.with(*orientation);
    }

    return declared.isEmpty() ? InterfaceOrientations::all() : declared;
}

inline UIRectEdge uiRectEdgeFrom(ScreenEdges edges)
{
    auto result = UIRectEdge {UIRectEdgeNone};

    if (edges.top)
        result |= UIRectEdgeTop;

    if (edges.left)
        result |= UIRectEdgeLeft;

    if (edges.bottom)
        result |= UIRectEdgeBottom;

    if (edges.right)
        result |= UIRectEdgeRight;

    return result;
}
} // namespace eacp::Graphics
