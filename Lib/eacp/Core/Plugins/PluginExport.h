#pragma once

// Only C types may cross an EACP_PLUGIN_EXPORT function: host and plugin each
// link their own eacp.

#ifdef __cplusplus
#define EACP_PLUGIN_EXTERN_C extern "C"
#else
#define EACP_PLUGIN_EXTERN_C
#endif

#ifdef _WIN32
#define EACP_PLUGIN_EXPORT EACP_PLUGIN_EXTERN_C __declspec(dllexport)
#ifdef EACP_HOT_RELOAD_MODULE
#define EACP_HOT_RELOAD_EXPORT EACP_PLUGIN_EXTERN_C __declspec(dllexport)
#else
#define EACP_HOT_RELOAD_EXPORT EACP_PLUGIN_EXTERN_C
#endif
#else
#define EACP_PLUGIN_EXPORT                                                          \
    EACP_PLUGIN_EXTERN_C __attribute__((visibility("default")))
#define EACP_HOT_RELOAD_EXPORT                                                      \
    EACP_PLUGIN_EXTERN_C __attribute__((visibility("default")))
#endif
