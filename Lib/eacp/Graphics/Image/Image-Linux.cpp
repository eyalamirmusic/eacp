#include "ImageCodec.h"

namespace eacp::Graphics::detail
{
Image decodeImageBytes(const std::uint8_t* data,
                       int size,
                       ImageSize minimumStoredSize,
                       std::string& error)
{
    return decodeImageBytesWithStb(
        data, size, minimumStoredSize, AreaAverage::premultiplied, error);
}

ImageSize encodedImageSize(const std::uint8_t* data, int size)
{
    return encodedImageSizeWithStb(data, size);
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
    return encodeImageBytesWithStb(rgba, width, height, format, quality, error);
}
} // namespace eacp::Graphics::detail
