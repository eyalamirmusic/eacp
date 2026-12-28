#pragma once

#include "Word.h"

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

// std::atomic_ref's relaxed operations with internal linkage, which the files of
// native kernels need of everything they call: a template of the standard
// library compiled there for AVX2 could be the copy baseline code runs.
namespace eacp::GPU::CpuCompute::Native
{
namespace
{
#if defined(_MSC_VER) && !defined(__clang__)

inline volatile long* asLong(Word* word)
{
    return static_cast<volatile long*>(static_cast<void*>(word));
}

inline Word loadRelaxed(Word* word)
{
    return static_cast<Word>(__iso_volatile_load32(
        static_cast<const volatile int*>(static_cast<void*>(word))));
}

inline void storeRelaxed(Word* word, Word value)
{
    __iso_volatile_store32(static_cast<volatile int*>(static_cast<void*>(word)),
                           static_cast<int>(value));
}

inline Word fetchAdd(Word* word, Word operand)
{
    return static_cast<Word>(
        _InterlockedExchangeAdd(asLong(word), static_cast<long>(operand)));
}

inline Word fetchAnd(Word* word, Word operand)
{
    return static_cast<Word>(
        _InterlockedAnd(asLong(word), static_cast<long>(operand)));
}

inline Word fetchOr(Word* word, Word operand)
{
    return static_cast<Word>(
        _InterlockedOr(asLong(word), static_cast<long>(operand)));
}

inline Word fetchXor(Word* word, Word operand)
{
    return static_cast<Word>(
        _InterlockedXor(asLong(word), static_cast<long>(operand)));
}

inline Word exchange(Word* word, Word operand)
{
    return static_cast<Word>(
        _InterlockedExchange(asLong(word), static_cast<long>(operand)));
}

#else

inline Word loadRelaxed(Word* word)
{
    return __atomic_load_n(word, __ATOMIC_RELAXED);
}

inline void storeRelaxed(Word* word, Word value)
{
    __atomic_store_n(word, value, __ATOMIC_RELAXED);
}

inline Word fetchAdd(Word* word, Word operand)
{
    return __atomic_fetch_add(word, operand, __ATOMIC_RELAXED);
}

inline Word fetchAnd(Word* word, Word operand)
{
    return __atomic_fetch_and(word, operand, __ATOMIC_RELAXED);
}

inline Word fetchOr(Word* word, Word operand)
{
    return __atomic_fetch_or(word, operand, __ATOMIC_RELAXED);
}

inline Word fetchXor(Word* word, Word operand)
{
    return __atomic_fetch_xor(word, operand, __ATOMIC_RELAXED);
}

inline Word exchange(Word* word, Word operand)
{
    return __atomic_exchange_n(word, operand, __ATOMIC_RELAXED);
}

#endif

inline Word fetchSub(Word* word, Word operand)
{
    return fetchAdd(word, Word {0} - operand);
}
} // namespace
} // namespace eacp::GPU::CpuCompute::Native
