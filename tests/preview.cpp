#include "../mortar/preview.hpp"
#include <xcb/shape.h>
#include <xcb/xfixes.h>
#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <memory>

template<typename T> using Reply = std::unique_ptr<T, decltype(&std::free)>;

int main() {
    int number = 0;
    auto *connection = xcb_connect(nullptr, &number);
    assert(!xcb_connection_has_error(connection));
    auto screens = xcb_setup_roots_iterator(xcb_get_setup(connection));
    for (int i = 0; i < number; ++i) xcb_screen_next(&screens);
    auto *screen = screens.data;
    Reply<xcb_alloc_color_reply_t> expected{xcb_alloc_color_reply(connection,
        xcb_alloc_color(connection, screen->default_colormap, 46 * 257, 158 * 257, 244 * 257), nullptr), &std::free};
    assert(expected);
    auto children = [&] {
        return Reply<xcb_query_tree_reply_t>{xcb_query_tree_reply(connection, xcb_query_tree(connection, screen->root), nullptr), &std::free};
    };
    auto before = children();
    assert(before);
    auto count = xcb_query_tree_children_length(before.get());
    {
        mortar::PreviewOverlay preview(connection, screen);
        auto tree = children();
        assert(tree && xcb_query_tree_children_length(tree.get()) == count + 1);
        auto window = xcb_query_tree_children(tree.get())[count];
        preview.show({10, 20, 100, 80});
        Reply<xcb_get_window_attributes_reply_t> attributes{xcb_get_window_attributes_reply(connection, xcb_get_window_attributes(connection, window), nullptr), &std::free};
        assert(attributes && attributes->map_state == XCB_MAP_STATE_VIEWABLE);
        Reply<xcb_get_image_reply_t> image{xcb_get_image_reply(connection,
            xcb_get_image(connection, XCB_IMAGE_FORMAT_Z_PIXMAP, screen->root, 30, 30, 1, 1, ~0u), nullptr), &std::free};
        assert(image && xcb_get_image_data_length(image.get()) >= 2);
        uint32_t pixel = 0;
        std::memcpy(&pixel, xcb_get_image_data(image.get()), std::min<int>(4, xcb_get_image_data_length(image.get())));
        assert((pixel & (screen->root_depth == 16 ? 0xffffu : 0xffffffu)) == expected->pixel);
        auto name = "_NET_WM_CM_S0";
        Reply<xcb_intern_atom_reply_t> atom{xcb_intern_atom_reply(connection, xcb_intern_atom(connection, false, 13, name), nullptr), &std::free};
        assert(atom);
        xcb_set_selection_owner(connection, screen->root, atom->atom, XCB_CURRENT_TIME);
        xcb_flush(connection);
        auto event = Reply<xcb_generic_event_t>{xcb_wait_for_event(connection), &std::free};
        assert(event);
        preview.handle_event(event.get());
        attributes.reset(xcb_get_window_attributes_reply(connection, xcb_get_window_attributes(connection, window), nullptr));
        assert(attributes && attributes->map_state == XCB_MAP_STATE_VIEWABLE && attributes->override_redirect);
        Reply<xcb_shape_get_rectangles_reply_t> shape{xcb_shape_get_rectangles_reply(connection, xcb_shape_get_rectangles(connection, window, XCB_SHAPE_SK_INPUT), nullptr), &std::free};
        assert(shape && xcb_shape_get_rectangles_rectangles_length(shape.get()) == 0);
        Reply<xcb_get_geometry_reply_t> geometry{xcb_get_geometry_reply(connection, xcb_get_geometry(connection, window), nullptr), &std::free};
        assert(geometry && geometry->x == 10 && geometry->y == 20 && geometry->width == 100 && geometry->height == 80);
        xcb_set_selection_owner(connection, XCB_NONE, atom->atom, XCB_CURRENT_TIME);
        xcb_flush(connection);
        do {
            event.reset(xcb_wait_for_event(connection));
            assert(event);
            preview.handle_event(event.get());
        } while ((event->response_type & 0x7f) != xcb_get_extension_data(connection, &xcb_xfixes_id)->first_event + XCB_XFIXES_SELECTION_NOTIFY);
        attributes.reset(xcb_get_window_attributes_reply(connection, xcb_get_window_attributes(connection, window), nullptr));
        assert(attributes && attributes->map_state == XCB_MAP_STATE_VIEWABLE);
        image.reset(xcb_get_image_reply(connection,
            xcb_get_image(connection, XCB_IMAGE_FORMAT_Z_PIXMAP, screen->root, 30, 30, 1, 1, ~0u), nullptr));
        assert(image && xcb_get_image_data_length(image.get()) >= 2);
        pixel = 0;
        std::memcpy(&pixel, xcb_get_image_data(image.get()), std::min<int>(4, xcb_get_image_data_length(image.get())));
        assert((pixel & (screen->root_depth == 16 ? 0xffffu : 0xffffffu)) == expected->pixel);
        preview.hide();
        xcb_set_selection_owner(connection, screen->root, atom->atom, XCB_CURRENT_TIME);
        xcb_flush(connection);
        do {
            event.reset(xcb_wait_for_event(connection));
            assert(event);
            preview.handle_event(event.get());
        } while ((event->response_type & 0x7f) != xcb_get_extension_data(connection, &xcb_xfixes_id)->first_event + XCB_XFIXES_SELECTION_NOTIFY);
        attributes.reset(xcb_get_window_attributes_reply(connection, xcb_get_window_attributes(connection, window), nullptr));
        assert(attributes && attributes->map_state == XCB_MAP_STATE_UNMAPPED);
    }
    auto after = children();
    assert(after && xcb_query_tree_children_length(after.get()) == count);
    xcb_disconnect(connection);
}
