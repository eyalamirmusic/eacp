#pragma once

#include "PluginExport.h"

// `address` must be a plain call into the library returning
// Plugins::getCurrentModuleAddress(): Docs/Build.md, "Who owns the process".

#ifndef EACP_CLAIM_COPY_LINKED
#define EACP_CLAIM_COPY_LINKED 0
#endif

#ifdef _WIN32
#define EACP_CLAIM_COPY_EXPORT __declspec(dllexport)
#else
#define EACP_CLAIM_COPY_EXPORT __attribute__((visibility("default"), used))
#endif

#define EACP_CLAIM_COPY(expression)                                                 \
    EACP_PLUGIN_EXTERN_C EACP_CLAIM_COPY_EXPORT const void* eacpClaimedCopy()       \
    {                                                                               \
        return (expression);                                                        \
    }                                                                               \
    static_assert(EACP_CLAIM_COPY_LINKED,                                           \
                  "EACP_CLAIM_COPY needs eacp_claim_copy(<target>) in CMake, "      \
                  "or the claim is not exported from the executable")
