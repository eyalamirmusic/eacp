#include "Speech-Apple.h"

// macOS has no shared audio session: the microphone opens as it is.

namespace eacp::Speech::Detail
{
std::optional<Error> prepareAudioSession(AudioSessionPolicy, Callback& restore)
{
    restore = [] {};
    return std::nullopt;
}
} // namespace eacp::Speech::Detail
