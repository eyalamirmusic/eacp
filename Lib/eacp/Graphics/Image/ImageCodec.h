#pragma once

#include "Image.h"

namespace eacp::Graphics::detail
{

// Each platform's codec. Failure returns an invalid image and sets error.
Image decodeImageBytes(const std::uint8_t* data, int size, std::string& error);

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
                              std::string& error);

ImageData encodeImageBytesWithStb(const std::uint8_t* rgba,
                                  int width,
                                  int height,
                                  ImageFormat format,
                                  float quality,
                                  std::string& error);

} // namespace eacp::Graphics::detail
