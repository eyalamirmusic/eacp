#pragma once

#include <eacp/Core/Core.h>

#include "Graphics/SharedDevices.h"
#include "Image/ClipboardImage.h"
#include "Image/ImageOps.h"
#include "Helpers/DisplayLink.h"
#include "Helpers/SystemAppearance.h"
#include "GlobalInput/GlobalMouseMonitor.h"
#include "HotKey/GlobalHotKey.h"
#include "Input/GameInput.h"
#include "Tray/TrayIcon.h"
#include "View/OptionalView.h"
#include "View/ViewList.h"
#include "Window/Display.h"
#include "Window/EmbeddedView.h"
#include "Window/ViewWindow.h"
#include "Window/Window.h"

// eacp-graphics defines this PUBLIC for every consumer, so a translation unit
// without it did not link the library, and an undefined macro would silently
// read as 0 and take the 2D tier away from a platform that has one.
#ifndef EACP_HAS_CONTEXT
#error "EACP_HAS_CONTEXT is undefined - link eacp-graphics"
#endif

// The platform's own 2D drawing tier. Absent on Linux, where the headers are
// left out rather than stubbed, so a caller that needs one fails to compile
// here instead of failing to link later.
#if EACP_HAS_CONTEXT
#include "Layers/LayerViews.h"
#include "Primitives/TextMetrics.h"
#include "Widgets/TextInput.h"
#include "Window/KeyGrab.h"
#include "Window/NativeChildSurface.h"
#endif
