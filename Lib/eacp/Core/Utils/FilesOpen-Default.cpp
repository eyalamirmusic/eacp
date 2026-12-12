#include "FilesPlatform.h"

// iOS, Android and the web: an app's files live in its own sandbox (an
// in-memory one on the web), and there is no file manager the system would
// show them in, so there is nothing to hand them to.
namespace eacp::Detail
{
bool openWithSystem(const FilePath& /*target*/)
{
    return false;
}

bool revealInFileManager(const FilePath& /*target*/)
{
    return false;
}

// Their Apps::openExternalURL goes through UIApplication, an ACTION_VIEW
// intent and window.open in App-iOS.mm, App-Android.cpp and App-Web.cpp,
// which need nothing from here.
bool openUrlWithSystem(const std::string& /*url*/)
{
    return false;
}
} // namespace eacp::Detail
