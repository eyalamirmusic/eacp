# The video demos, in the example gallery under Video
# (Apps/Gallery/Gallery.cmake): `Gallery --demo PlayingHeavyContent` runs one.

eacp_add_demo(PlayingHeavyContent
        SOURCES PlayingHeavyContent/Main.cpp
        LINKS eacp-video-view eacp-text
        DESCRIPTION "Plays a 1080p clip, or one given, with a scrub bar and a decode HUD.")

# Fetches a public test clip over HTTP and plays it. Needs the network module,
# which the local-file sample does not. Every clip it lists has B-frames or is
# HEVC, neither of which the Linux decoder takes.
if (NOT LINUX)
    eacp_add_demo(DownloadAndPlay
            SOURCES DownloadAndPlay/Catalogue.cpp DownloadAndPlay/Main.cpp
            LINKS eacp-video-view eacp-text eacp-network
            DESCRIPTION "Downloads a clip from a catalogue over HTTP, caches it and plays it.")

    # The clip list is data, not code: embedded at build time so the app carries it
    # with no file to ship or locate, and read back through a Miro-reflected type
    # (Catalogue.h) rather than hand-written parsing. The ResEmbed runtime key is
    # the file's basename, so Clips.json must keep that name.
    eacp_demo_target(download_and_play_target DownloadAndPlay)
    res_embed_add(${download_and_play_target}
            FILES     "${CMAKE_CURRENT_SOURCE_DIR}/DownloadAndPlay/Clips.json"
            NAMESPACE DownloadAndPlayClips
            CATEGORY  DownloadAndPlayClips)
endif ()

# Share::shareAsync and saveToPhotosAsync on a generated clip and image, and a
# text with a link: the share sheet (UIActivityViewController, or the macOS
# sharing picker) anchored to the button pressed, and the photo library, which
# asks for add-only access with the usage description below the first time.
eacp_add_demo(ShareDemo
        SOURCES ShareDemo/Main.cpp
        LINKS eacp-ui eacp-video eacp-share
        DISPLAY_NAME "Share Demo"
        BUNDLE_ID "com.eacp.sharedemo"
        PLIST NSPhotoLibraryAddUsageDescription
              "Demos save generated clips and images to your photo library."
        DESCRIPTION "Shares a clip, an image or a link through the system sheet, or saves them to Photos.")

# Recording a view and an audio track into one file: the app owns the sound, so
# it pushes blocks in from its own thread while the recorder captures frames.
eacp_add_demo(RecordWithAudio
        SOURCES RecordWithAudio/Main.cpp
        LINKS eacp-ui eacp-video
        DESCRIPTION "Records a bouncing box and a synthesized tone into one MP4, then quits.")
