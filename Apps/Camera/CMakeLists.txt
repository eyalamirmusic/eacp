# The camera demos, in the example gallery under Camera
# (Apps/Gallery/Gallery.cmake): `Gallery --demo CameraViewDemo` runs one. macOS
# grants the camera (TCC) only to a bundle that says why it wants it, hence the
# usage string, which every camera demo gives the gallery in the same words.
set(camera_usage NSCameraUsageDescription "Demos use the camera to show live capture.")

eacp_add_demo(CameraViewDemo
        SOURCES CameraViewDemo/Main.cpp
        LINKS eacp-camera-view
        BUNDLE_ID "com.eacp.cameraviewdemo"
        DISPLAY_NAME "Camera View Demo"
        PERMISSIONS CAMERA
        PLIST ${camera_usage}
        DESCRIPTION "The live camera in a GPU view with an animated overlay and a device menu.")

eacp_add_demo(HandPoseDemo
        SOURCES HandPoseDemo/Main.cpp
        LINKS eacp-camera-view eacp-vision
        BUNDLE_ID "com.eacp.handposedemo"
        DISPLAY_NAME "Hand Pose Demo"
        PERMISSIONS CAMERA
        PLIST ${camera_usage}
        DESCRIPTION "Hands and their 21 joints found in the live camera (Vision on Apple), drawn over it.")

# A console probe, which an Android app cannot be.
if (NOT ANDROID)
    eacp_add_demo(CameraProbe CONSOLE NESTED_PUMP
            SOURCES CaptureProbe/Main.cpp
            LINKS eacp-camera
            PLIST ${camera_usage}
            DESCRIPTION "Lists the cameras and their formats, then captures and checks ten frames.")
endif ()

# Spawns a second instance of itself, which neither iOS nor Android can do, and
# ships the frames to it over IPC.
if (EACP_HAS_SOCKETS AND NOT IOS AND NOT ANDROID)
    eacp_add_demo(IpcCameraDemo
            SOURCES IpcCameraDemo/Main.cpp
            LINKS eacp-camera-view eacp-network
            PLIST ${camera_usage}
            DESCRIPTION "One process captures the camera and streams it to a second over IPC.")
endif ()
