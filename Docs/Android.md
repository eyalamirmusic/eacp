# The Android port

What the Android port is, file by file. The configure options, the Android
Studio project and the SDK/NDK lookup are in [Build.md](Build.md), "Android";
[`Apps/Android/README.md`](../Apps/Android/README.md) is the step-by-step guide
to building and running an app.

## What it is

Android (API `EACP_ANDROID_MIN_SDK`+, Vulkan 1.1) is Linux without Wayland: CMake's
`ANDROID` is checked before `UNIX`, per-platform files are `Thing-Android.cpp`,
the app is a NativeActivity shared library with its ordinary `main()`
(`Window/AndroidMain-Android.c`), and text is `Text/GlyphRasterizer-Android.cpp`
over `android.graphics` through JNI, as are the image codecs
(`Image/Image-Android.cpp`), which Android has without `EACP_HAS_CONTEXT`. `Platform::isLinux()` is desktop Linux
alone; the sites that mean the Vulkan backend and its GLSL ask
`isLinuxFamily()`, and the font defaults are Android's own
`sans-serif` and `monospace`.

## Input

Keys go through `Graphics/Keyboard-Android.cpp`,
an `AKEYCODE_*` table both ways (Back is `KeyCode::Back`), the text a key types
from Java's `KeyEvent`, and the polled `Keyboard` state answered from the key
events the window has seen. Focusing a view with `wantsTextInput` (a
`ComponentHost` sets it from its focused component) shows the soft keyboard
through `WindowInsetsController`, and focusing one without it hides it. A
finger's `TouchEvent` carries its contact radius in points, a `tapCount`
for quick taps in one spot and an id that is Android's pointer id plus one,
never 0, as on iOS. A key no view takes goes back to the system, so an
unhandled Back still leaves the app; volume, media and power keys never reach
a view. A mouse's motion with no button down is hover
(`mouseMoved`/`mouseExited`) and its wheel is `mouseWheel`.

## Network

The HTTP client is `Http-Android.cpp` over
`java.net.HttpURLConnection` (the platform's TLS, certificate store, proxy and
network security config; a watchdog makes `Request::timeout` a total deadline,
as on WinHTTP) and `WebSocket-Android.cpp` is `java.net.Socket`, under an
`SSLSocketFactory` for `wss://`, carrying `Protocol.h`'s own framing; the rest
of `Network` is the POSIX files desktop Linux uses, and there is no libcurl.
Every manifest asks for `INTERNET`, and `EACP_ANDROID_CLEARTEXT_TRAFFIC`
(default `OFF`, `CMake/Android.cmake`) is its `usesCleartextTraffic`, which
governs `http://` and `ws://` to any host, loopback included;
`Apps/Android/HelloNetwork` runs the client, server, download, timeout,
`OnlineResource` and WebSocket paths and turns green when all pass, red
otherwise.

## Camera and permissions

`Camera` is `Camera/Camera-Android.cpp`, camera2ndk feeding an
`AImageReader` whose YUV_420_888 is packed to tight NV12 on the reader's thread
(BT.601 full range, `chromaPlane()` after the luma, no zero-copy, so
`acquireLatestPixelBuffer` is null and `CameraView` uploads it as R8 luma and
RG8 chroma through `SpriteRenderer::drawNv12Quad`), with `rotationDegrees`
taken camera2's way from `ACAMERA_SENSOR_ORIENTATION` and `Display.getRotation()`
and `nativeSession()` the `ACameraCaptureSession*`; `Video` and `VideoView`
have no decoder or encoder there yet. The camera is a runtime permission:
`Core/Android/Permissions-Android.h` is `Android::hasPermission` and
`requestPermission`, which asks through `Jni::activity` (set by
`Jni::setActivity`, a new local ref each call), keeps one system request in
flight and queues the rest, and, since a NativeActivity is never handed
`onRequestPermissionsResult`, reads the permission back when the activity
resumes after the dialog (`Window-Android.cpp` calls
`Detail::permissionsActivityPaused`/`Resumed`) and answers once on the main
thread; `permissionStatus()` is `Granted` or `Denied`, never `NotDetermined`,
and `start()` without it returns false. The manifest side is `eacp_add_app`'s
`PERMISSIONS` (`CAMERA` is `android.permission.CAMERA`, a dotted name is taken
as written, and `CAMERA` adds an optional `android.hardware.camera.any`
`uses-feature`), passed on by `eacp_add_demo`'s `PERMISSIONS`, which is how
`Apps/Camera/CameraViewDemo` builds for Android: there every gallery demo is
an app of its own, so it is still the target, and the Studio module,
`CameraViewDemo`.

## The activity lifecycle

Tests compile for Android but nothing runs them there. `main()`
runs once per activity: Android destroys and recreates one for a configuration
change the manifest does not claim and when it reclaims a stopped app, and the
recreated activity calls
`android_main` again on a new thread in the same process, so the loop, the
device and the app's statics all run a second time; only a `main()` that
returns on its own ends the process. A debug build takes environment
variables from the launch intent's string extras and from
`debug.<package>.env`; a release build takes none.

## Core

`Core` has Android files of its own where desktop Linux's would be wrong:
`Clipboard-Android.cpp` is `ClipboardManager` (text only, no backend hook),
`AppShell-Android.cpp` opens a URL with an `ACTION_VIEW` intent, the blocking file
pickers in `FilePicker-Android.cpp` log and answer nothing, and
`Files-Android.cpp` takes the program from the app's own `.so` rather than
`/proc/self/exe` (`app_process64`), with no resources directory
since assets live in the APK; `FilePath`'s data and cache roots are
`getFilesDir()` and `getCacheDir()`. `ScreenAwake-Android.cpp` keeps the
screen on with `ANativeActivity_setWindowFlags(FLAG_KEEP_SCREEN_ON)`, which
runs on the UI thread for it, on the activity `Window-Android.cpp` hands it
(again for a recreated one). The application `Context` they need is
`Jni::applicationContext()` (see [Build.md](Build.md)).

## Alerts

`Apps::showAlert` is an `AlertDialog` (`Core/App/Alert-Android.cpp`) in the
`Theme.DeviceDefault.Dialog.Alert` theme over `Jni::activity`, its icon
`ic_dialog_info` or, for a warning or an error, `ic_dialog_alert`. A
NativeActivity has no Java code, so nothing can be posted to the UI thread
and no listener implemented; the dialog is built and shown instead on a
thread of eacp's own that prepares a `Looper` and runs it, as a Toast can be.
Each button's `Message` (`AlertDialog.setButton`) and the dismissal's
(`Dialog.setDismissMessage`) carry a `FutureTask` as their callback, so a
second thread polls which ran: a click's message is handled before the
dismissal it goes on to post, both on that `Looper`. That thread then quits
the `Looper` and answers. The first button is positive, the cancel button,
unless it is the first, negative, and the rest fill negative, then neutral
(`Detail::planAndroidDialog`), so they read neutral, negative, positive from
the left; more than three are a single-choice list under the dialog's
message, the default one checked, with the platform's OK (the checked one)
and, with a cancel button, Cancel. Back (and Escape on a keyboard) cancels
only an alert with a cancel button, a touch outside never does, and the
default button takes the focus for a keyboard's Return. A shutdown dismisses
the dialog; an activity that goes while it is up (a recreate) leaves it
unanswered, the window leaked with the activity. With no activity an alert
is logged and answered unanswered.

## Apps, configuring and the Android Studio project

`eacp_add_app` builds an example as an
executable, or on Android as the shared library NativeActivity loads, with
`BUNDLE_ID`, `DISPLAY_NAME`, `VERSION`, `VERSION_CODE`, `ICON`,
`ORIENTATION` (any of `portrait`, `portrait-upside-down`, `landscape` and
`all`, applied on iOS and Android: `portrait` alone is `portrait`, with
`portrait-upside-down` `sensorPortrait`, `landscape` alone `sensorLandscape`,
`all` `fullSensor`, and any other mix `unspecified`),
`PERMISSIONS` (Android's manifest permissions) and `DESCRIPTION` (one line,
the target's `EACP_APP_DESCRIPTION`, which the web page and gallery show); on the web
it is also the app's `eacp_web_executable`, given `NESTED_PUMP`, `CONSOLE`
and `COMPANION`, which nothing else reads, so no example has a web branch.
eacp's own examples are gallery demos (`eacp_add_demo`, [Build.md](Build.md),
"Example gallery"), which on Android are each an `eacp_add_app` named after
the demo, since an app started from the home screen has no command line to
pick a demo with. The
prerequisites are Android Studio with an NDK (the SDK Manager installs it),
CMake and Ninja; eacp installs nothing and packages nothing itself. `cmake -G Ninja -B
build-android -DCMAKE_SYSTEM_NAME=Android`, as `-DCMAKE_SYSTEM_NAME=iOS` is
for iOS, configures: with no toolchain file given, the top-level
`CMakeLists.txt` takes `CMake/AndroidToolchain.cmake`, which takes the
`EACP_ANDROID_NDK_VERSION` an app locks to, else the NDK `$ANDROID_NDK_HOME`
names, else the newest NDK in Studio's SDK (or `$ANDROID_HOME`), and includes its own
`android.toolchain.cmake` for `arm64-v8a` at `EACP_ANDROID_MIN_SDK` unless
`-DANDROID_ABI`/`-DANDROID_PLATFORM` say otherwise, while an explicit
`-DCMAKE_TOOLCHAIN_FILE` is used as given. That configure also writes a Gradle
project for Android Studio into `<build>/AndroidStudio`
(`EACP_ANDROID_STUDIO_DIR` moves it, `-DEACP_ANDROID_STUDIO=OFF` skips it), as
`-G Xcode` writes an Xcode one (`CMake/Android.cmake`, templates and the
Gradle wrapper in `CMake/Android/`): one module per `eacp_add_app` whose
`externalNativeBuild` runs this `CMakeLists.txt` for that target per ABI in
`EACP_ANDROID_ABIS`, given every non-internal `EACP_*` and `CPM_*` cache
variable of the generating configure, with `ndkVersion` the NDK the configure
compiled with and the same SDK (`$ANDROID_HOME`, `$ANDROID_SDK_ROOT`, else
Studio's), found once. `CMake/AndroidVersions.cmake` pins `minSdk`
(`EACP_ANDROID_MIN_SDK`, eacp's floor and the app's decision) and `targetSdk`
(`EACP_ANDROID_TARGET_SDK`); `compileSdk` (`EACP_ANDROID_COMPILE_SDK`) floats
to the newest platform installed, falling back to `targetSdk` with a warning
and failing below it; the Android Gradle Plugin and Gradle are a tested pair
an app may raise. Building, installing, running, debugging,
signing and the App Bundle for Google Play are all Gradle's and Studio's;
nothing in eacp makes an APK. `Apps/Android/README.md` is the step-by-step
guide.
