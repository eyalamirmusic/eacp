#pragma once

#include "../Common.h"

#include <concepts>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <variant>

namespace eacp::UI
{
template <typename T>
concept ThemeValueType =
    std::same_as<T, Color> || std::same_as<T, float> || std::same_as<T, Font>;

using ThemeValue = std::variant<Color, float, Font>;

// FNV-1a.
constexpr std::uint64_t themeKeyId(std::string_view name)
{
    auto hash = 14695981039346656037ull;

    for (auto c: name)
    {
        hash ^= (std::uint8_t) c;
        hash *= 1099511628211ull;
    }

    return hash;
}

// Declare keys constexpr. Names are dotted by owner: "comboBox.highlight".
template <ThemeValueType T>
class ThemeKey
{
public:
    constexpr explicit ThemeKey(std::string_view nameToUse)
        : name(nameToUse)
        , id(themeKeyId(nameToUse))
    {
    }

    constexpr std::string_view getName() const { return name; }
    constexpr std::uint64_t getId() const { return id; }

private:
    std::string_view name;
    std::uint64_t id;
};

using ColourKey = ThemeKey<Color>;
using NumberKey = ThemeKey<float>;
using FontKey = ThemeKey<Font>;

class Theme;

const Theme& defaultTheme();

// See README.md, "Widgets", for how widgets read a theme.
class Theme
{
public:
    template <ThemeValueType T>
    void set(const ThemeKey<T>& key, std::type_identity_t<T> value)
    {
        setValue(key.getName(), key.getId(), std::move(value));
    }

    // Null when this theme holds none; no fallback.
    template <ThemeValueType T>
    const T* find(const ThemeKey<T>& key) const
    {
        if (auto* value = findValue(key.getName(), key.getId()))
            return std::get_if<T>(value);

        return nullptr;
    }

    template <ThemeValueType T>
    bool contains(const ThemeKey<T>& key) const
    {
        return find(key) != nullptr;
    }

    // This theme's value, else defaultTheme()'s, else the fallback.
    template <ThemeValueType T>
    T get(const ThemeKey<T>& key, const T& fallback) const
    {
        if (auto* own = find(key))
            return *own;

        if (const auto& base = defaultTheme(); &base != this)
            if (auto* stock = base.find(key))
                return *stock;

        return fallback;
    }

    template <ThemeValueType T>
    T get(const ThemeKey<T>& key) const
    {
        return get(key, T {});
    }

    int size() const { return (int) entries.size(); }
    bool isEmpty() const { return entries.empty(); }

private:
    struct Entry
    {
        std::string name;
        ThemeValue value;
    };

    void setValue(std::string_view name, std::uint64_t id, ThemeValue value);
    const ThemeValue* findValue(std::string_view name, std::uint64_t id) const;

    std::unordered_map<std::uint64_t, Entry> entries;
};
} // namespace eacp::UI
