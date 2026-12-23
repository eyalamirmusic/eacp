#include "../D2D-Windows.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Containers.h>

#include <dwrite_3.h>

#include <string>

namespace eacp::Graphics
{
IDWriteFactory* getDWriteFactory();

namespace
{
using Microsoft::WRL::ComPtr;

// Null on a system without IDWriteFactory5.
IDWriteFactory5* memoryFontFactory()
{
    static auto instance = []
    {
        auto created = ComPtr<IDWriteFactory5>();

        if (auto* factory = getDWriteFactory())
            factory->QueryInterface(
                __uuidof(IDWriteFactory5),
                reinterpret_cast<void**>(created.GetAddressOf()));

        return created;
    }();

    return instance.Get();
}

// The English string of a localised set when it has one, else its first.
std::wstring firstString(const ComPtr<IDWriteLocalizedStrings>& strings)
{
    if (!strings || strings->GetCount() == 0)
        return {};

    auto index = UINT32 {0};
    auto exists = BOOL {};

    if (FAILED(strings->FindLocaleName(L"en-us", &index, &exists)) || !exists)
        index = 0;

    auto length = UINT32 {};

    if (FAILED(strings->GetStringLength(index, &length)) || length == 0)
        return {};

    auto text = std::wstring(length, L'\0');

    if (FAILED(strings->GetString(index, text.data(), length + 1)))
        return {};

    return text;
}

bool hasFamily(const ComPtr<IDWriteFontCollection>& collection,
               const std::wstring& name)
{
    auto index = UINT32 {};
    auto exists = BOOL {};

    return collection
           && SUCCEEDED(collection->FindFamilyName(name.c_str(), &index, &exists))
           && exists;
}

// From a PostScript or full face name. Empty when nothing matches.
std::wstring familyOfNamedFace(const ComPtr<IDWriteFontCollection>& collection,
                               const std::wstring& name)
{
    auto withFontSet = ComPtr<IDWriteFontCollection1>();

    if (!collection || FAILED(collection.As(&withFontSet)) || !withFontSet)
        return {};

    auto set = ComPtr<IDWriteFontSet>();

    if (FAILED(withFontSet->GetFontSet(set.GetAddressOf())))
        return {};

    for (auto property: {DWRITE_FONT_PROPERTY_ID_POSTSCRIPT_NAME,
                         DWRITE_FONT_PROPERTY_ID_FULL_NAME})
    {
        const auto filter = DWRITE_FONT_PROPERTY {property, name.c_str(), L""};
        auto matches = ComPtr<IDWriteFontSet>();

        if (FAILED(set->GetMatchingFonts(&filter, 1, matches.GetAddressOf()))
            || !matches || matches->GetFontCount() == 0)
            continue;

        auto exists = BOOL {};
        auto values = ComPtr<IDWriteLocalizedStrings>();

        if (FAILED(matches->GetPropertyValues(0,
                                              DWRITE_FONT_PROPERTY_ID_FAMILY_NAME,
                                              &exists,
                                              values.GetAddressOf()))
            || !exists || !values)
            continue;

        if (auto family = firstString(values); !family.empty())
            return family;
    }

    return {};
}

ComPtr<IDWriteFontFace3> faceOf(IDWriteFactory5* factory,
                                const ComPtr<IDWriteFontFile>& file)
{
    auto reference = ComPtr<IDWriteFontFaceReference>();

    if (FAILED(factory->CreateFontFaceReference(
            file.Get(), 0, DWRITE_FONT_SIMULATIONS_NONE, reference.GetAddressOf()))
        || !reference)
        return {};

    auto face = ComPtr<IDWriteFontFace3>();

    if (FAILED(reference->CreateFontFace(face.GetAddressOf())))
        return {};

    return face;
}

std::wstring postScriptNameOf(const ComPtr<IDWriteFontFace3>& face)
{
    auto exists = BOOL {};
    auto strings = ComPtr<IDWriteLocalizedStrings>();

    if (!face
        || FAILED(face->GetInformationalStrings(
            DWRITE_INFORMATIONAL_STRING_POSTSCRIPT_NAME,
            strings.GetAddressOf(),
            &exists))
        || !exists)
        return {};

    return firstString(strings);
}

std::wstring familyNameOf(const ComPtr<IDWriteFontFace3>& face)
{
    auto strings = ComPtr<IDWriteLocalizedStrings>();

    if (!face || FAILED(face->GetFamilyNames(strings.GetAddressOf())))
        return {};

    return firstString(strings);
}

// The system collection until a font is registered from memory, and a rebuilt
// system-plus-embedded one afterwards.
class FontRegistry
{
public:
    ComPtr<IDWriteFontCollection> collection()
    {
        const auto lock = Threads::ScopedLock {mutex};

        if (!current)
            if (auto* factory = getDWriteFactory())
                factory->GetSystemFontCollection(current.GetAddressOf(), FALSE);

        return current;
    }

    std::optional<RegisteredFontNames> add(const void* data, int size)
    {
        auto* factory = memoryFontFactory();

        if (factory == nullptr || data == nullptr || size <= 0)
            return std::nullopt;

        const auto lock = Threads::ScopedLock {mutex};

        if (!loader)
        {
            if (FAILED(factory->CreateInMemoryFontFileLoader(loader.GetAddressOf()))
                || FAILED(factory->RegisterFontFileLoader(loader.Get())))
                return std::nullopt;
        }

        auto file = ComPtr<IDWriteFontFile>();

        if (FAILED(loader->CreateInMemoryFontFileReference(factory,
                                                           data,
                                                           static_cast<UINT32>(size),
                                                           nullptr,
                                                           file.GetAddressOf())))
            return std::nullopt;

        const auto face = faceOf(factory, file);
        auto names = RegisteredFontNames {};
        names.postScriptName = postScriptNameOf(face);

        if (names.postScriptName.empty())
            return std::nullopt;

        files.add(file);

        if (!rebuild(factory))
            return std::nullopt;

        names.family = familyOfNamedFace(current, names.postScriptName);

        if (names.family.empty())
            names.family = familyNameOf(face);

        if (names.family.empty())
            return std::nullopt;

        return names;
    }

private:
    // Called with the lock held.
    bool rebuild(IDWriteFactory5* factory)
    {
        auto builder = ComPtr<IDWriteFontSetBuilder1>();

        if (FAILED(factory->CreateFontSetBuilder(builder.GetAddressOf())))
            return false;

        for (const auto& file: files)
            builder->AddFontFile(file.Get());

        auto systemSet = ComPtr<IDWriteFontSet>();

        if (SUCCEEDED(factory->GetSystemFontSet(systemSet.GetAddressOf())))
            builder->AddFontSet(systemSet.Get());

        auto set = ComPtr<IDWriteFontSet>();

        if (FAILED(builder->CreateFontSet(set.GetAddressOf())))
            return false;

        auto built = ComPtr<IDWriteFontCollection1>();

        if (FAILED(factory->CreateFontCollectionFromFontSet(set.Get(),
                                                            built.GetAddressOf())))
            return false;

        current = built;

        return true;
    }

    Threads::Mutex mutex;
    ComPtr<IDWriteInMemoryFontFileLoader> loader;
    Vector<ComPtr<IDWriteFontFile>> files;
    ComPtr<IDWriteFontCollection> current;
};

FontRegistry& fontRegistry()
{
    static auto registry = FontRegistry {};
    return registry;
}
} // namespace

ComPtr<IDWriteFontCollection> getFontCollection()
{
    return fontRegistry().collection();
}

std::optional<RegisteredFontNames> registerMemoryFontData(const void* data, int size)
{
    return fontRegistry().add(data, size);
}

std::wstring resolveFontFamilyName(const std::wstring& name)
{
    const auto collection = getFontCollection();

    if (hasFamily(collection, name))
        return name;

    return familyOfNamedFace(collection, name);
}

std::wstring fontFamilyNameOf(IDWriteFontFace* face)
{
    auto named = ComPtr<IDWriteFontFace3>();

    if (face == nullptr || FAILED(face->QueryInterface(IID_PPV_ARGS(&named))))
        return {};

    return familyNameOf(named);
}
} // namespace eacp::Graphics
