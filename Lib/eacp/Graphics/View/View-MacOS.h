#pragma once

@class NSView;

namespace eacp::Graphics
{
// Whether `view` backs an eacp View; such views end the responder chain.
bool isFrameworkNativeView(NSView* view);
} // namespace eacp::Graphics
