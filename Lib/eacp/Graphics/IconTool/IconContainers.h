#pragma once

#include "../Common.h"

#include "../Image/Image.h"

namespace eacp::Graphics::Icons
{

// A size*size RGBA copy.
Image downscaleTo(const Image& src, int size);

void writeIcns(const Image& src, const FilePath& out);

void writeIco(const Image& src, const FilePath& out);

// An .appiconset directory: the marketing PNG and Contents.json.
void writeIconset(const Image& src, const FilePath& outDir);

} // namespace eacp::Graphics::Icons
