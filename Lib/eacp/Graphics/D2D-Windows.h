#pragma once

// Direct2D and DirectWrite alone; code that builds a visual tree includes
// DComp-Windows.h.

#include <eacp/Core/Utils/WinInclude.h>

#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <optional>
#include <string>

namespace eacp::Graphics
{
// The system fonts plus every font registered from memory.
Microsoft::WRL::ComPtr<IDWriteFontCollection> getFontCollection();

struct RegisteredFontNames
{
    std::wstring family;
    std::wstring postScriptName;
};

// Copies the OTF/TTF bytes. Empty when they are not a usable font.
std::optional<RegisteredFontNames> registerMemoryFontData(const void* data,
                                                          int size);

// Matches a family name, then a PostScript or full face name, as
// CTFontCreateWithName does. Empty when nothing matches.
std::wstring resolveFontFamilyName(const std::wstring& name);

// Empty when the face does not say.
std::wstring fontFamilyNameOf(IDWriteFontFace* face);
} // namespace eacp::Graphics
