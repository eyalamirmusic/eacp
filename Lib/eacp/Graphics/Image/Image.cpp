#include "Image.h"
#include <eacp/Core/Utils/File.h>
#include <eacp/Core/Utils/Files.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "ImageCodec.h"
#include "ImageOps.h"

namespace eacp::Graphics
{

namespace
{
// -1 when negative or when the count overflows an int.
int byteCountFor(int width, int height)
{
    if (width < 0 || height < 0)
        return -1;

    if (width == 0 || height == 0)
        return 0;

    return isValidImageSize(width, height) ? width * height * 4 : -1;
}

int validatedByteCount(int width, int height)
{
    auto bytes = byteCountFor(width, height);
    if (bytes < 0)
        throw std::invalid_argument(
            "Image: dimensions are negative or exceed the maximum buffer size");

    return bytes;
}

ImageFormat formatFromExtension(const FilePath& path)
{
    auto ext = Strings::toLower(path.extension());
    if (ext == ".png")
        return ImageFormat::png;
    if (ext == ".jpg" || ext == ".jpeg")
        return ImageFormat::jpeg;

    throw std::runtime_error("Image::save: cannot infer format from extension '"
                             + ext + "' (supported: .png, .jpg, .jpeg)");
}

const ImageData& emptyPixels()
{
    static const auto empty = ImageData {};
    return empty;
}

ImageData readFileBytes(const FilePath& path, std::string& error)
{
    auto file = File {path};
    if (!file.openForRead())
    {
        error = "cannot open '" + path.str() + "'";
        return {};
    }

    auto size = file.size();
    if (size > static_cast<std::uint64_t>(std::numeric_limits<int>::max()))
    {
        error = "'" + path.str() + "' is too large to load";
        return {};
    }

    auto bytes = ImageData(static_cast<int>(size));
    auto got = file.read(0, bytes);
    if (static_cast<std::uint64_t>(got) != size)
    {
        error = "failed to read '" + path.str() + "'";
        return {};
    }

    return bytes;
}

ImageSize orientedSize(ImageSize size, ImageOrientation orientation)
{
    return swapsDimensions(orientation) ? ImageSize {size.height, size.width} : size;
}
} // namespace

ImageSize coveringImageSize(ImageSize natural, ImageSize minimum)
{
    auto asksForNothing = minimum.width <= 0 && minimum.height <= 0;
    if (!natural.isValid() || asksForNothing || minimum.width >= natural.width
        || minimum.height >= natural.height)
        return natural;

    auto naturalWidth = std::int64_t {natural.width};
    auto naturalHeight = std::int64_t {natural.height};
    auto roundedUp = [](std::int64_t numerator, std::int64_t denominator)
    { return static_cast<int>((numerator + denominator - 1) / denominator); };

    if (std::max(minimum.width, 0) * naturalHeight
        >= std::max(minimum.height, 0) * naturalWidth)
        return {minimum.width,
                roundedUp(minimum.width * naturalHeight, naturalWidth)};

    return {roundedUp(minimum.height * naturalWidth, naturalHeight), minimum.height};
}

Image::Image(int widthToUse, int heightToUse)
    : w(widthToUse)
    , h(heightToUse)
    , rgba(std::make_shared<Buffer>(
          Buffer {ImageData(validatedByteCount(widthToUse, heightToUse))}))
{
}

Image::Image(int widthToUse, int heightToUse, ImageData pixelsToUse)
    : w(widthToUse)
    , h(heightToUse)
    , rgba(std::make_shared<Buffer>(Buffer {std::move(pixelsToUse)}))
{
    if (rgba->pixels.size() != validatedByteCount(w, h))
        throw std::invalid_argument("Image: pixel buffer size does not match "
                                    "width * height * 4");
}

Image Image::decode(const std::uint8_t* data, int size, std::string* error)
{
    return decode(data, size, ImageDecodeOptions {}, error);
}

Image Image::decode(const ImageData& bytes, std::string* error)
{
    return decode(bytes.data(), bytes.size(), ImageDecodeOptions {}, error);
}

Image Image::decode(const std::uint8_t* data,
                    int size,
                    const ImageDecodeOptions& options,
                    std::string* error)
{
    auto err = std::string {};
    auto orientation = options.applyOrientation ? readOrientation(data, size)
                                                : ImageOrientation::normal;
    auto minimum = orientedSize(options.minimumSize, orientation);
    auto image =
        options.rawData
            ? detail::decodeImageBytesWithStb(
                  data, size, minimum, detail::AreaAverage::independentChannels, err)
            : detail::decodeImageBytes(data, size, minimum, err);
    if (!image)
    {
        if (error != nullptr)
            *error = err;

        return image;
    }

    return applyOrientation(image, orientation);
}

Image Image::decode(const ImageData& bytes,
                    const ImageDecodeOptions& options,
                    std::string* error)
{
    return decode(bytes.data(), bytes.size(), options, error);
}

ImageSize Image::readSize(const std::uint8_t* data,
                          int size,
                          const ImageDecodeOptions& options)
{
    if (data == nullptr || size <= 0)
        return {};

    auto stored = options.rawData ? detail::encodedImageSizeWithStb(data, size)
                                  : detail::encodedImageSize(data, size);

    return options.applyOrientation
               ? orientedSize(stored, readOrientation(data, size))
               : stored;
}

ImageSize Image::readSize(const ImageData& bytes, const ImageDecodeOptions& options)
{
    return readSize(bytes.data(), bytes.size(), options);
}

ImageOrientation Image::readOrientation(const std::uint8_t* data, int size)
{
    if (data == nullptr || size <= 0)
        return ImageOrientation::normal;

    return detail::encodedImageOrientation(data, size);
}

ImageOrientation Image::readOrientation(const ImageData& bytes)
{
    return readOrientation(bytes.data(), bytes.size());
}

Image Image::load(const FilePath& path, std::string* error)
{
    return load(path, ImageDecodeOptions {}, error);
}

Image Image::load(const FilePath& path,
                  const ImageDecodeOptions& options,
                  std::string* error)
{
    auto err = std::string {};
    auto bytes = readFileBytes(path, err);
    if (!err.empty())
    {
        if (error != nullptr)
            *error = err;
        return {};
    }

    return decode(bytes, options, error);
}

bool Image::isValid() const
{
    auto bytes = byteCountFor(w, h);
    return bytes > 0 && pixels().size() == bytes;
}

bool Image::isEmpty() const
{
    return pixels().empty();
}

Image::operator bool() const
{
    return isValid();
}

int Image::width() const
{
    return w;
}

int Image::height() const
{
    return h;
}

const ImageData& Image::pixels() const
{
    return rgba != nullptr ? rgba->pixels : emptyPixels();
}

ImageData& Image::writablePixels()
{
    if (rgba.use_count() > 1)
        rgba = std::make_shared<Buffer>(Buffer {rgba->pixels});

    ++rgba->generation;
    return rgba->pixels;
}

Color Image::at(int x, int y) const
{
    if (x < 0 || y < 0 || x >= w || y >= h || rgba == nullptr)
        return {0.f, 0.f, 0.f, 0.f};

    auto i = (y * w + x) * 4;
    const auto* p = pixels().data();
    return {static_cast<float>(p[i]) / 255.f,
            static_cast<float>(p[i + 1]) / 255.f,
            static_cast<float>(p[i + 2]) / 255.f,
            static_cast<float>(p[i + 3]) / 255.f};
}

void Image::set(int x, int y, const Color& color)
{
    if (x < 0 || y < 0 || x >= w || y >= h || rgba == nullptr)
        return;

    auto i = (y * w + x) * 4;
    auto* p = writablePixels().data();
    p[i] = unitToByte(color.r);
    p[i + 1] = unitToByte(color.g);
    p[i + 2] = unitToByte(color.b);
    p[i + 3] = unitToByte(color.a);
}

std::uint8_t* Image::prepareForOverwrite(int width, int height)
{
    auto bytes = byteCountFor(width, height);
    if (bytes <= 0)
    {
        w = 0;
        h = 0;
        rgba.reset();
        return nullptr;
    }

    w = width;
    h = height;

    if (rgba == nullptr || rgba.use_count() > 1)
        rgba = std::make_shared<Buffer>(Buffer {ImageData(bytes)});
    else if (rgba->pixels.size() != bytes)
        rgba->pixels.resize(bytes);

    ++rgba->generation;
    return rgba->pixels.data();
}

ImageData Image::encode(ImageFormat format, float quality) const
{
    if (!isValid())
        throw std::runtime_error("Image::encode: image is empty or invalid");

    auto error = std::string {};
    auto bytes =
        detail::encodeImageBytes(pixels().data(), w, h, format, quality, error);
    if (!error.empty() || bytes.empty())
        throw std::runtime_error("Image::encode: "
                                 + (error.empty() ? "encoding failed" : error));

    return bytes;
}

ImageData Image::toPng() const
{
    return encode(ImageFormat::png);
}

ImageData Image::toJpeg(float quality) const
{
    return encode(ImageFormat::jpeg, quality);
}

void Image::save(const FilePath& path) const
{
    save(path, formatFromExtension(path));
}

void Image::save(const FilePath& path, ImageFormat format, float quality) const
{
    auto bytes = encode(format, quality);
    Files::writeFile(path, bytes);
}

bool Image::equals(const Image& other) const
{
    if (w != other.w || h != other.h)
        return false;

    return rgba == other.rgba || pixels() == other.pixels();
}

std::weak_ptr<const void> Image::pixelBuffer() const
{
    return rgba;
}

std::uint64_t Image::pixelGeneration() const
{
    return rgba != nullptr ? rgba->generation : 0;
}

bool Image::operator==(const Image& other) const
{
    return equals(other);
}

bool Image::operator!=(const Image& other) const
{
    return !equals(other);
}

} // namespace eacp::Graphics
