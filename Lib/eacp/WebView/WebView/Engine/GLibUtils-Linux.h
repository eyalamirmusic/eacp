#pragma once

#include <glib-object.h>

#include <cstdint>
#include <memory>
#include <string>

namespace eacp::Graphics::detail
{
struct GObjectUnref
{
    void operator()(gpointer object) const
    {
        if (object != nullptr)
            g_object_unref(object);
    }
};

template <typename T>
using GObjectPtr = std::unique_ptr<T, GObjectUnref>;

struct GFreeString
{
    void operator()(char* text) const { g_free(text); }
};

using GOwnedString = std::unique_ptr<char, GFreeString>;

inline std::string safeString(const char* text)
{
    return text != nullptr ? std::string {text} : std::string {};
}

inline std::string takeString(char* text)
{
    return safeString(GOwnedString {text}.get());
}

namespace
{
// G_DEFINE_TYPE's fixed names would collide when two copies of eacp share a
// process (a host and a plugin, two plugins): the second registration fails
// and its type is 0. Each copy names its types after an address of its own.
// Internal linkage on purpose, so no dynamic linker can merge two copies'
// anchors into one.
[[maybe_unused]] GType registerType(GType parent,
                                    const char* baseName,
                                    guint classSize,
                                    GClassInitFunc classInit,
                                    guint instanceSize,
                                    GInstanceInitFunc instanceInit)
{
    static const auto copyAnchor = 0;
    auto name = std::string {baseName} + "_"
                + std::to_string(reinterpret_cast<std::uintptr_t>(&copyAnchor));

    return g_type_register_static_simple(parent,
                                         g_intern_string(name.c_str()),
                                         classSize,
                                         classInit,
                                         instanceSize,
                                         instanceInit,
                                         GTypeFlags {});
}
} // namespace
} // namespace eacp::Graphics::detail
