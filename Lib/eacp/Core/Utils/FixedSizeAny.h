#pragma once

#include <cassert>
#include <cstddef>
#include <new>

namespace eacp
{
template <typename T>
struct InPlaceType
{
};

template <typename T>
inline constexpr auto inPlaceType = InPlaceType<T> {};

// One value of any type that fits in Size bytes at Alignment, stored inline:
// std::any without the heap, so a header can hold a member whose type it never
// names. Neither copyable nor movable, since what it holds may be neither.
template <std::size_t Size, std::size_t Alignment = alignof(std::max_align_t)>
class FixedSizeAny
{
public:
    FixedSizeAny() noexcept = default;

    template <typename T, typename... Args>
    explicit FixedSizeAny(InPlaceType<T>, Args&&... args)
    {
        emplace<T>(static_cast<Args&&>(args)...);
    }

    ~FixedSizeAny() { reset(); }

    FixedSizeAny(const FixedSizeAny&) = delete;
    FixedSizeAny& operator=(const FixedSizeAny&) = delete;

    template <typename T, typename... Args>
    T& emplace(Args&&... args)
    {
        static_assert(sizeof(T) <= Size, "FixedSizeAny: the type is too large");
        static_assert(alignof(T) <= Alignment,
                      "FixedSizeAny: the type is over-aligned");

        reset();
        auto* value =
            ::new (static_cast<void*>(storage)) T(static_cast<Args&&>(args)...);
        held = &Kind<T>::kind;
        return *value;
    }

    template <typename T>
    T& get() noexcept
    {
        assert(holds<T>());
        return *std::launder(reinterpret_cast<T*>(storage));
    }

    template <typename T>
    const T& get() const noexcept
    {
        assert(holds<T>());
        return *std::launder(reinterpret_cast<const T*>(storage));
    }

    template <typename T>
    bool holds() const noexcept
    {
        return held == &Kind<T>::kind;
    }

    bool hasValue() const noexcept { return held != nullptr; }

    void reset() noexcept
    {
        if (held == nullptr)
            return;

        auto* destroy = held->destroy;
        held = nullptr;
        destroy(storage);
    }

private:
    struct Ops
    {
        void (*destroy)(void*) noexcept;
    };

    // Writable, so no linker folds two types' entries into one address: the
    // address is the type's identity, with no RTTI.
    template <typename T>
    struct Kind
    {
        static void destroy(void* value) noexcept
        {
            std::launder(static_cast<T*>(value))->~T();
        }

        static inline Ops kind {&destroy};
    };

    alignas(Alignment) unsigned char storage[Size];
    Ops* held = nullptr;
};
} // namespace eacp
