#pragma once

#include "PluginExport.h"

#include <array>
#include <type_traits>

namespace eacp::Plugins
{
namespace Detail
{
template <typename Signature>
constexpr const char* signatureOf()
{
#if defined(_MSC_VER) && !defined(__clang__)
    return __FUNCSIG__;
#else
    return __PRETTY_FUNCTION__;
#endif
}

template <typename First, typename... Rest>
constexpr bool allDistinct()
{
    if constexpr (sizeof...(Rest) == 0)
        return true;
    else
        return (!std::is_same_v<First, Rest> && ...) && allDistinct<Rest...>();
}
} // namespace Detail

struct ReloadableEntry
{
    using Erased = void (*)();

    template <typename R, typename... Args>
    static ReloadableEntry of(R (*function)(Args...))
    {
        return {reinterpret_cast<Erased>(function),
                Detail::signatureOf<R(Args...)>()};
    }

    Erased function = nullptr;
    const char* signature = "";
};

struct ReloadableTable
{
    const ReloadableEntry* entries = nullptr;
    int count = 0;
};

namespace Detail
{
template <typename... Functions>
std::array<ReloadableEntry, sizeof...(Functions)>
    reloadableEntries(Functions... functions)
{
    static_assert(sizeof...(Functions) > 0, "EACP_RELOADABLE lists no function");
    static_assert(allDistinct<Functions...>(),
                  "EACP_RELOADABLE lists two functions of the same type: each is "
                  "looked up by its type, so every type may appear once");

    return {ReloadableEntry::of(functions)...};
}
} // namespace Detail
} // namespace eacp::Plugins

EACP_HOT_RELOAD_EXPORT const eacp::Plugins::ReloadableTable* eacpReloadableTable();

#define EACP_RELOADABLE_STRINGIZE(name) #name

namespace eacp::Plugins
{
inline constexpr auto reloadableTableSymbol =
    EACP_RELOADABLE_STRINGIZE(eacpReloadableTable);
} // namespace eacp::Plugins

// Once per app, at global scope, after the functions; each of a distinct type.
#define EACP_RELOADABLE(...)                                                        \
    EACP_HOT_RELOAD_EXPORT const eacp::Plugins::ReloadableTable*                    \
        eacpReloadableTable()                                                       \
    {                                                                               \
        static const auto entries =                                                 \
            eacp::Plugins::Detail::reloadableEntries(__VA_ARGS__);                  \
        static const auto table = eacp::Plugins::ReloadableTable {                  \
            entries.data(), static_cast<int>(entries.size())};                      \
        return &table;                                                              \
    }
