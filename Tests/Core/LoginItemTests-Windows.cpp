#include "Common.h"

#include <eacp/Core/Utils/WinInclude.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace nano;

namespace LoginItemWindowsTests
{
namespace
{
constexpr auto* runKeyPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::wstring testProgramName()
{
    auto path = std::wstring(32768, L'\0');
    path.resize(
        GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));

    return std::filesystem::path {path}.filename().wstring();
}

struct RunValue
{
    DWORD type = REG_NONE;
    std::vector<BYTE> data;
};

std::optional<RunValue> readRunValue(HKEY key, const std::wstring& name)
{
    auto value = RunValue {};
    auto bytes = DWORD {};

    if (RegQueryValueExW(key, name.c_str(), nullptr, &value.type, nullptr, &bytes)
        != ERROR_SUCCESS)
        return std::nullopt;

    value.data.resize(bytes);

    if (RegQueryValueExW(
            key, name.c_str(), nullptr, &value.type, value.data.data(), &bytes)
        != ERROR_SUCCESS)
        return std::nullopt;

    value.data.resize(bytes);
    return value;
}

struct RestoredRunValue
{
    RestoredRunValue()
    {
        RegCreateKeyExW(HKEY_CURRENT_USER,
                        runKeyPath,
                        0,
                        nullptr,
                        0,
                        KEY_QUERY_VALUE | KEY_SET_VALUE,
                        nullptr,
                        &key,
                        nullptr);
        original = readRunValue(key, name);
    }

    ~RestoredRunValue()
    {
        if (original)
            RegSetValueExW(key,
                           name.c_str(),
                           0,
                           original->type,
                           original->data.data(),
                           static_cast<DWORD>(original->data.size()));
        else
            RegDeleteValueW(key, name.c_str());

        RegCloseKey(key);
    }

    RestoredRunValue(const RestoredRunValue&) = delete;
    RestoredRunValue& operator=(const RestoredRunValue&) = delete;

    std::wstring name = testProgramName();
    HKEY key = nullptr;
    std::optional<RunValue> original;
};
} // namespace

auto tLaunchAtLoginFollowsSet =
    test("LoginItem/isLaunchAtLogin follows setLaunchAtLogin") = []
{
    auto restored = RestoredRunValue {};

    eacp::Apps::setLaunchAtLogin(true);
    check(eacp::Apps::isLaunchAtLogin());

    eacp::Apps::setLaunchAtLogin(false);
    check(!eacp::Apps::isLaunchAtLogin());
};
} // namespace LoginItemWindowsTests
