#pragma once

#include <functional>

// Names in full ("android.permission.CAMERA"); each must also be in the
// manifest (eacp_add_app's PERMISSIONS).
namespace eacp::Android
{
bool hasPermission(const char* permission);

// Answers once, on the main thread, after the activity resumes.
void requestPermission(const char* permission,
                       const std::function<void(bool)>& onResult);

namespace Detail
{
void permissionsActivityPaused();
void permissionsActivityResumed();
} // namespace Detail
} // namespace eacp::Android
