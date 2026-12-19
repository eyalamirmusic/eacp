#pragma once

#include "AppDriver.h"

#include <eacp/Core/Utils/Singleton.h>

#include <NanoTest/NanoTest.h>

#include <type_traits>

namespace eacp::WebView::Test
{
using Threads::Async;
using Threads::AsyncError;

// T has members `Graphics::WebView webView` and
// `Graphics::WebViewBridge transport`. Get one through createTestApp<T>().
template <typename T>
struct TestApp
{
    using ReadyCheck = std::function<void(AppDriver&)>;

    TestApp() { construct(); }

    void restart()
    {
        driverImpl.reset();
        instance.reset();
        construct();
        if (readyCheck)
            readyCheck(*driverImpl);
    }

    void shutdown()
    {
        driverImpl.reset();
        instance.reset();
    }

    // Runs now and after every restart().
    TestApp& onReady(ReadyCheck check)
    {
        readyCheck = std::move(check);

        if (readyCheck && driverImpl)
            readyCheck(*driverImpl);

        return *this;
    }

    T& app() { return *instance; }
    const T& app() const { return *instance; }

    AppDriver& driver() { return *driverImpl; }
    const AppDriver& driver() const { return *driverImpl; }

private:
    void construct()
    {
        instance.create();
        driverImpl.emplace(instance->webView, instance->transport.getBridge());
    }

    OwningPointer<T> instance;
    std::optional<AppDriver> driverImpl;
    ReadyCheck readyCheck;
};

namespace Detail
{
Vector<std::function<void()>>& restartRegistry();
void runAllRestarts();
Vector<std::function<void()>>& shutdownRegistry();
} // namespace Detail

// Destroys every fixture; call after the tests run, before main() returns.
void shutdownTestApps();

// The process's TestApp<T>, rebuilt before each test(). The first call's
// readySelector is awaited after each rebuild; later arguments are ignored.
template <typename T>
TestApp<T>& createTestApp(std::string_view readySelector = {})
{
    static auto& instance = [&]() -> TestApp<T>&
    {
        auto& self = Singleton::get<TestApp<T>>();

        if (!readySelector.empty())
        {
            self.onReady([sel = std::string {readySelector}](AppDriver& driver)
                         { driver.waitFor(sel); });
        }

        Detail::restartRegistry().add([]
                                      { Singleton::get<TestApp<T>>().restart(); });
        Detail::shutdownRegistry().add([]
                                       { Singleton::get<TestApp<T>>().shutdown(); });

        return self;
    }();
    return instance;
}

inline constexpr auto defaultTestTimeout = Time::MS {10000};

// nano::test that restarts every fixture first; the body may return an Async,
// which is waited for.
struct TestProxy
{
    template <typename Fn>
    TestProxy& operator=(Fn body)
    {
        inner = [testBody = std::move(body)]
        {
            Detail::runAllRestarts();

            if constexpr (std::is_void_v<std::invoke_result_t<Fn>>)
                testBody();
            else
                testBody().waitFor(defaultTestTimeout);
        };
        return *this;
    }

    nano::TestProxy inner;
};

TestProxy test(std::string_view name);

} // namespace eacp::WebView::Test
