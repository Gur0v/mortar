#include "../mortar/preview.hpp"
#include <xcb/xcb.h>
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>

template<typename T> using Reply = std::unique_ptr<T, decltype(&std::free)>;

int main() {
    int number = 0;
    auto *connection = xcb_connect(nullptr, &number);
    assert(!xcb_connection_has_error(connection));
    auto screens = xcb_setup_roots_iterator(xcb_get_setup(connection));
    for (int i = 0; i < number; ++i) xcb_screen_next(&screens);
    auto *screen = screens.data;
    auto window = xcb_generate_id(connection);
    const uint32_t values[] = {0xffffff, 1};
    xcb_create_window(connection, screen->root_depth, window, screen->root, 0, 0, 200, 200, 0,
        XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual, XCB_CW_BACK_PIXEL | XCB_CW_OVERRIDE_REDIRECT, values);
    xcb_map_window(connection, window);
    {
        mortar::PreviewOverlay preview(connection, screen);
        preview.show({10, 20, 100, 80});
        xcb_flush(connection);
        uint32_t pixel = 0;
        for (int i = 0; i < 100; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            Reply<xcb_get_image_reply_t> image{xcb_get_image_reply(connection,
                xcb_get_image(connection, XCB_IMAGE_FORMAT_Z_PIXMAP, screen->root, 30, 30, 1, 1, ~0u), nullptr), &std::free};
            assert(image && xcb_get_image_data_length(image.get()) >= 4);
            std::memcpy(&pixel, xcb_get_image_data(image.get()), sizeof pixel);
            pixel &= 0xffffff;
            if (((pixel >> 16) & 255) >= 149 && ((pixel >> 16) & 255) <= 152 && ((pixel >> 8) & 255) >= 205 && ((pixel >> 8) & 255) <= 208 && (pixel & 255) >= 248 && (pixel & 255) <= 251) break;
        }
        assert(((pixel >> 16) & 255) >= 149 && ((pixel >> 16) & 255) <= 152 && ((pixel >> 8) & 255) >= 205 && ((pixel >> 8) & 255) <= 208 && (pixel & 255) >= 248 && (pixel & 255) <= 251);
    }
    xcb_destroy_window(connection, window);
    xcb_disconnect(connection);
}
