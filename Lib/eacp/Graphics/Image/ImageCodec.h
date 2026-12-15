#pragma once

#include "Image.h"

// Internal seam between the cross-platform Image logic (Image.cpp) and
// the per-platform codecs (Image-Apple.mm, Image-Windows.cpp,
// Image-Android.cpp, and Image-Linux.cpp over stb). Not part of the public
// Graphics surface. stb's own implementation is compiled in ImageStb.cpp alone.
namespace eacp::Graphics::detail
{

// Decode PNG/JPEG bytes into a straight-alpha 8-bit RGBA Image. On
// malformed or unsupported input returns an invalid image (see
// Image::operator bool) and sets error.
Image decodeImageBytes(const std::uint8_t* data, int size, std::string& error);

// The orientation the encoded bytes declare, which decodeImageBytes leaves
// unapplied: Image::decode turns the pixels upright by it. A codec that reads
// metadata itself asks it (ImageIO also sees HEIC and TIFF); the others read
// a JPEG's EXIF block through readJpegOrientation.
ImageOrientation encodedImageOrientation(const std::uint8_t* data, int size);

// Encode tightly packed straight-alpha 8-bit RGBA to PNG/JPEG bytes.
// Returns an empty buffer and sets error on failure.
ImageData encodeImageBytes(const std::uint8_t* rgba,
                           int width,
                           int height,
                           ImageFormat format,
                           float quality,
                           std::string& error);

// The shared stb codec (ImageStb.cpp), built on every platform: desktop Linux
// and the web use it as their codec, and every platform decodes through it
// when asked for raw data (ImageDecodeOptions::rawData), so those bytes are
// the same everywhere.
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
