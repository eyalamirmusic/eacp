#include <eacp/Core/Utils/WinInclude.h>

#include "Encoder-Windows.h"
#include "ScreenCapture.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Graphics/Window/CompositionHostWindow-Windows.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Graphics.h>

#include <Windows.Graphics.Capture.Interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <d3d11_4.h>

#include <algorithm>
#include <cstdint>

namespace eacp::Video
{
namespace
{
namespace capture = winrt::Windows::Graphics::Capture;
namespace directx = winrt::Windows::Graphics::DirectX;
namespace direct3d = winrt::Windows::Graphics::DirectX::Direct3D11;

using Microsoft::WRL::ComPtr;

constexpr auto framePoolBuffers = 2;

constexpr auto capturePixelFormat =
    directx::DirectXPixelFormat::B8G8R8A8UIntNormalized;

int roundDownToEvenPixels(std::int32_t value)
{
    return static_cast<int>(value) & ~1;
}

// QPC time in 100-nanosecond ticks.
double qpcSeconds()
{
    auto frequency = LARGE_INTEGER {};
    auto counter = LARGE_INTEGER {};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);

    return static_cast<double>(counter.QuadPart)
           / static_cast<double>(frequency.QuadPart);
}

double frameSeconds(const capture::Direct3D11CaptureFrame& frame)
{
    constexpr auto timeSpanTicksPerSecond = 1e7;
    return (double) frame.SystemRelativeTime().count() / timeSpanTicksPerSecond;
}

void ensureWinRtApartment()
{
    try
    {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
    }
    catch (const winrt::hresult_error&)
    {
    }
}

capture::GraphicsCaptureItem createItemForWindow(HWND window)
{
    auto item = capture::GraphicsCaptureItem {nullptr};

    auto interop = winrt::get_activation_factory<capture::GraphicsCaptureItem,
                                                 ::IGraphicsCaptureItemInterop>();

    if (FAILED(
            interop->CreateForWindow(window,
                                     winrt::guid_of<capture::GraphicsCaptureItem>(),
                                     winrt::put_abi(item))))
        return nullptr;

    return item;
}

struct WindowsScreenCapture final : ScreenCapture
{
    ~WindowsScreenCapture() override { closeCapture(); }

    bool start(Graphics::View& view,
               const FilePath& path,
               const RecordingOptions& options,
               Encoder& encoderToUse) override
    {
        if (!capture::GraphicsCaptureSession::IsSupported())
        {
            LOG("VideoRecorder: Windows.Graphics.Capture is not available here");
            return false;
        }

        auto hostWindow = Graphics::findHostHwndForView(&view);

        if (hostWindow == nullptr)
        {
            LOG("VideoRecorder: view has no host window to screen-capture");
            return false;
        }

        if (IsIconic(hostWindow))
        {
            LOG("VideoRecorder: host window is minimized; nothing to capture");
            return false;
        }

        ensureWinRtApartment();

        auto item = createItemForWindow(hostWindow);

        if (item == nullptr)
        {
            LOG("VideoRecorder: could not open the host window for capture");
            return false;
        }

        poolSize = item.Size();
        width = roundDownToEvenPixels(poolSize.Width);
        height = roundDownToEvenPixels(poolSize.Height);

        if (width <= 0 || height <= 0)
        {
            LOG("VideoRecorder: host window has no capturable size");
            return false;
        }

        if (!createCaptureDevice())
        {
            LOG("VideoRecorder: no D3D11 device for screen capture");
            return false;
        }

        encoder = static_cast<WindowsEncoder*>(&encoderToUse);

        if (!encoder->begin(path, specFor(options)))
        {
            LOG("VideoRecorder: encoder setup failed");
            return false;
        }

        timelineStart = qpcSeconds();
        frameInterval = options.fps > 0 ? 1.0 / options.fps : 0.0;
        nextCapture = 0.0;
        active = true;

        framePool = capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
            device, capturePixelFormat, framePoolBuffers, poolSize);

        frameToken =
            framePool.FrameArrived({this, &WindowsScreenCapture::onFrameArrived});

        session = framePool.CreateCaptureSession(item);
        applySessionOptions();
        session.StartCapture();

        LOG("VideoRecorder: screen capture started");
        return true;
    }

    Threads::Async<void> stop() override
    {
        {
            auto lock = Threads::ScopedLock {frameMutex};
            active = false;
        }

        // Clear the flag and release the mutex first: revoking waits for a
        // running handler.
        closeCapture();

        if (encoder == nullptr)
        {
            auto promise = Threads::AsyncPromise<void> {};
            promise.resolve();
            return promise.get();
        }

        return encoder->finish();
    }

    EncoderSpec specFor(const RecordingOptions& options) const
    {
        auto spec = EncoderSpec {};
        spec.video.width = width;
        spec.video.height = height;
        spec.video.fps = options.fps > 0 ? options.fps : 60;
        spec.video.bitrate =
            options.bitrate > 0 ? options.bitrate : width * height * 8;
        spec.audio = options.audio;
        return spec;
    }

    bool createCaptureDevice()
    {
        auto create = [this](D3D_DRIVER_TYPE driver)
        {
            return D3D11CreateDevice(nullptr,
                                     driver,
                                     nullptr,
                                     D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                     nullptr,
                                     0,
                                     D3D11_SDK_VERSION,
                                     &d3dDevice,
                                     nullptr,
                                     &context);
        };

        if (FAILED(create(D3D_DRIVER_TYPE_HARDWARE))
            && FAILED(create(D3D_DRIVER_TYPE_WARP)))
            return false;

        // Frames arrive on a thread pool, start() and stop() on the main thread.
        ComPtr<ID3D11Multithread> multithread;
        if (SUCCEEDED(context.As(&multithread)))
            multithread->SetMultithreadProtected(TRUE);

        ComPtr<IDXGIDevice> dxgiDevice;
        if (FAILED(d3dDevice.As(&dxgiDevice)))
            return false;

        auto inspectable = winrt::com_ptr<::IInspectable> {};
        if (FAILED(CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.Get(),
                                                        inspectable.put())))
            return false;

        device = inspectable.as<direct3d::IDirect3DDevice>();
        return device != nullptr;
    }

    void applySessionOptions()
    {
        try
        {
            session.IsCursorCaptureEnabled(false);
        }
        catch (const winrt::hresult_error&)
        {
        }

        try
        {
            session.IsBorderRequired(false);
        }
        catch (const winrt::hresult_error&)
        {
        }
    }

    void closeCapture()
    {
        if (session != nullptr)
        {
            session.Close();
            session = nullptr;
        }

        if (framePool != nullptr)
        {
            framePool.FrameArrived(frameToken);
            framePool.Close();
            framePool = nullptr;
        }
    }

    bool paceAllows(double time)
    {
        if (frameInterval <= 0.0)
            return true;

        if (time < nextCapture)
            return false;

        nextCapture += frameInterval;
        if (nextCapture <= time)
            nextCapture = time + frameInterval;

        return true;
    }

    void onFrameArrived(const capture::Direct3D11CaptureFramePool& sender,
                        const winrt::Windows::Foundation::IInspectable&)
    {
        auto lock = Threads::ScopedLock {frameMutex};

        if (!active)
            return;

        auto frame = sender.TryGetNextFrame();

        if (frame == nullptr)
            return;

        auto contentSize = frame.ContentSize();

        auto pts = std::max(0.0, frameSeconds(frame) - timelineStart);

        if (paceAllows(pts))
            appendFrame(frame, contentSize, pts);

        frame.Close();

        if (contentSize.Width != poolSize.Width
            || contentSize.Height != poolSize.Height)
        {
            poolSize = contentSize;
            staging.Reset();
            framePool.Recreate(
                device, capturePixelFormat, framePoolBuffers, poolSize);
        }
    }

    void appendFrame(const capture::Direct3D11CaptureFrame& frame,
                     winrt::Windows::Graphics::SizeInt32 contentSize,
                     double pts)
    {
        auto access = frame.Surface()
                          .as<::Windows::Graphics::DirectX::Direct3D11::
                                  IDirect3DDxgiInterfaceAccess>();

        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(access->GetInterface(IID_PPV_ARGS(&texture))))
            return;

        auto description = D3D11_TEXTURE2D_DESC {};
        texture->GetDesc(&description);

        if (!ensureStaging(description))
            return;

        context->CopyResource(staging.Get(), texture.Get());

        auto mapped = D3D11_MAPPED_SUBRESOURCE {};
        if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
            return;

        encoder->appendBGRA(static_cast<const std::uint8_t*>(mapped.pData),
                            std::min(contentSize.Width,
                                     static_cast<std::int32_t>(description.Width)),
                            std::min(contentSize.Height,
                                     static_cast<std::int32_t>(description.Height)),
                            (int) mapped.RowPitch,
                            pts);

        context->Unmap(staging.Get(), 0);
    }

    bool ensureStaging(const D3D11_TEXTURE2D_DESC& source)
    {
        if (staging != nullptr && stagingWidth == source.Width
            && stagingHeight == source.Height)
            return true;

        staging.Reset();

        auto description = D3D11_TEXTURE2D_DESC {};
        description.Width = source.Width;
        description.Height = source.Height;
        description.MipLevels = 1;
        description.ArraySize = 1;
        description.Format = source.Format;
        description.SampleDesc.Count = 1;
        description.Usage = D3D11_USAGE_STAGING;
        description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

        if (FAILED(d3dDevice->CreateTexture2D(&description, nullptr, &staging)))
            return false;

        stagingWidth = source.Width;
        stagingHeight = source.Height;
        return true;
    }

    ComPtr<ID3D11Device> d3dDevice;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> staging;
    UINT stagingWidth = 0;
    UINT stagingHeight = 0;

    direct3d::IDirect3DDevice device {nullptr};
    capture::Direct3D11CaptureFramePool framePool {nullptr};
    capture::GraphicsCaptureSession session {nullptr};
    winrt::event_token frameToken;
    winrt::Windows::Graphics::SizeInt32 poolSize {};

    WindowsEncoder* encoder = nullptr;

    // Held while a frame is handled.
    Threads::Mutex frameMutex;
    bool active = false;

    double timelineStart = 0.0;
    double frameInterval = 0.0;
    double nextCapture = 0.0;
    int width = 0;
    int height = 0;
};
} // namespace

bool hasScreenCapturePermission()
{
    return true;
}

void requestScreenCapturePermission(std::function<void(bool)> onResult)
{
    Threads::callAsync(
        [onResult]
        {
            if (onResult)
                onResult(true);
        });
}

OwningPointer<ScreenCapture> makeScreenCapture()
{
    return makeOwned<WindowsScreenCapture>();
}

} // namespace eacp::Video
