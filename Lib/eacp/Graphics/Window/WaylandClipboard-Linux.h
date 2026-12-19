#pragma once

#include "LinuxWindowSystem-Linux.h"
#include "WaylandDisplay-Linux.h"

#include <memory>

// The Clipboard::Backend over wl_data_device. Owned by WaylandDisplay. A paste
// blocks the main thread while the connection is pumped.

namespace eacp::Graphics
{
struct WaylandDataOffer;

class WaylandClipboard
{
public:
    explicit WaylandClipboard(WaylandDisplay& displayToUse);
    ~WaylandClipboard();

    WaylandClipboard(const WaylandClipboard&) = delete;
    WaylandClipboard& operator=(const WaylandClipboard&) = delete;

    bool copyText(std::string_view text);
    bool copyFiles(const Vector<std::string>& paths);
    std::string getText();
    bool hasText();
    Vector<std::string> getFiles();
    bool hasFiles();

private:
    friend struct WaylandClipboardDispatch;

    bool ensureDevice();

    // Null when the selection offers none of `mimes`, or there is none.
    const std::string* pickMime(const Vector<std::string>& mimes) const;

    bool offerSelection(std::string data, const Vector<std::string>& mimes);
    std::string receiveSelection(const Vector<std::string>& mimes);

    void selectionChanged(wl_data_offer* offer);
    void offerCreated(wl_data_offer* offer);
    void offerRefused(wl_data_offer* offer);
    void sendSelection(int fd);
    void sourceCancelled(wl_data_source* cancelled);

    void destroySource();
    void destroyOffers();

    WaylandDisplay& display;

    wl_data_device* device = nullptr;

    Vector<std::unique_ptr<WaylandDataOffer>> pendingOffers;
    std::unique_ptr<WaylandDataOffer> selection;

    wl_data_source* source = nullptr;

    std::shared_ptr<const std::string> sourceData;
};
} // namespace eacp::Graphics
