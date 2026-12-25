#pragma once

#include "AreaDownscaler.h"

namespace eacp::Graphics::detail
{

// Each platform's codec. Failure returns an invalid image and sets error. The
// result is coveringImageSize(encodedImageSize(), minimumStoredSize).
Image decodeImageBytes(const std::uint8_t* data,
                       int size,
                       ImageSize minimumStoredSize,
                       std::string& error);

// Before orientation; invalid when the header cannot be read.
ImageSize encodedImageSize(const std::uint8_t* data, int size);

// Left unapplied by decodeImageBytes.
ImageOrientation encodedImageOrientation(const std::uint8_t* data, int size);

// Failure returns an empty buffer and sets error.
ImageData encodeImageBytes(const std::uint8_t* rgba,
                           int width,
                           int height,
                           ImageFormat format,
                           float quality,
                           std::string& error);

Image decodeImageBytesWithStb(const std::uint8_t* data,
                              int size,
                              ImageSize minimumStoredSize,
                              AreaAverage average,
                              std::string& error);

ImageSize encodedImageSizeWithStb(const std::uint8_t* data, int size);

ImageData encodeImageBytesWithStb(const std::uint8_t* rgba,
                                  int width,
                                  int height,
                                  ImageFormat format,
                                  float quality,
                                  std::string& error);

} // namespace eacp::Graphics::detail
