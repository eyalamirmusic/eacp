#include "TestApp.h"

namespace eacp::WebView::Test
{

Vector<std::function<void()>>& Detail::restartRegistry()
{
    return Singleton::get<Vector<std::function<void()>>>();
}

void Detail::runAllRestarts()
{
    for (auto& cb: restartRegistry())
        cb();
}

Vector<std::function<void()>>& Detail::shutdownRegistry()
{
    static auto registry = Vector<std::function<void()>> {};
    return registry;
}

void shutdownTestApps()
{
    for (auto& cb: Detail::shutdownRegistry())
        cb();
}

TestProxy test(std::string_view name)
{
    return {nano::test(name)};
}

} // namespace eacp::WebView::Test
