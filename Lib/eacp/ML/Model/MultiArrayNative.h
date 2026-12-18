#pragma once

#import <CoreML/CoreML.h>

#include "MultiArray.h"

namespace eacp::ML
{
Shape toShape(NSArray<NSNumber*>* dimensions);

bool toDType(MLMultiArrayDataType dataType, DType& type);

MLMultiArray* nativeArray(const MultiArray& array);

MultiArray adoptOutput(MLMultiArray* output);
} // namespace eacp::ML
