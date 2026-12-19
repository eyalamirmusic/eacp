#pragma once

#include <cstdint>
#include <functional>

typedef struct _WPEDisplay WPEDisplay;
typedef struct _WPEToplevel WPEToplevel;
typedef struct _WPEView WPEView;

namespace eacp::Graphics::detail
{
// Valid only during the call it arrives in. Premultiplied BGRA in device
// pixels, `stride` bytes a row.
struct WpeFrameBytes
{
    const std::uint8_t* bgra = nullptr;
    int width = 0;
    int height = 0;
    int stride = 0;
};

using WpeFrameSink = std::function<void(const WpeFrameBytes&)>;

// Connected on first use and kept for the life of the process; null if it
// would not connect.
WPEDisplay* wpeDisplay();

// The WPEView stays WebKit's; the toplevel it sits in is this object's.
class WpeViewHost
{
public:
    explicit WpeViewHost(WPEView* viewToHost);
    ~WpeViewHost();

    WpeViewHost(const WpeViewHost&) = delete;
    WpeViewHost& operator=(const WpeViewHost&) = delete;

    void setFrameSink(WpeFrameSink sink);

    // While presenting, call bufferPresented() for each frame shown. The sink
    // may change this for the frame it is being handed.
    void setPresenting(bool presenting);
    void bufferPresented();

    // In points, `scale` in pixels per point. A zero size is ignored.
    void resize(float widthPoints, float heightPoints, float scale);

    void setVisible(bool visible);
    void setFocused(bool focused);

private:
    WPEView* view = nullptr;
    WPEToplevel* toplevel = nullptr;
};
} // namespace eacp::Graphics::detail
