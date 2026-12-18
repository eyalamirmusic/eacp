#pragma once

#include "Font.h"
#include "GlyphRasterizer.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/CDeleter.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace eacp::Text::LinuxText
{
using LinuxFace = CPtr<FT_FaceRec_, FT_Done_Face>;

constexpr int linuxNormalWidth = 100;

// `data` must live as long as the process: `bytes`, or static data.
struct LinuxMemoryFont
{
    Vector<std::uint8_t> bytes;
    const std::uint8_t* data = nullptr;
    int size = 0;

    std::string family;
    std::string postScriptName;
    int weight = 400;
    bool italic = false;
    bool weightVaries = false;

    mutable LinuxFace coverage;
};

// Every call into FreeType or HarfBuzz's ft funcs takes the mutex.
struct LinuxFontSystem
{
    LinuxFontSystem();

    Threads::Mutex mutex;
    FT_Library library = nullptr;
    Vector<std::unique_ptr<LinuxMemoryFont>> memoryFonts;
    bool ready = false;
};

LinuxFontSystem& fontSystem();

// font's data and size are set. Not filed again when its PostScript name is.
std::optional<RegisteredFont>
    linuxAddMemoryFont(LinuxFontSystem& system,
                       std::unique_ptr<LinuxMemoryFont> font);

// A file and face index, or a memory font.
struct LinuxFamilyFace
{
    std::string file;
    int faceIndex = 0;
    const LinuxMemoryFont* memory = nullptr;
    int weight = 400;
    int width = linuxNormalWidth;
    bool italic = false;

    bool weightVaries = false;

    bool isEmpty() const { return file.empty() && memory == nullptr; }
};

// CSS Fonts' matching: width, then slant, then weight.
const LinuxFamilyFace* linuxNearestFace(const Vector<LinuxFamilyFace>& faces,
                                        const FontVariant& variant);

struct LinuxResolvedFamily
{
    std::string family;
    Vector<LinuxFamilyFace> faces;
};

// The faces a codepoint the requested family lacks may come from, best first.
class LinuxFallbackFonts
{
public:
    virtual ~LinuxFallbackFonts() = default;

    virtual int size() const = 0;
    virtual bool hasChar(int index, char32_t codepoint) const = 0;
    virtual bool isColor(int index) const = 0;
    virtual LinuxFamilyFace faceAt(int index) const = 0;
};

// Called once, while the system is built and with FreeType up.
bool linuxStartFontDiscovery(LinuxFontSystem& system);

// A family no registered font answers to: the family itself, or the
// substitute the discovery chose, with every face it has.
LinuxResolvedFamily linuxResolveFamily(const std::string& wanted);

// `trim` drops what a face ranked above already covers, as FcFontSort does.
std::unique_ptr<LinuxFallbackFonts> linuxFallbackFonts(const std::string& family,
                                                       const FontVariant& variant,
                                                       bool trim);
} // namespace eacp::Text::LinuxText
