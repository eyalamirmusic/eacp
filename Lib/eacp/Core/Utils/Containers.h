#pragma once

// Include this rather than the individual ea_data_structures headers.

#include <ea_data_structures/Pointers/OwningPointer.h>
#include <ea_data_structures/Structures/Array.h>
#include <ea_data_structures/Structures/OwnedVector.h>
#include <ea_data_structures/Structures/Span.h>
#include <ea_data_structures/Structures/Vector.h>

namespace eacp
{
using EA::Array;
using EA::makeOwned;
using EA::OwnedVector;
using EA::OwningPointer;
using EA::Span;
using EA::Vector;
} // namespace eacp
