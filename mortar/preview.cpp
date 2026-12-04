#include "preview.hpp"

#include <xcb/render.h>
#include <xcb/shape.h>
#include <xcb/xfixes.h>
#include <cstdlib>
#include <limits>
#include <memory>
#include <string>

namespace mortar {
namespace {
template<typename T> using Reply = std::unique_ptr<T, decltype(&std::free)>;

bool checked(xcb_connection_t *connection, xcb_void_cookie_t cookie) {
    Reply<xcb_generic_error_t> error{xcb_request_check(connection, cookie), &std::free};
    return !error;
}
}

PreviewOverlay::PreviewOverlay(xcb_connection_t *connection, xcb_screen_t *screen)
    : connection_(connection) {
    if (!connection || !screen) return;
    const auto *shape = xcb_get_extension_data(connection, &xcb_shape_id);
    const auto *render = xcb_get_extension_data(connection, &xcb_render_id);
    const auto *xfixes = xcb_get_extension_data(connection, &xcb_xfixes_id);
    if (!shape || !shape->present || !xfixes || !xfixes->present) return;
    xfixes_event_ = xfixes->first_event;
    Reply<xcb_xfixes_query_version_reply_t> xfixes_version{
        xcb_xfixes_query_version_reply(connection, xcb_xfixes_query_version(connection, 2, 0), nullptr), &std::free};
    if (!xfixes_version || xfixes_version->major_version < 2) return;
    Reply<xcb_shape_query_version_reply_t> version{
        xcb_shape_query_version_reply(connection, xcb_shape_query_version(connection), nullptr), &std::free};
    if (!version || (version->major_version == 1 && version->minor_version < 1)) return;
    int screen_number = 0;
    auto screens = xcb_setup_roots_iterator(xcb_get_setup(connection));
    while (screens.rem && screens.data->root != screen->root) {
        ++screen_number;
        xcb_screen_next(&screens);
    }
    if (!screens.rem) return;
    auto name = std::string("_NET_WM_CM_S") + std::to_string(screen_number);
    Reply<xcb_intern_atom_reply_t> atom{
        xcb_intern_atom_reply(connection, xcb_intern_atom(connection, false, name.size(), name.data()), nullptr), &std::free};
    if (!atom) return;
    compositor_ = atom->atom;
    Reply<xcb_render_query_pict_formats_reply_t> formats{
        render && render->present ? xcb_render_query_pict_formats_reply(connection, xcb_render_query_pict_formats(connection), nullptr) : nullptr, &std::free};
    xcb_visualid_t visual_id = XCB_NONE;
    auto pict_screen = formats ? xcb_render_query_pict_formats_screens_iterator(formats.get()) : xcb_render_pictscreen_iterator_t{};
    for (int i = 0; i < screen_number && pict_screen.rem; ++i) xcb_render_pictscreen_next(&pict_screen);
    for (auto depth = pict_screen.rem ? xcb_render_pictscreen_depths_iterator(pict_screen.data) : xcb_render_pictdepth_iterator_t{}; depth.rem && !visual_id; xcb_render_pictdepth_next(&depth)) {
        if (depth.data->depth != 32) continue;
        for (auto visual = xcb_render_pictdepth_visuals_iterator(depth.data); visual.rem && !visual_id; xcb_render_pictvisual_next(&visual)) {
            for (auto format = xcb_render_query_pict_formats_formats_iterator(formats.get()); format.rem; xcb_render_pictforminfo_next(&format)) {
                const auto &f = *format.data;
                if (f.id != visual.data->format || f.type != XCB_RENDER_PICT_TYPE_DIRECT ||
                    f.direct.alpha_mask != 255 || f.direct.red_mask != 255 ||
                    f.direct.green_mask != 255 || f.direct.blue_mask != 255 ||
                    f.direct.alpha_shift > 24 || f.direct.red_shift > 24 ||
                    f.direct.green_shift > 24 || f.direct.blue_shift > 24) continue;
                visual_id = visual.data->visual;
                translucent_pixel_ = (128u << f.direct.alpha_shift) | (23u << f.direct.red_shift) |
                    (79u << f.direct.green_shift) | (122u << f.direct.blue_shift);
                opaque_pixel_ = (255u << f.direct.alpha_shift) | (46u << f.direct.red_shift) |
                    (158u << f.direct.green_shift) | (244u << f.direct.blue_shift);
                break;
            }
        }
    }
    uint8_t window_depth = 32;
    if (!visual_id) {
        visual_id = screen->root_visual;
        window_depth = screen->root_depth;
        Reply<xcb_alloc_color_reply_t> color{xcb_alloc_color_reply(connection,
            xcb_alloc_color(connection, screen->default_colormap, 46 * 257, 158 * 257, 244 * 257), nullptr), &std::free};
        if (!color) return;
        opaque_pixel_ = translucent_pixel_ = color->pixel;
    }
    auto colormap = screen->default_colormap;
    if (window_depth == 32 && visual_id != screen->root_visual) {
        colormap = xcb_generate_id(connection);
        if (!checked(connection, xcb_create_colormap_checked(connection, XCB_COLORMAP_ALLOC_NONE, colormap, screen->root, visual_id))) return;
        colormap_ = colormap;
    }
    auto window = xcb_generate_id(connection);
    const uint32_t values[] = {opaque_pixel_, 0, 1, colormap};
    if (!checked(connection, xcb_create_window_checked(connection, window_depth, window, screen->root,
            0, 0, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, visual_id,
            XCB_CW_BACK_PIXEL | XCB_CW_BORDER_PIXEL | XCB_CW_OVERRIDE_REDIRECT | XCB_CW_COLORMAP, values))) return;
    window_ = window;
    if (!checked(connection, xcb_shape_rectangles_checked(connection, XCB_SHAPE_SO_SET,
            XCB_SHAPE_SK_INPUT, XCB_CLIP_ORDERING_UNSORTED, window, 0, 0, 0, nullptr)) ||
        !checked(connection, xcb_xfixes_select_selection_input_checked(connection, window, compositor_,
            XCB_XFIXES_SELECTION_EVENT_MASK_SET_SELECTION_OWNER |
            XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_WINDOW_DESTROY |
            XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_CLIENT_CLOSE))) {
        xcb_destroy_window(connection, window_);
        window_ = XCB_NONE;
        return;
    }
    Reply<xcb_get_selection_owner_reply_t> owner{
        xcb_get_selection_owner_reply(connection, xcb_get_selection_owner(connection, compositor_), nullptr), &std::free};
    if (owner) compositor_owner_ = owner->owner;
}

PreviewOverlay::~PreviewOverlay() {
    if (window_) xcb_destroy_window(connection_, window_);
    if (colormap_) xcb_free_colormap(connection_, colormap_);
}

void PreviewOverlay::show(Rect bounds) {
    if (!window_ || bounds.width <= 0 || bounds.height <= 0 ||
        bounds.x < std::numeric_limits<int16_t>::min() || bounds.x > std::numeric_limits<int16_t>::max() ||
        bounds.y < std::numeric_limits<int16_t>::min() || bounds.y > std::numeric_limits<int16_t>::max() ||
        bounds.width > std::numeric_limits<uint16_t>::max() || bounds.height > std::numeric_limits<uint16_t>::max()) {
        hide();
        return;
    }
    bounds_ = bounds;
    uint32_t pixel = compositor_owner_ ? translucent_pixel_ : opaque_pixel_;
    xcb_change_window_attributes(connection_, window_, XCB_CW_BACK_PIXEL, &pixel);
    xcb_clear_area(connection_, false, window_, 0, 0, 0, 0);
    const uint32_t values[] = {static_cast<uint32_t>(bounds.x), static_cast<uint32_t>(bounds.y),
        static_cast<uint32_t>(bounds.width), static_cast<uint32_t>(bounds.height), XCB_STACK_MODE_ABOVE};
    xcb_configure_window(connection_, window_, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y |
        XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT | XCB_CONFIG_WINDOW_STACK_MODE, values);
    xcb_map_window(connection_, window_);
}

void PreviewOverlay::handle_event(const xcb_generic_event_t *event) {
    if (!event || (event->response_type & 0x7f) != xfixes_event_ + XCB_XFIXES_SELECTION_NOTIFY) return;
    auto *selection = reinterpret_cast<const xcb_xfixes_selection_notify_event_t *>(event);
    if (selection->window != window_ || selection->selection != compositor_) return;
    compositor_owner_ = selection->owner;
    if (bounds_) show(*bounds_);
}

void PreviewOverlay::hide() {
    bounds_.reset();
    if (window_) xcb_unmap_window(connection_, window_);
}

}
