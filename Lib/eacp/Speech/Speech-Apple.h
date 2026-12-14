#pragma once

#include "SpeechPlatform.h"

namespace eacp::Speech::Detail
{
// Readies the app's audio session for recording from the microphone under
// `policy` (Speech-iOS.mm), and sets `restore` to put back whatever it changed.
// macOS has no audio session (Speech-macOS.mm) and changes nothing.
std::optional<Error> prepareAudioSession(AudioSessionPolicy policy,
                                         Callback& restore);
} // namespace eacp::Speech::Detail
