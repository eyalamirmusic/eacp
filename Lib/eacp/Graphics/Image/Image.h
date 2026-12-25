#pragma once

#include "../Common.h"

#include "../Primitives/Primitives.h"
#include "ImageOrientation.h"

#include <eacp/Core/Utils/FilePath.h>

#include <memory>

namespace eacp::Graphics
{

// Tightly packed 8-bit RGBA, straight alpha, no row padding.
using ImageData = Vector<std::uint8_t>;

enum class ImageFormat
{
    png,
    jpeg
};

// In pixels.
struct ImageSize
{
    int width = 0;
    int height = 0;

    bool isValid() const { return width > 0 && height > 0; }
    bool operator==(const ImageSize&) const = default;
};

// The smallest size covering `minimum` at natural's aspect ratio, never larger
// than natural. The side that decides the scale is exactly the minimum and the
// other is rounded up, so 1890x1843 covering 48x47 is 49x47. A side of 0 or
// less asks for nothing; when both do, the result is natural.
ImageSize coveringImageSize(ImageSize natural, ImageSize minimum);

struct ImageDecodeOptions
{
    bool applyOrientation = true;

    // No colour management and no premultiplied round trip: for data textures
    // such as normal maps. Identical bytes on every platform.
    bool rawData = false;

    // Decodes to exactly coveringImageSize(Image::readSize(), minimumSize),
    // averaging the pixels each result pixel covers; full size by default.
    ImageSize minimumSize {};
};

// Width * height * 4 bytes of RGBA, top-left origin, straight alpha. Copies
// share one buffer and detach on write; copies may be read from any thread, but
// one Image must not be written while another thread uses it.
class Image
{
public:
    Image() = default;

    // Transparent black.
    Image(int widthToUse, int heightToUse);

    // Throws std::invalid_argument unless pixels.size() == width * height * 4.
    Image(int widthToUse, int heightToUse, ImageData pixelsToUse);

    // PNG or JPEG, turned upright by its EXIF orientation. Failure returns an
    // invalid image and sets *error when given.
    static Image
        decode(const std::uint8_t* data, int size, std::string* error = nullptr);
    static Image decode(const ImageData& bytes, std::string* error = nullptr);
    static Image decode(const std::uint8_t* data,
                        int size,
                        const ImageDecodeOptions& options,
                        std::string* error = nullptr);
    static Image decode(const ImageData& bytes,
                        const ImageDecodeOptions& options,
                        std::string* error = nullptr);

    static Image load(const FilePath& path, std::string* error = nullptr);
    static Image load(const FilePath& path,
                      const ImageDecodeOptions& options,
                      std::string* error = nullptr);

    // The size a full decode with these options has, read without decoding the
    // pixels: minimumSize is ignored. Invalid when the header cannot be read.
    static ImageSize readSize(const std::uint8_t* data,
                              int size,
                              const ImageDecodeOptions& options = {});
    static ImageSize readSize(const ImageData& bytes,
                              const ImageDecodeOptions& options = {});

    // Without decoding the pixels; normal when the bytes declare none.
    static ImageOrientation readOrientation(const std::uint8_t* data, int size);
    static ImageOrientation readOrientation(const ImageData& bytes);

    bool isValid() const;
    bool isEmpty() const;

    explicit operator bool() const;

    int width() const;
    int height() const;
    const ImageData& pixels() const;

    // Out of range reads transparent black and ignores writes.
    Color at(int x, int y) const;
    void set(int x, int y, const Color& color);

    // Uninitialised width * height * 4 bytes the caller must fill in full,
    // reusing the buffer when unshared and the same size. nullptr for a
    // non-positive or oversized size.
    std::uint8_t* prepareForOverwrite(int width, int height);

    // quality is 0..1, JPEG only. Throws std::runtime_error on an invalid image
    // or codec failure.
    ImageData encode(ImageFormat format, float quality = 0.9f) const;
    ImageData toPng() const;
    ImageData toJpeg(float quality = 0.9f) const;

    // Format from the extension (.png, .jpg, .jpeg). Creates parent directories;
    // throws on an unknown extension or IO failure.
    void save(const FilePath& path) const;
    void save(const FilePath& path, ImageFormat format, float quality = 0.9f) const;

    bool equals(const Image& other) const;
    bool operator==(const Image& other) const;
    bool operator!=(const Image& other) const;

    // Identity of the shared buffer, for caches. Weak: holding it keeps nothing
    // alive and causes no detach; lock it only to read the address.
    std::weak_ptr<const void> pixelBuffer() const;

    // Bumped by in-place writes, including when prepareForOverwrite() is
    // called: fill that buffer before handing the image to a cache.
    std::uint64_t pixelGeneration() const;

private:
    struct Buffer
    {
        ImageData pixels;
        std::uint64_t generation = 0;
    };

    ImageData& writablePixels();

    int w = 0;
    int h = 0;
    std::shared_ptr<Buffer> rgba;
};

} // namespace eacp::Graphics
