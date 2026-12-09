#include "Common.h"

using namespace nano;

auto tArchitectureName = test("Platform/architectureName names a known CPU") = []
{
    const auto name = eacp::Platform::architectureName();
    check(name == "arm64" || name == "x64" || name == "wasm32");
};

auto tOverrideAppName = test("Platform/overrideAppName renames the app") = []
{
    using eacp::FilePath;
    namespace Platform = eacp::Platform;

    auto embedded = std::string {Platform::getAppName()};
    auto company = Platform::getCompanyName();
    check(Platform::getAppNameOverride().empty());

    Platform::overrideAppName("Renamed Demo");
    check(Platform::getAppName() == "Renamed Demo");
    check(Platform::getAppNameOverride() == "Renamed Demo");
    check(FilePath::appSupportDirectory()
          == FilePath::appSupportDirectory(company, "Renamed Demo"));
    check(FilePath::appCacheDirectory()
          == FilePath::appCacheDirectory(company, "Renamed Demo"));

    Platform::overrideAppName({});
    check(Platform::getAppName() == embedded);
    check(Platform::getAppNameOverride().empty());
};
