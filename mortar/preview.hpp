#pragma once

#include "layout.hpp"
#include <xcb/xcb.h>

namespace mortar {

class PreviewOverlay {
public:
    PreviewOverlay(xcb_connection_t *connection, xcb_screen_t *screen);
    ~PreviewOverlay();
    PreviewOverlay(const PreviewOverlay &) = delete;
    PreviewOverlay &operator=(const PreviewOverlay &) = delete;

    void show(Rect bounds);
    void hide();
    void handle_event(const xcb_generic_event_t *event);

private:
    xcb_connection_t *connection_;
    xcb_window_t window_ = XCB_NONE;
    xcb_colormap_t colormap_ = XCB_NONE;
    xcb_atom_t compositor_ = XCB_NONE;
    xcb_window_t compositor_owner_ = XCB_NONE;
    uint8_t xfixes_event_ = 0;
    uint32_t translucent_pixel_ = 0;
    uint32_t opaque_pixel_ = 0;
    std::optional<Rect> bounds_;
};

}
