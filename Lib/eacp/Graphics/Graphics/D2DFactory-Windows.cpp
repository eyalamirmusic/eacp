#include "../DComp-Windows.h"
#include "SharedDevices.h"

#include "../Common.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Singleton.h>
#include <eacp/Core/Utils/Time.h>

#include <d3d11.h>
#include <dxgi1_2.h>

#include <algorithm>
#include <cstdint>
#include <optional>

namespace eacp::Graphics
{

void rebuildAllCompositionHosts();

namespace
{
Vector<std::function<void()>>& renderingDeviceReplacedListeners()
{
    static auto listeners = Vector<std::function<void()>> {};
    return listeners;
}

Vector<std::function<void()>>& sharedDevicesReleaseListeners()
{
    static auto listeners = Vector<std::function<void()>> {};
    return listeners;
}

void handleRenderingDeviceReplaced()
{
    rebuildAllCompositionHosts();

    for (auto& listener: renderingDeviceReplacedListeners())
        listener();
}

bool compositionForcedUnavailable()
{
    return getEnvFlag("EACP_DCOMP_UNAVAILABLE");
}

struct InjectedFault
{
    HRESULT hr = S_OK;
    int remaining = 0;
};

using InjectedFaults =
    Array<InjectedFault, static_cast<int>(Detail::DeviceFault::Count)>;

InjectedFaults& injectedFaults()
{
    static auto faults = InjectedFaults {};
    return faults;
}

struct RetryDelays
{
    Time::MS first {500};
    Time::MS longest {30000};
};

RetryDelays& retryDelays()
{
    static auto delays = RetryDelays {};
    return delays;
}

Time::MS roundUpToMS(Time::Nanoseconds duration)
{
    constexpr auto nanosecondsPerMS = std::int64_t {1'000'000};
    auto wholeMS = duration.count / nanosecondsPerMS;

    if (wholeMS * nanosecondsPerMS < duration.count)
        ++wholeMS;

    return Time::MS {wholeMS};
}
} // namespace

namespace Detail
{
void injectDeviceFault(DeviceFault point, HRESULT hr, int count)
{
    injectedFaults()[static_cast<int>(point)] = {hr, count};
}

HRESULT takeInjectedDeviceFault(DeviceFault point)
{
    auto& fault = injectedFaults()[static_cast<int>(point)];

    if (fault.remaining <= 0)
        return S_OK;

    --fault.remaining;
    return fault.hr;
}

void setDeviceRecoveryRetryDelays(Time::MS first, Time::MS longest)
{
    retryDelays() = {first, longest};
}
} // namespace Detail

void addRenderingDeviceReplacedListener(std::function<void()> listener)
{
    renderingDeviceReplacedListeners().add(std::move(listener));
}

void addSharedDevicesReleaseListener(std::function<void()> listener)
{
    sharedDevicesReleaseListeners().add(std::move(listener));
}

class DCompCompositor
{
public:
    static DCompCompositor& instance()
    {
        auto& compositor = holder();

        if (!compositor)
            compositor.emplace();

        return *compositor;
    }

    static void release()
    {
        ++retryToken;
        holder().reset();
    }

    void retryRecoveryIfDue()
    {
        if (retryDue && Time::Instant::now() >= *retryDue)
            retryRecovery();
    }

    void resumeRecovery()
    {
        if (!retryDue)
            return;

        const auto untilDue = *retryDue - Time::Instant::now();

        if (untilDue.count <= 0)
            retryRecovery();
        else
            scheduleRetry(roundUpToMS(untilDue));
    }

    bool recoverFromDeviceLoss(HRESULT hr)
    {
        if (hr != DXGI_ERROR_DEVICE_REMOVED && hr != DXGI_ERROR_DEVICE_RESET
            && hr != D2DERR_RECREATE_TARGET)
            return false;

        return recreateRenderingDevice();
    }

    ID2D1Factory1* getD2DFactory() const { return d2dFactory.Get(); }
    IDWriteFactory* getDWriteFactory() const { return dwriteFactory.Get(); }
    ID3D11Device* getD3DDevice() const { return d3dDevice.Get(); }
    IDXGIDevice* getDXGIDevice() const { return dxgiDevice.Get(); }
    ID2D1Device* getD2DDevice() const { return d2dDevice.Get(); }
    IDCompositionDesktopDevice* getDevice() const { return device.Get(); }

    uint64_t getGeneration() const { return generation; }
    bool isInitialized() const { return initialized; }

    void commit()
    {
        if (!device)
            return;

        if (auto hr = device->Commit(); FAILED(hr))
            recoverFromDeviceLoss(hr);
    }

    DCompCompositor()
    {
        if (auto hr = createFactories(); FAILED(hr))
        {
            LOGF("DCompCompositor: DirectWrite/Direct2D factory creation failed "
                 "(hr=0x{:08x}); no text, drawing or compositing is available.",
                 static_cast<unsigned long>(hr));

            releaseAll();
            return;
        }

        if (auto hr = createRenderingDevice(); FAILED(hr))
        {
            LOGF("DCompCompositor: D3D11/Direct2D device creation failed "
                 "(hr=0x{:08x}); views and renderToImage draw nothing. Text "
                 "still measures and shapes.",
                 static_cast<unsigned long>(hr));

            releaseDevices();
            return;
        }

        if (auto hr = createCompositionDevice(); FAILED(hr))
        {
            logCompositionUnavailable(hr);
            return;
        }

        initialized = true;
    }

    ~DCompCompositor() { releaseAll(); }

private:
    static std::optional<DCompCompositor>& holder()
    {
        return Singleton::getImmortal<std::optional<DCompCompositor>>();
    }

    static void logCompositionUnavailable(HRESULT hr)
    {
        if (compositionForcedUnavailable())
        {
            LOG("DCompCompositor: DirectComposition turned off by "
                "EACP_DCOMP_UNAVAILABLE, standing in for a session with no "
                "desktop compositor; nothing will reach the screen. Text, "
                "Direct2D drawing and renderToImage still work.");
            return;
        }

        LOGF("DCompCompositor: DirectComposition device creation failed "
             "(hr=0x{:08x}); nothing will reach the screen. Expected in a "
             "session with no desktop compositor (a service, a CI runner, "
             "session 0) and in hosts without one. Text, Direct2D drawing and "
             "renderToImage still work.",
             static_cast<unsigned long>(hr));
    }

    HRESULT createFactories()
    {
        auto hr = DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwriteFactory.GetAddressOf()));
        if (FAILED(hr))
            return hr;

        return D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                 d2dFactory.GetAddressOf());
    }

    HRESULT createRenderingDevice()
    {
        d2dDevice.Reset();
        dxgiDevice.Reset();
        d3dDevice.Reset();

        if (!d2dFactory)
            return E_POINTER;

        if (auto hr = Detail::takeInjectedDeviceFault(
                Detail::DeviceFault::CreateRenderingDevice);
            FAILED(hr))
            return hr;

        Array featureLevels = {D3D_FEATURE_LEVEL_11_1,
                               D3D_FEATURE_LEVEL_11_0,
                               D3D_FEATURE_LEVEL_10_1,
                               D3D_FEATURE_LEVEL_10_0};
        D3D_FEATURE_LEVEL featureLevel;

        auto hr = D3D11CreateDevice(nullptr,
                                    D3D_DRIVER_TYPE_HARDWARE,
                                    nullptr,
                                    D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                    featureLevels.data(),
                                    static_cast<UINT>(featureLevels.size()),
                                    D3D11_SDK_VERSION,
                                    d3dDevice.GetAddressOf(),
                                    &featureLevel,
                                    nullptr);

        if (FAILED(hr))
        {
            hr = D3D11CreateDevice(nullptr,
                                   D3D_DRIVER_TYPE_WARP,
                                   nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                   featureLevels.data(),
                                   static_cast<UINT>(featureLevels.size()),
                                   D3D11_SDK_VERSION,
                                   d3dDevice.GetAddressOf(),
                                   &featureLevel,
                                   nullptr);
        }

        if (FAILED(hr))
            return hr;

        hr = d3dDevice.As(&dxgiDevice);
        if (FAILED(hr))
            return hr;

        return d2dFactory->CreateDevice(dxgiDevice.Get(), d2dDevice.GetAddressOf());
    }

    HRESULT createCompositionDevice()
    {
        device.Reset();

        if (compositionForcedUnavailable())
            return E_ACCESSDENIED;

        if (auto hr = Detail::takeInjectedDeviceFault(
                Detail::DeviceFault::CreateCompositionDevice);
            FAILED(hr))
            return hr;

        return DCompositionCreateDevice2(d2dDevice.Get(),
                                         IID_PPV_ARGS(device.GetAddressOf()));
    }

    bool recreateRenderingDevice()
    {
        compositionWanted = compositionWanted || initialized;

        if (auto hr = createRenderingDevice(); FAILED(hr))
        {
            releaseDevices();
            initialized = false;
            recoveryFailed("D3D11/Direct2D device", hr);
            return false;
        }

        auto compositionResult = createCompositionDevice();
        initialized = SUCCEEDED(compositionResult);

        if (initialized || !compositionWanted)
        {
            recoveryComplete();
        }
        else if (compositionForcedUnavailable())
        {
            logCompositionUnavailable(compositionResult);
            recoveryComplete();
        }
        else
        {
            recoveryFailed("DirectComposition device", compositionResult);
        }

        ++generation;
        handleRenderingDeviceReplaced();

        return true;
    }

    void recreateCompositionDevice()
    {
        if (auto hr = createCompositionDevice(); FAILED(hr))
        {
            if (compositionForcedUnavailable())
            {
                logCompositionUnavailable(hr);
                recoveryComplete();
            }
            else
            {
                recoveryFailed("DirectComposition device", hr);
            }

            return;
        }

        initialized = true;
        recoveryComplete();

        ++generation;
        handleRenderingDeviceReplaced();
    }

    void recoveryFailed(std::string_view what, HRESULT hr)
    {
        if (!recoveryFailing)
            LOGF("DCompCompositor: replacing the lost {} failed (hr=0x{:08x}); "
                 "retrying, from every {} ms up to every {} s.",
                 what,
                 static_cast<unsigned long>(hr),
                 retryDelays().first.count,
                 retryDelays().longest.count / 1000);

        retryDelay = recoveryFailing
                         ? std::min(retryDelay * 2, retryDelays().longest)
                         : retryDelays().first;
        recoveryFailing = true;

        if (!d2dFactory)
            return;

        retryDue = Time::Instant::now() + retryDelay;
        scheduleRetry(retryDelay);
    }

    void scheduleRetry(Time::MS delay)
    {
        const auto token = ++retryToken;
        Threads::callAfter(delay,
                           [this, token]
                           {
                               if (token == retryToken)
                                   retryRecovery();
                           });
    }

    void retryRecovery()
    {
        if (!d2dDevice)
            recreateRenderingDevice();
        else if (compositionWanted && !initialized)
            recreateCompositionDevice();
    }

    void recoveryComplete()
    {
        if (recoveryFailing)
            LOG("DCompCompositor: the lost devices are replaced.");

        recoveryFailing = false;
        compositionWanted = false;
        retryDue.reset();
    }

    void releaseDevices()
    {
        device.Reset();
        d2dDevice.Reset();
        dxgiDevice.Reset();
        d3dDevice.Reset();
    }

    void releaseAll()
    {
        releaseDevices();
        d2dFactory.Reset();
        dwriteFactory.Reset();
    }

    bool initialized = false;
    uint64_t generation = 1;

    bool compositionWanted = false;
    bool recoveryFailing = false;
    Time::MS retryDelay = retryDelays().first;
    std::optional<Time::Instant> retryDue;
    static inline uint64_t retryToken = 0;

    ComPtr<ID3D11Device> d3dDevice;
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<ID2D1Factory1> d2dFactory;
    ComPtr<ID2D1Device> d2dDevice;
    ComPtr<IDWriteFactory> dwriteFactory;
    ComPtr<IDCompositionDesktopDevice> device;
};

ID2D1Factory1* getD2DFactory()
{
    return DCompCompositor::instance().getD2DFactory();
}

IDWriteFactory* getDWriteFactory()
{
    return DCompCompositor::instance().getDWriteFactory();
}

ID3D11Device* getD3DDevice()
{
    return DCompCompositor::instance().getD3DDevice();
}

IDXGIDevice* getDXGIDevice()
{
    return DCompCompositor::instance().getDXGIDevice();
}

ID2D1Device* getD2DDevice()
{
    return DCompCompositor::instance().getD2DDevice();
}

IDCompositionDesktopDevice* getCompositionDevice()
{
    return DCompCompositor::instance().getDevice();
}

bool isCompositorInitialized()
{
    return DCompCompositor::instance().isInitialized();
}

void commitComposition()
{
    DCompCompositor::instance().commit();
}

HRESULT insertVisualAtTop(IDCompositionVisual2* parent, IDCompositionVisual2* child)
{
    return parent->AddVisual(child, FALSE, nullptr);
}

HRESULT insertVisualAtBottom(IDCompositionVisual2* parent,
                             IDCompositionVisual2* child)
{
    return parent->AddVisual(child, TRUE, nullptr);
}

uint64_t getCompositionGeneration()
{
    return DCompCompositor::instance().getGeneration();
}

bool handleDeviceLossIfNeeded(HRESULT hr)
{
    return DCompCompositor::instance().recoverFromDeviceLoss(hr);
}

void retryDeviceRecoveryIfDue()
{
    DCompCompositor::instance().retryRecoveryIfDue();
}

void resumeDeviceRecovery()
{
    DCompCompositor::instance().resumeRecovery();
}

void releaseSharedDevices()
{
    auto& listeners = sharedDevicesReleaseListeners();

    for (auto index = listeners.size() - 1; index >= 0; --index)
        listeners[index]();

    DCompCompositor::release();
}

} // namespace eacp::Graphics
