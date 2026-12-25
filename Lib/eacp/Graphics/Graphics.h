#pragma once

#include <eacp/Core/Core.h>

#include "Graphics/SharedDevices.h"
#include "Image/ClipboardImage.h"
#include "Image/ImageOps.h"
#include "Helpers/DisplayLink.h"
#include "Helpers/SystemAppearance.h"
#include "Helpers/SystemTextSize.h"
#include "HotKey/GlobalHotKey.h"
#include "Input/GameInput.h"
#include "Tray/TrayIcon.h"
#include "View/OptionalView.h"
#include "View/ViewList.h"
#include "Window/Display.h"
#include "Window/EmbeddedView.h"
#include "Window/ViewWindow.h"
#include "Window/Window.h"

#ifndef EACP_HAS_CONTEXT
#error "EACP_HAS_CONTEXT is undefined - link eacp-graphics"
#endif

#if EACP_HAS_CONTEXT
#include "Layers/LayerViews.h"
#include "Primitives/TextMetrics.h"
#include "Widgets/TextInput.h"
#include "Window/KeyGrab.h"
#include "Window/NativeChildSurface.h"
#endif
