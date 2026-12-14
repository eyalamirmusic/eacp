#include "SpeechPlatform.h"

// Where eacp reaches no recognizer: Windows, Linux, Android and the web. Every
// query says so, and every session finishes at once with
// ErrorCode::unsupported, through the same callbacks as anywhere else.

namespace eacp::Speech
{
bool isSupported(AudioInput)
{
    return false;
}

bool isAvailable(const std::string&, bool)
{
    return false;
}

Vector<std::string> supportedLocales()
{
    return {};
}

Authorization authorizationStatus(AudioInput)
{
    return Authorization::unsupported;
}

void Detail::requestAuthorizationNative(AudioInput, AuthorizationCallback onResult)
{
    onResult(Authorization::unsupported);
}

Detail::SessionFactory Detail::nativeSessions()
{
    return [](const RecognitionOptions&, SessionEvents events)
    {
        events.finished(
            Error {ErrorCode::unsupported, "No speech recognizer on this platform"});
        return OwningPointer<Session> {};
    };
}
} // namespace eacp::Speech
