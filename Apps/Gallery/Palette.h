#pragma once

#include <eacp/Graphics/Primitives/Primitives.h>

namespace eacp::Gallery
{
// Eight bright colours that read apart on a dark background, for telling
// things apart by an index: a finger by its id, a player by its slot. Any int
// is a colour, negative ones included, wrapping around the eight.
Graphics::Color paletteColour(int index);
} // namespace eacp::Gallery
