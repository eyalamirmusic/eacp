#pragma once

// Implemented in Window-Web.js. With no DOM (node) every query answers as for
// an empty page.

extern "C"
{
    int eacp_web_window_has_dom();

    // Returns the canvas's CSS selector, malloc'd; null with no DOM.
    char* eacp_web_window_create(int id, double width, double height);
    void eacp_web_window_destroy(int id);

    void eacp_web_window_set_css_size(int id, double width, double height);
    void eacp_web_window_set_backing_size(int id, int pixelWidth, int pixelHeight);
    void eacp_web_window_set_visible(int id, int visible);
    void eacp_web_window_set_title(int id, const char* title);
    void eacp_web_window_set_cursor(int id, const char* cursor);
    void eacp_web_window_set_full_screen(int id, int fullScreen);
    void eacp_web_window_set_pointer_lock(int id, int locked);

    // Returns the view canvas's CSS selector, malloc'd; null with no canvas.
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

    // Writes screen width, height, viewport width, height in CSS pixels.
    void eacp_web_screen_metrics(double* metrics);

    int eacp_web_prefers_dark_scheme();

    int eacp_web_primary_pointer_is_coarse();

    // Writes top, left, bottom, right in CSS pixels.
    void eacp_web_window_safe_area(int id, double* insets);

    // Calls eacp_web_frame(id) once; a request while one is pending is ignored.
    void eacp_web_frame_request(int id);
    void eacp_web_frame_cancel(int id);
}

namespace eacp::Graphics
{
// False under node or a headless app environment.
bool webHasDisplay();

float webDevicePixelRatio();
} // namespace eacp::Graphics
