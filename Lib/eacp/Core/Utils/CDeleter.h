#pragma once

#include <memory>

namespace eacp
{
// A stateless unique_ptr deleter calling a C library's free function.
template <auto Free>
struct CDeleter
{
    template <typename T>
    void operator()(T* object) const
    {
        Free(object);
    }
};

template <typename T, auto Free>
using CPtr = std::unique_ptr<T, CDeleter<Free>>;
} // namespace eacp
