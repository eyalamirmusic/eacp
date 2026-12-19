#pragma once

#include "../Graph/Tensor.h"

namespace eacp::GPU
{
class Buffer;
}

namespace eacp::ML
{
// Copies share storage. rows() rows of columns() elements, rowStride() bytes
// apart.
class MultiArray
{
public:
    MultiArray();

    // Zeroed; invalid for an empty shape or a dimension that is not positive.
    static MultiArray create(const Shape& shape, DType type);

    bool isValid() const;
    bool isSurfaceBacked() const;

    const Shape& shape() const;
    DType type() const;

    int elementCount() const;
    int rows() const;
    int columns() const;
    int elementSize() const;

    size_t rowStride() const;
    size_t byteCount() const;

    Vector<float> toFloats() const;

    // Truncates for int32. Elements past values.size() are left as they were.
    void fromFloats(Span<const float> values);

    // A copy from a buffer waits for the GPU work that wrote it.
    void copyTo(GPU::Buffer& buffer, DType bufferType = DType::float32) const;
    void copyFrom(const GPU::Buffer& buffer, DType bufferType = DType::float32);

    // offset in bytes. Copies nothing when the stride is shorter than a row or
    // the rows overrun the buffer.
    void copyTo(GPU::Buffer& buffer,
                int offset,
                size_t bufferRowStride,
                DType bufferType = DType::float32) const;
    void copyFrom(const GPU::Buffer& buffer,
                  int offset,
                  size_t bufferRowStride,
                  DType bufferType = DType::float32);

    // other must have the same element count.
    void copyFrom(const MultiArray& other);

    // Copies nothing unless both have the same columns and both ranges fit.
    void copyRows(const MultiArray& source,
                  int sourceRow,
                  int destinationRow,
                  int rowCount);

    struct Native;

    std::shared_ptr<Native> native() const;
    explicit MultiArray(const std::shared_ptr<Native>& nativeToUse);

private:
    std::shared_ptr<Native> impl;
};
} // namespace eacp::ML
