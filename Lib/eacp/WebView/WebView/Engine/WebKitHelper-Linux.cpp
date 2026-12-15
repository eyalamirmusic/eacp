#include "Protocol.h"
#include "WebKitEngine-Linux.h"

#include <eacp/Core/Utils/Strings.h>

#include <glib-unix.h>
#include <gtk/gtk.h>
#include <gtk/gtkx.h>
#include <webkit2/webkit2.h>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <unistd.h>

// eacp-webkit-helper: the process a Linux WebView's WebKitGTK 4.1 runs in, so
// GTK never enters the process that shows it. It is handed one end of a
// socketpair (--fd N), reads Commands from it and writes Events back, in the
// frames Protocol.h defines, and runs a WebKitEngine on GTK's main loop.
//
// The view starts in an off-screen window, which is all a WebView that is in
// no X11 window (headless, Wayland, not yet shown) ever gets: the page runs,
// scripts and snapshots work, and nothing is on screen. EmbedInto moves it
// into a GtkPlug made inside the X11 window the eacp side names, its
// NativeChildSurface's container, which embeds it over XEmbed. The helper ends
// when the socket closes, and with its parent.
namespace eacp::Graphics::WebEngine
{
namespace
{
constexpr auto defaultWidth = 800;
constexpr auto defaultHeight = 600;
constexpr auto readChunkSize = 64 * 1024;
constexpr auto referenceDpi = 96.0;

// An X server resets when its last client leaves (Xvfb or Xorg without
// -noreset) and drops whoever connects meanwhile, which is what a helper that
// is the only client meets right after the previous WebView's helper ended.
constexpr auto displayOpenAttempts = 20;
constexpr auto displayRetryMicroseconds = 100 * 1000;

class Helper
{
public:
    explicit Helper(int socketToUse)
        : socket(socketToUse)
    {
    }

    ~Helper()
    {
        engine.reset();

        if (plug != nullptr)
            gtk_widget_destroy(plug);

        if (offscreen != nullptr)
            gtk_widget_destroy(offscreen);
    }

    void start()
    {
        g_unix_fd_add(socket,
                      (GIOCondition) (G_IO_IN | G_IO_HUP | G_IO_ERR),
                      onReadable,
                      this);
    }

    void write(const Event& event)
    {
        if (disconnected)
            return;

        auto frame = encodeFrame(event);
        auto* data = frame.data();
        auto left = frame.size();

        while (left > 0)
        {
            auto written = ::send(socket, data, left, MSG_NOSIGNAL);

            if (written < 0 && errno == EINTR)
                continue;

            if (written <= 0)
            {
                disconnect();
                return;
            }

            data += written;
            left -= (std::size_t) written;
        }
    }

private:
    static gboolean onReadable(gint, GIOCondition, gpointer data)
    {
        return static_cast<Helper*>(data)->readAvailable();
    }

    gboolean readAvailable()
    {
        char buffer[readChunkSize];
        auto got = ::recv(socket, buffer, sizeof(buffer), 0);

        if (got < 0 && (errno == EINTR || errno == EAGAIN))
            return G_SOURCE_CONTINUE;

        if (got <= 0)
        {
            disconnect();
            return G_SOURCE_REMOVE;
        }

        reader.append({buffer, (std::size_t) got});

        while (auto frame = reader.next())
        {
            if (auto command = decodeCommand(std::move(*frame)))
                run(std::move(*command));

            if (disconnected)
                return G_SOURCE_REMOVE;
        }

        if (reader.hasFailed())
        {
            disconnect();
            return G_SOURCE_REMOVE;
        }

        return G_SOURCE_CONTINUE;
    }

    void disconnect()
    {
        if (disconnected)
            return;

        disconnected = true;
        gtk_main_quit();
    }

    void run(Command command)
    {
        std::visit([this](auto& alternative) { handle(alternative); }, command);
    }

    template <typename T>
    void handle(T& command)
    {
        if (engine != nullptr)
            engine->run(std::move(command));
    }

    void handle(CreateView& settings)
    {
        if (engine != nullptr)
            return;

        engine = std::make_unique<WebKitEngine>(
            settings, Environment {}, [this](Event event) { write(event); });

        if (!engine->isValid())
        {
            engine.reset();
            write(ViewFailed {"WebKitGTK could not create a web view"});
            return;
        }

        view = GTK_WIDGET(engine->webKitWebView());
        offscreen = gtk_offscreen_window_new();
        gtk_widget_set_size_request(view, width, height);
        gtk_container_add(GTK_CONTAINER(offscreen), view);
        gtk_widget_show_all(offscreen);

        write(ViewCreated {});
    }

    void handle(Shutdown&) { disconnect(); }

    void handle(EmbedInto& command)
    {
        if (view == nullptr || plug != nullptr || command.window == 0)
            return;

        plug = gtk_plug_new((Window) command.window);

        g_object_ref(view);
        gtk_container_remove(GTK_CONTAINER(offscreen), view);
        gtk_widget_set_size_request(view, -1, -1);
        gtk_container_add(GTK_CONTAINER(plug), view);
        g_object_unref(view);

        gtk_widget_destroy(offscreen);
        offscreen = nullptr;

        // A plug its embedder lets go of (the surface destroyed, the container
        // reparenting it to the root on the way) asks to be deleted and is
        // destroyed with the web view in it unless something says no. The
        // view is the engine's until Shutdown, so the answer is no.
        g_signal_connect(plug, "delete-event", G_CALLBACK(gtk_true), nullptr);
        g_signal_connect(plug, "destroy", G_CALLBACK(gtk_widget_destroyed), &plug);

        g_signal_connect_after(plug, "key-press-event", G_CALLBACK(onKey), this);
        g_signal_connect_after(plug, "key-release-event", G_CALLBACK(onKey), this);
        g_signal_connect(
            plug, "notify::has-toplevel-focus", G_CALLBACK(onToplevelFocus), this);

        gtk_widget_show_all(plug);
        applyZoom();

        if (wantsFocus)
            requestFocus();
    }

    void handle(SetViewSize& command)
    {
        width = std::max(command.width, 1);
        height = std::max(command.height, 1);

        if (offscreen != nullptr)
            gtk_widget_set_size_request(view, width, height);
    }

    void handle(SetScale& command)
    {
        windowScale = command.scale;
        applyZoom();
    }

    void handle(SetZoom& command)
    {
        pageZoom = command.level;
        applyZoom();
    }

    void handle(FocusContent& command)
    {
        wantsFocus = command.focused;

        if (engine == nullptr)
            return;

        engine->run(command);

        if (command.focused)
            requestFocus();
    }

    // GtkPlug asks its embedder for the X focus (XEMBED_REQUEST_FOCUS) when a
    // widget takes the focus while the plug has none, which is what clicking
    // into the page does by itself.
    void requestFocus()
    {
        if (plug == nullptr || view == nullptr)
            return;

        gtk_window_set_focus(GTK_WINDOW(plug), nullptr);
        gtk_widget_grab_focus(view);
    }

    // The scale WebKitGTK laid the page out at: GTK's own window scale times
    // the display's font resolution over 96, which is how it reads Xft.dpi.
    double gtkScale() const
    {
        auto resolution = gdk_screen_get_resolution(gdk_screen_get_default());
        auto dpiScale = resolution > 0.0 ? resolution / referenceDpi : 1.0;
        auto factor = view != nullptr ? gtk_widget_get_scale_factor(view) : 1;

        return dpiScale * factor;
    }

    // An embedded page is laid out in the window's points: a window whose scale
    // moved away from the one WebKit started with makes up the difference in
    // zoom. Off screen there is no window, and the page's zoom is all there is.
    void applyZoom()
    {
        if (engine == nullptr)
            return;

        auto factor = 1.0;

        if (plug != nullptr && windowScale > 0.0)
            factor = windowScale / gtkScale();

        engine->run(SetZoom {pageZoom * factor});
    }

    static gboolean onKey(GtkWidget*, GdkEventKey* key, gpointer data)
    {
        auto& helper = *static_cast<Helper*>(data);

        if (key->is_modifier != 0)
            return FALSE;

        auto unhandled = UnhandledKey {};
        unhandled.keyval = key->keyval;
        unhandled.keycode = key->hardware_keycode;
        unhandled.state = key->state;
        unhandled.pressed = key->type == GDK_KEY_PRESS;
        unhandled.text = textOf(key);

        helper.write(unhandled);
        return FALSE;
    }

    static std::string textOf(const GdkEventKey* key)
    {
        if ((key->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK)) != 0)
            return {};

        auto character = gdk_keyval_to_unicode(key->keyval);

        if (character < 0x20 || character == 0x7f)
            return {};

        char utf8[8] = {};
        auto length = g_unichar_to_utf8(character, utf8);
        return {utf8, (std::size_t) length};
    }

    static void onToplevelFocus(GObject* window, GParamSpec*, gpointer data)
    {
        auto& helper = *static_cast<Helper*>(data);
        auto focused = gtk_window_has_toplevel_focus(GTK_WINDOW(window)) != 0;

        if (focused == helper.focused)
            return;

        helper.focused = focused;
        helper.write(ContentFocusChanged {focused});
    }

    int socket = -1;
    bool disconnected = false;
    FrameReader reader;
    std::unique_ptr<WebKitEngine> engine;
    GtkWidget* view = nullptr;
    GtkWidget* offscreen = nullptr;
    GtkWidget* plug = nullptr;
    int width = defaultWidth;
    int height = defaultHeight;
    double pageZoom = 1.0;
    double windowScale = 0.0;
    bool wantsFocus = false;
    bool focused = false;
};

int socketFromArguments(int argc, char** argv)
{
    for (auto index = 1; index + 1 < argc; ++index)
        if (std::strcmp(argv[index], "--fd") == 0)
            return Strings::parseIntOr(argv[index + 1], -1);

    return -1;
}

void writeFailure(int socket, const std::string& error)
{
    auto frame = encodeFrame(Event {ViewFailed {error}});
    [[maybe_unused]] auto written =
        ::send(socket, frame.data(), frame.size(), MSG_NOSIGNAL);
}

bool openDisplay(int& argc, char**& argv)
{
    for (auto attempt = 0; attempt < displayOpenAttempts; ++attempt)
    {
        if (attempt > 0)
            g_usleep(displayRetryMicroseconds);

        if (gtk_init_check(&argc, &argv) != 0)
            return true;
    }

    return false;
}
} // namespace
} // namespace eacp::Graphics::WebEngine

int main(int argc, char** argv)
{
    using namespace eacp::Graphics::WebEngine;

    auto socket = socketFromArguments(argc, argv);

    if (socket < 0)
    {
        std::fprintf(stderr, "usage: eacp-webkit-helper --fd <descriptor>\n");
        return 2;
    }

    std::signal(SIGPIPE, SIG_IGN);

    // A helper that outlived the app would hold a page nobody can see.
    auto parent = getppid();
    ::prctl(PR_SET_PDEATHSIG, SIGTERM);

    if (getppid() != parent)
        return 0;

    // XEmbed is X11: the helper is an X client whatever the session is.
    gdk_set_allowed_backends("x11");

    if (!openDisplay(argc, argv))
    {
        writeFailure(socket, "the WebKit helper could not open an X11 display");
        return 1;
    }

    auto helper = std::make_unique<Helper>(socket);
    helper->start();
    gtk_main();
    helper.reset();

    ::close(socket);
    return 0;
}
