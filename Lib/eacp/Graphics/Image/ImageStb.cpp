#include "ImageCodec.h"
#include "ImageOps.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace eacp::Graphics::detail
{
namespace
{
struct DecodedPixels
{
    explicit DecodedPixels(stbi_uc* pixelsToUse)
        : pixels(pixelsToUse)
    {
    }

    ~DecodedPixels() { stbi_image_free(pixels); }

    DecodedPixels(const DecodedPixels&) = delete;
    DecodedPixels& operator=(const DecodedPixels&) = delete;

    stbi_uc* pixels;
};

void appendEncodedBytes(void* context, void* data, int size)
{
    auto& bytes = *static_cast<std::vector<std::uint8_t>*>(context);
    auto* first = static_cast<const std::uint8_t*>(data);
    bytes.insert(bytes.end(), first, first + size);
}

int toJpegQuality(float quality)
{
    return std::clamp(static_cast<int>(std::lround(quality * 100.f)), 1, 100);
}
} // namespace

ImageSize encodedImageSizeWithStb(const std::uint8_t* data, int size)
{
    auto natural = ImageSize {};
    auto channels = 0;
    if (stbi_info_from_memory(data, size, &natural.width, &natural.height, &channels)
        == 0)
        return {};

    return natural;
}

Image decodeImageBytesWithStb(const std::uint8_t* data,
                              int size,
                              ImageSize minimumStoredSize,
                              AreaAverage average,
                              std::string& error)
{
    if (data == nullptr || size <= 0)
    {
        error = "empty image data";
        return {};
    }

    auto width = 0;
    auto height = 0;
    auto channels = 0;
    auto decoded = DecodedPixels {
        stbi_load_from_memory(data, size, &width, &height, &channels, 4)};

    if (decoded.pixels == nullptr)
    {
        error = std::string {"could not decode image: "} + stbi_failure_reason();
        return {};
    }

    if (!isValidImageSize(width, height))
    {
        error = "decoded image is too large";
        return {};
    }

    auto natural = ImageSize {width, height};
    auto target = coveringImageSize(natural, minimumStoredSize);
    if (target != natural)
        return downscaleByArea(decoded.pixels,
                               static_cast<std::size_t>(width) * 4,
                               natural,
                               target,
                               average);

    auto rgba = ImageData(width * height * 4);
    std::memcpy(rgba.data(), decoded.pixels, static_cast<std::size_t>(rgba.size()));
    return Image(width, height, std::move(rgba));
}

ImageData encodeImageBytesWithStb(const std::uint8_t* rgba,
                                  int width,
                                  int height,
                                  ImageFormat format,
                                  float quality,
                                  std::string& error)
{
    if (rgba == nullptr || !isValidImageSize(width, height))
    {
        error = "nothing to encode";
        return {};
    }

    auto encoded = std::vector<std::uint8_t> {};
    auto written =
        format == ImageFormat::png
            ? stbi_write_png_to_func(
                  appendEncodedBytes, &encoded, width, height, 4, rgba, width * 4)
            : stbi_write_jpg_to_func(appendEncodedBytes,
                                     &encoded,
                                     width,
                                     height,
                                     4,
                                     rgba,
                                     toJpegQuality(quality));

    if (written == 0 || encoded.empty())
    {
        error = "image encoding failed";
        return {};
    }

    if (encoded.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
    {
        error = "encoded image is too large";
        return {};
    }

    auto bytes = ImageData(static_cast<int>(encoded.size()));
    std::memcpy(bytes.data(), encoded.data(), encoded.size());
    return bytes;
}
} // namespace eacp::Graphics::detail
