#include "ImageCodec.h"
#include "ImageOps.h"
#include "../D2D-Windows.h"
#include <algorithm>

#include <objbase.h>
#include <wincodec.h>

namespace eacp::Graphics::detail
{
namespace
{
using Microsoft::WRL::ComPtr;

class ComScope
{
public:
    ComScope()
        : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED))
    {
    }

    ~ComScope()
    {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }

    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

    bool usable() const { return SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE; }

private:
    HRESULT hr;
};

ComPtr<IWICImagingFactory> createFactory()
{
    auto factory = ComPtr<IWICImagingFactory> {};
    CoCreateInstance(CLSID_WICImagingFactory,
                     nullptr,
                     CLSCTX_INPROC_SERVER,
                     IID_PPV_ARGS(&factory));
    return factory;
}

GUID containerFormat(ImageFormat format)
{
    return format == ImageFormat::png ? GUID_ContainerFormatPng
                                      : GUID_ContainerFormatJpeg;
}

WICPixelFormatGUID framePixelFormat(ImageFormat format)
{
    return format == ImageFormat::png ? GUID_WICPixelFormat32bppRGBA
                                      : GUID_WICPixelFormat24bppBGR;
}

ComPtr<IWICBitmapFrameDecode> openFirstFrame(IWICImagingFactory* factory,
                                             const std::uint8_t* data,
                                             int size,
                                             std::string& error)
{
    auto stream = ComPtr<IWICStream> {};
    if (FAILED(factory->CreateStream(&stream))
        || FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data),
                                               static_cast<DWORD>(size))))
    {
        error = "could not wrap image bytes";
        return {};
    }

    auto decoder = ComPtr<IWICBitmapDecoder> {};
    if (FAILED(factory->CreateDecoderFromStream(
            stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)))
    {
        error = "unrecognized image format";
        return {};
    }

    auto frame = ComPtr<IWICBitmapFrameDecode> {};
    if (FAILED(decoder->GetFrame(0, &frame)))
    {
        error = "could not read image frame";
        return {};
    }

    return frame;
}

ImageSize sizeOf(IWICBitmapSource* source)
{
    constexpr auto intMax = static_cast<UINT>((std::numeric_limits<int>::max)());
    auto width = UINT {0};
    auto height = UINT {0};
    if (FAILED(source->GetSize(&width, &height)) || width > intMax
        || height > intMax)
        return {};

    return {static_cast<int>(width), static_cast<int>(height)};
}

ComPtr<IWICFormatConverter> convertToRgba(IWICImagingFactory* factory,
                                          IWICBitmapSource* source)
{
    auto converter = ComPtr<IWICFormatConverter> {};
    if (FAILED(factory->CreateFormatConverter(&converter))
        || FAILED(converter->Initialize(source,
                                        GUID_WICPixelFormat32bppRGBA,
                                        WICBitmapDitherTypeNone,
                                        nullptr,
                                        0.0,
                                        WICBitmapPaletteTypeCustom)))
        return {};

    return converter;
}

bool isJpeg(const std::uint8_t* data, int size)
{
    return size >= 2 && data[0] == 0xFF && data[1] == 0xD8;
}

bool isPngWithoutInterlacing(const std::uint8_t* data, int size)
{
    constexpr auto interlaceMethodOffset = 28;
    return size > interlaceMethodOffset && data[0] == 0x89 && data[1] == 'P'
           && data[interlaceMethodOffset] == 0;
}

// The smallest size the JPEG codec itself decodes to that covers target; the
// frame's own size when it has none.
ImageSize
    nativeJpegSize(IWICBitmapFrameDecode* frame, ImageSize natural, ImageSize target)
{
    auto transform = ComPtr<IWICBitmapSourceTransform> {};
    if (FAILED(frame->QueryInterface(IID_PPV_ARGS(&transform))))
        return natural;

    for (auto divisor: {8, 4, 2})
    {
        if (natural.width / divisor < target.width
            || natural.height / divisor < target.height)
            continue;

        auto width = static_cast<UINT>((natural.width + divisor - 1) / divisor);
        auto height = static_cast<UINT>((natural.height + divisor - 1) / divisor);
        if (FAILED(transform->GetClosestSize(&width, &height)))
            return natural;

        auto closest = ImageSize {static_cast<int>(width), static_cast<int>(height)};
        if (closest.width >= target.width && closest.height >= target.height
            && closest.width < natural.width)
            return closest;
    }

    return natural;
}

ComPtr<IWICBitmapSource> scaleJpegNatively(IWICImagingFactory* factory,
                                           IWICBitmapFrameDecode* frame,
                                           ImageSize natural,
                                           ImageSize target)
{
    auto native = nativeJpegSize(frame, natural, target);
    auto scaler = ComPtr<IWICBitmapScaler> {};
    if (native == natural || FAILED(factory->CreateBitmapScaler(&scaler))
        || FAILED(scaler->Initialize(frame,
                                     static_cast<UINT>(native.width),
                                     static_cast<UINT>(native.height),
                                     WICBitmapInterpolationModeFant)))
        return frame;

    return scaler;
}

// Holds rowsPerRead full-width rows at a time.
Image downscaleInStrips(IWICBitmapSource* rgbaSource,
                        ImageSize target,
                        int rowsPerRead,
                        std::string& error)
{
    auto source = sizeOf(rgbaSource);
    auto stride = source.width * 4;
    auto strip = ImageData(stride * std::min(rowsPerRead, source.height));
    auto downscaler = AreaDownscaler {source, target};

    for (auto y = 0; y < source.height; y += rowsPerRead)
    {
        auto rows = std::min(rowsPerRead, source.height - y);
        auto area = WICRect {0, y, source.width, rows};
        if (FAILED(rgbaSource->CopyPixels(&area,
                                          static_cast<UINT>(stride),
                                          static_cast<UINT>(stride * rows),
                                          strip.data())))
        {
            error = "could not read decoded pixels";
            return {};
        }

        for (auto row = 0; row < rows; ++row)
            downscaler.addRow(strip.data() + static_cast<std::size_t>(row) * stride);
    }

    return downscaler.finish();
}
} // namespace

Image decodeImageBytes(const std::uint8_t* data,
                       int size,
                       ImageSize minimumStoredSize,
                       std::string& error)
{
    if (data == nullptr || size <= 0)
    {
        error = "empty image data";
        return {};
    }

    auto com = ComScope {};
    if (!com.usable())
    {
        error = "COM initialization failed";
        return {};
    }

    auto factory = createFactory();
    if (!factory)
    {
        error = "could not create WIC factory";
        return {};
    }

    auto frame = openFirstFrame(factory.Get(), data, size, error);
    if (!frame)
        return {};

    auto natural = sizeOf(frame.Get());
    if (!natural.isValid())
    {
        error = "decoded image has no usable dimensions";
        return {};
    }

    if (!isValidImageSize(natural.width, natural.height))
    {
        error = "decoded image is too large";
        return {};
    }

    auto target = coveringImageSize(natural, minimumStoredSize);
    auto isReduced = target != natural;
    auto source = ComPtr<IWICBitmapSource> {frame};
    if (isReduced && isJpeg(data, size))
        source = scaleJpegNatively(factory.Get(), frame.Get(), natural, target);

    auto converter = convertToRgba(factory.Get(), source.Get());
    if (!converter)
    {
        error = "could not convert image to RGBA";
        return {};
    }

    if (isReduced)
    {
        constexpr auto rowsPerStrip = 64;
        auto decodesInRowOrder =
            isJpeg(data, size) || isPngWithoutInterlacing(data, size);
        return downscaleInStrips(converter.Get(),
                                 target,
                                 decodesInRowOrder ? rowsPerStrip : natural.height,
                                 error);
    }

    auto rgba = ImageData(natural.width * natural.height * 4);
    if (FAILED(converter->CopyPixels(nullptr,
                                     static_cast<UINT>(natural.width) * 4,
                                     static_cast<UINT>(rgba.size()),
                                     rgba.data())))
    {
        error = "could not read decoded pixels";
        return {};
    }

    return Image(natural.width, natural.height, std::move(rgba));
}

ImageSize encodedImageSize(const std::uint8_t* data, int size)
{
    auto com = ComScope {};
    if (!com.usable())
        return {};

    auto factory = createFactory();
    if (!factory)
        return {};

    auto ignored = std::string {};
    auto frame = openFirstFrame(factory.Get(), data, size, ignored);
    return frame ? sizeOf(frame.Get()) : ImageSize {};
}

ImageOrientation encodedImageOrientation(const std::uint8_t* data, int size)
{
    return readJpegOrientation(data, size);
}

ImageData encodeImageBytes(const std::uint8_t* rgba,
                           int width,
                           int height,
                           ImageFormat format,
                           float quality,
                           std::string& error)
{
    auto com = ComScope {};
    if (!com.usable())
    {
        error = "COM initialization failed";
        return {};
    }

    auto factory = createFactory();
    if (!factory)
    {
        error = "could not create WIC factory";
        return {};
    }

    auto byteCount = static_cast<UINT>(width) * static_cast<UINT>(height) * 4;
    auto source = ComPtr<IWICBitmap> {};
    if (FAILED(factory->CreateBitmapFromMemory(static_cast<UINT>(width),
                                               static_cast<UINT>(height),
                                               GUID_WICPixelFormat32bppRGBA,
                                               static_cast<UINT>(width) * 4,
                                               byteCount,
                                               const_cast<BYTE*>(rgba),
                                               &source)))
    {
        error = "could not wrap pixel buffer";
        return {};
    }

    auto stream = ComPtr<IStream> {};
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)))
    {
        error = "could not allocate output stream";
        return {};
    }

    auto encoder = ComPtr<IWICBitmapEncoder> {};
    if (FAILED(factory->CreateEncoder(containerFormat(format), nullptr, &encoder))
        || FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)))
    {
        error = "could not create image encoder";
        return {};
    }

    auto frame = ComPtr<IWICBitmapFrameEncode> {};
    auto options = ComPtr<IPropertyBag2> {};
    if (FAILED(encoder->CreateNewFrame(&frame, &options)))
    {
        error = "could not create encoder frame";
        return {};
    }

    if (format == ImageFormat::jpeg)
    {
        auto property = PROPBAG2 {};
        property.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        auto value = VARIANT {};
        VariantInit(&value);
        value.vt = VT_R4;
        value.fltVal = std::clamp(quality, 0.f, 1.f);
        options->Write(1, &property, &value);
    }

    auto framePixels = framePixelFormat(format);
    if (FAILED(frame->Initialize(options.Get()))
        || FAILED(
            frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height)))
        || FAILED(frame->SetPixelFormat(&framePixels)))
    {
        error = "could not configure encoder frame";
        return {};
    }

    if (FAILED(frame->WriteSource(source.Get(), nullptr)) || FAILED(frame->Commit())
        || FAILED(encoder->Commit()))
    {
        error = "image encoding failed";
        return {};
    }

    auto info = STATSTG {};
    if (FAILED(stream->Stat(&info, STATFLAG_NONAME)))
    {
        error = "could not read encoded bytes";
        return {};
    }

    auto fileSize = info.cbSize.QuadPart;
    if (fileSize > static_cast<ULONGLONG>(std::numeric_limits<int>::max()))
    {
        error = "encoded image is too large";
        return {};
    }

    auto length = static_cast<int>(fileSize);
    auto bytes = ImageData(length);

    auto origin = LARGE_INTEGER {};
    auto read = ULONG {0};
    if (FAILED(stream->Seek(origin, STREAM_SEEK_SET, nullptr))
        || FAILED(stream->Read(bytes.data(), static_cast<ULONG>(length), &read))
        || static_cast<int>(read) != length)
    {
        error = "could not read encoded bytes";
        return {};
    }

    return bytes;
}

} // namespace eacp::Graphics::detail
