#include "Platform.h"

#include <Miro/Reflect.h>
#include <ResEmbed/ResEmbed.h>

#include <exception>
#include <string>

namespace eacp::Platform
{
namespace
{
struct AppInfo
{
    std::string name;
    std::string company;
    std::string version;
    std::string id;

    MIRO_REFLECT(name, company, version, id)
};

AppInfo loadAppInfo()
{
    if (auto resource = ResEmbed::get("AppInfo.json", "AppInfo"))
        return Miro::createFromJSONString<AppInfo>(resource.toStringView());

    return {};
}

const AppInfo& appInfo()
{
    static const AppInfo info = loadAppInfo();
    return info;
}

std::string& appNameOverride()
{
    static auto name = std::string {};
    return name;
}
} // namespace

std::string_view getAppName()
{
    if (auto& name = appNameOverride(); !name.empty())
        return name;

    return appInfo().name;
}

void overrideAppName(std::string_view name)
{
    appNameOverride() = name;
}

std::string_view getAppNameOverride()
{
    return appNameOverride();
}

std::string_view getCompanyName()
{
    return appInfo().company;
}

std::string_view getAppVersion()
{
    return appInfo().version;
}

std::string_view getAppId()
{
    return appInfo().id;
}
} // namespace eacp::Platform
