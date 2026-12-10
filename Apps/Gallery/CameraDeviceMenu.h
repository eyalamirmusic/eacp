#pragma once

#include <eacp/Camera/Camera.h>
#include <eacp/Graphics/Menu/Menu.h>

// Header-only, so eacp-gallery itself links no camera: only the demos that
// include it, which link eacp-camera already.

namespace eacp::Gallery
{
using SelectCameraDevice = std::function<void(std::optional<std::string>)>;

// The Camera menu: "System Default" (nullopt), then every device the system
// reports, each checkable, the mark following selectedDeviceId live with no
// rebuild on a switch. select is handed the id picked.
inline Graphics::Menu
    cameraDeviceMenu(const std::optional<std::string>& selectedDeviceId,
                     SelectCameraDevice select)
{
    auto menu = Graphics::Menu {"Camera"};

    menu.add(Graphics::MenuItem::withCheckableAction(
        "System Default",
        [select] { select({}); },
        [&selectedDeviceId] { return !selectedDeviceId.has_value(); }));

    menu.addSeparator();

    for (const auto& device: Cameras::Camera::devices())
        menu.add(Graphics::MenuItem::withCheckableAction(
            device.name,
            [select, id = device.id] { select(id); },
            [&selectedDeviceId, id = device.id] { return selectedDeviceId == id; }));

    return menu;
}
} // namespace eacp::Gallery
