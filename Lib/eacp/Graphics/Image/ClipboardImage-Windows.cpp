#include "ClipboardImage.h"

#include <eacp/Core/Utils/WinInclude.h>

#include <cstring>

// Two formats out, so that both kinds of reader get the alpha: "PNG", which
// browsers and Office read first, and CF_DIBV5, which everything else does and
// from which Windows synthesises CF_DIB and CF_BITMAP. In, the same two and any
// CF_DIB, each decoded by WIC: a DIB is a BMP file with no file header.

namespace eacp::Clipboard
{
namespace
{
UINT pngFormat()
{
    static const auto format = RegisterClipboardFormatW(L"PNG");
    return format;
}

bool openClipboardWithRetry()
{
    for (auto attempt = 0; attempt < 5; ++attempt)
    {
        if (OpenClipboard(nullptr))
            return true;

        Sleep(10);
    }

    return false;
}

HGLOBAL allocateCopy(const void* data, std::size_t bytes)
{
    auto handle = GlobalAlloc(GMEM_MOVEABLE, bytes);

    if (handle == nullptr)
        return nullptr;

    auto* target = GlobalLock(handle);

    if (target == nullptr)
    {
        GlobalFree(handle);
        return nullptr;
    }

    std::memcpy(target, data, bytes);
    GlobalUnlock(handle);
    return handle;
}

Graphics::ImageData encodePng(const Graphics::Image& image)
{
    try
    {
        return image.toPng();
    }
    catch (const std::exception&)
    {
        return {};
    }
}

// Bottom-up BGRA with straight alpha, the masks naming where each channel is.
Graphics::ImageData encodeDibV5(const Graphics::Image& image)
{
    const auto width = image.width();
    const auto height = image.height();
    const auto rowBytes = (std::size_t) width * 4;

    auto header = BITMAPV5HEADER {};
    header.bV5Size = sizeof(BITMAPV5HEADER);
    header.bV5Width = width;
    header.bV5Height = height;
    header.bV5Planes = 1;
    header.bV5BitCount = 32;
    header.bV5Compression = BI_BITFIELDS;
    header.bV5SizeImage = (DWORD) (rowBytes * height);
    header.bV5RedMask = 0x00FF0000;
    header.bV5GreenMask = 0x0000FF00;
    header.bV5BlueMask = 0x000000FF;
    header.bV5AlphaMask = 0xFF000000;
    header.bV5CSType = LCS_sRGB;
    header.bV5Intent = LCS_GM_IMAGES;

    auto dib = Graphics::ImageData((int) (sizeof(header) + rowBytes * height));
    std::memcpy(dib.data(), &header, sizeof(header));

    const auto& rgba = image.pixels();
    auto* bgra = dib.data() + sizeof(header);

    for (auto y = 0; y < height; ++y)
    {
        const auto* source = rgba.data() + (std::size_t) y * rowBytes;
        auto* target = bgra + (std::size_t) (height - 1 - y) * rowBytes;

        for (auto x = 0; x < width; ++x)
        {
            target[x * 4 + 0] = source[x * 4 + 2];
            target[x * 4 + 1] = source[x * 4 + 1];
            target[x * 4 + 2] = source[x * 4 + 0];
            target[x * 4 + 3] = source[x * 4 + 3];
        }
    }

    return dib;
}

// The bytes of a clipboard handle, copied out while the clipboard is open.
Graphics::ImageData readFormat(UINT format)
{
    auto bytes = Graphics::ImageData {};
    auto handle = GetClipboardData(format);

    if (handle == nullptr)
        return bytes;

    const auto size = GlobalSize(handle);

    if (const auto* data = static_cast<const std::uint8_t*>(GlobalLock(handle)))
    {
        bytes.assign(data, data + size);
        GlobalUnlock(handle);
    }

    return bytes;
}

// Where the pixels start after the header: the three masks a BI_BITFIELDS
// BITMAPINFOHEADER is followed by, then the colour table.
std::size_t dibPixelOffset(const BITMAPINFOHEADER& header)
{
    auto offset = (std::size_t) header.biSize;

    if (header.biSize == sizeof(BITMAPINFOHEADER)
        && header.biCompression == BI_BITFIELDS)
        offset += 3 * sizeof(DWORD);

    auto colours = (std::size_t) header.biClrUsed;

    if (colours == 0 && header.biBitCount <= 8)
        colours = std::size_t {1} << header.biBitCount;

    return offset + colours * sizeof(RGBQUAD);
}

Graphics::Image decodeDib(const Graphics::ImageData& dib)
{
    const auto dibBytes = dib.getSize();

    if (dibBytes < sizeof(BITMAPINFOHEADER))
        return {};

    auto header = BITMAPINFOHEADER {};
    std::memcpy(&header, dib.data(), sizeof(header));

    if (header.biSize < sizeof(BITMAPINFOHEADER) || header.biSize > dibBytes)
        return {};

    auto fileHeader = BITMAPFILEHEADER {};
    fileHeader.bfType = 0x4D42;
    fileHeader.bfSize = (DWORD) (sizeof(fileHeader) + dibBytes);
    fileHeader.bfOffBits = (DWORD) (sizeof(fileHeader) + dibPixelOffset(header));

    auto bmp = Graphics::ImageData((int) (sizeof(fileHeader) + dibBytes));
    std::memcpy(bmp.data(), &fileHeader, sizeof(fileHeader));
    std::memcpy(bmp.data() + sizeof(fileHeader), dib.data(), dibBytes);

    return Graphics::Image::decode(bmp);
}

Graphics::ImageData readDib()
{
    if (IsClipboardFormatAvailable(CF_DIBV5))
        return readFormat(CF_DIBV5);

    if (IsClipboardFormatAvailable(CF_DIB))
        return readFormat(CF_DIB);

    return {};
}
} // namespace

bool copyImage(const Graphics::Image& image)
{
    if (!image.isValid() || image.isEmpty())
        return false;

    const auto png = encodePng(image);
    const auto dib = encodeDibV5(image);

    auto pngHandle = png.empty() ? nullptr : allocateCopy(png.data(), png.getSize());
    auto dibHandle = allocateCopy(dib.data(), dib.getSize());

    auto release = [&]
    {
        if (pngHandle != nullptr)
            GlobalFree(pngHandle);

        if (dibHandle != nullptr)
            GlobalFree(dibHandle);
    };

    if (dibHandle == nullptr || !openClipboardWithRetry())
    {
        release();
        return false;
    }

    if (!EmptyClipboard())
    {
        CloseClipboard();
        release();
        return false;
    }

    // A handle the clipboard took is the clipboard's, and freed by it.
    if (SetClipboardData(CF_DIBV5, dibHandle) != nullptr)
        dibHandle = nullptr;

    if (pngHandle != nullptr && SetClipboardData(pngFormat(), pngHandle) != nullptr)
        pngHandle = nullptr;

    CloseClipboard();

    const auto stored = dibHandle == nullptr;
    release();
    return stored;
}

Graphics::Image getImage()
{
    if (!hasImage() || !openClipboardWithRetry())
        return {};

    // Both copied out before decoding either, so the clipboard, which every
    // other application is locked out of while it is open, closes at once.
    const auto png = IsClipboardFormatAvailable(pngFormat())
                         ? readFormat(pngFormat())
                         : Graphics::ImageData {};
    const auto dib = readDib();

    CloseClipboard();

    if (!png.empty())
        if (auto image = Graphics::Image::decode(png))
            return image;

    return decodeDib(dib);
}

bool hasImage()
{
    return IsClipboardFormatAvailable(pngFormat())
           || IsClipboardFormatAvailable(CF_DIBV5)
           || IsClipboardFormatAvailable(CF_DIB);
}
} // namespace eacp::Clipboard
