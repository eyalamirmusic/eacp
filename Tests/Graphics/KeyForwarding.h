#pragma once

#include "Common.h"

namespace KeyForwarding
{
template <typename Key>
struct KeyLog
{
    struct Entry
    {
        bool isDown = false;
        Key key {};
    };

    void add(bool isDown, Key key) { entries.add({isDown, key}); }

    int count(bool isDown, Key key) const
    {
        return entries.countIf(
            [&](const Entry& entry)
            { return entry.isDown == isDown && entry.key == key; });
    }

    bool receivedOnePress(Key key) const
    {
        return count(true, key) == 1 && count(false, key) == 1;
    }

    eacp::Vector<Entry> entries;
};

inline bool isSpace(const eacp::Graphics::KeyEvent& key)
{
    return key.keyCode == eacp::Graphics::KeyCode::Space;
}

inline eacp::Graphics::WindowOptions pluginWindowOptions()
{
    return {.width = 300, .height = 200, .showInactive = true};
}
} // namespace KeyForwarding
