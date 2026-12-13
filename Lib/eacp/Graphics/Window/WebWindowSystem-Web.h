#pragma once

// The JS half of the web window system (Window-Web.js): a page's DOM, which
// under node is not there at all. Every query answers as a page with nothing
// in it would when there is no document.

extern "C"
{
    int eacp_web_window_has_dom();

    // Takes Module.canvas the first time, else makes a <canvas> of its own,
    // and returns its CSS selector as a malloc'd string, null with no DOM.
    char* eacp_web_window_create(int id, double width, double height);
    void eacp_web_window_destroy(int id);

    void eacp_web_window_set_css_size(int id, double width, double height);
    void eacp_web_window_set_backing_size(int id, int pixelWidth, int pixelHeight);
    void eacp_web_window_set_visible(int id, int visible);
    void eacp_web_window_set_title(int id, const char* title);
    void eacp_web_window_set_cursor(int id, const char* cursor);
    void eacp_web_window_set_full_screen(int id, int fullScreen);
    void eacp_web_window_set_pointer_lock(int id, int locked);

    // A presenting view's own <canvas> over the window's, named by the CSS
    // selector create returns as a malloc'd string, null with no canvas.
    char* eacp_web_view_canvas_create(int id);
    void eacp_web_view_canvas_destroy(int id, const char* selector);
    void eacp_web_view_canvas_set_geometry(int id,
                                           const char* selector,
                                           double x,
                                           double y,
                                           double width,
                                           double height,
                                           int pixelWidth,
                                           int pixelHeight);
    void eacp_web_view_canvas_place_above(int id,
                                          const char* selector,
                                          const char* sibling);

    double eacp_web_device_pixel_ratio();

    // The screen's size and the viewport's, in CSS pixels; zeroes with no DOM.
    void eacp_web_screen_metrics(double* metrics);

    int eacp_web_prefers_dark_scheme();

    // Whether the browser's primary pointer is coarse - a finger, as on a phone
    // or a tablet; 0 with no DOM.
    int eacp_web_primary_pointer_is_coarse();

    // The canvas's safe-area insets, in CSS pixels, written top, left, bottom,
    // right: how far into it the page's env(safe-area-inset-*) reach (a notch,
    // a home indicator) where it covers them. Zeroes with no canvas.
    void eacp_web_window_safe_area(int id, double* insets);

    // A requestAnimationFrame, or a 60 Hz timeout where there is none, that
    // calls eacp_web_frame(id) once. A second request while one is pending
    // does nothing.
    void eacp_web_frame_request(int id);
    void eacp_web_frame_cancel(int id);
}

namespace eacp::Graphics
{
// No document (node), or a headless app environment: windows are surfaceless.
bool webHasDisplay();

float webDevicePixelRatio();
} // namespace eacp::Graphics
