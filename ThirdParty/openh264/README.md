# OpenH264

[OpenH264](https://github.com/cisco/openh264) 2.7.0: the four public headers of
`codec/api/wels` (`codec_api.h`, `codec_app_def.h`, `codec_def.h` and
`codec_ver.h`) from the upstream `v2.7.0` tag, unmodified, and nothing else of
it. BSD-2-Clause licensed; `LICENSE` is upstream's.

Only `eacp-video` on desktop Linux and its tests see them, through the
header-only `eacp-openh264` target, PRIVATE, so no eacp header and no consumer
does. The library itself is never built or linked: `libopenh264.so.8` is opened
by name at run time, and has to be 2.6 or a later 2.x, whose ABI these headers
describe (`Lib/eacp/Video/Encode/OpenH264-Linux.cpp`).

To update: replace the four headers and `LICENSE` with the next release's, and
change the version above. A release that changes the library's soname or its
struct layouts also changes `openH264LibraryName` and the version check in
`Lib/eacp/Video/Encode`.
