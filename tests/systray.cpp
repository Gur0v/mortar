// XEmbed system tray client used by tests/systray.rb to exercise mortarbar's tray.
#include <xcb/xcb.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <thread>

namespace {
xcb_connection_t *c;
xcb_screen_t *screen;

int fail(const char *message) {
    std::fprintf(stderr, "systray test: %s\n", message);
    return EXIT_FAILURE;
}

xcb_atom_t atom(const std::string &name) {
    std::unique_ptr<xcb_intern_atom_reply_t, decltype(&std::free)> reply{
        xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, static_cast<uint16_t>(name.size()), name.c_str()), nullptr), &std::free};
    return reply ? reply->atom : xcb_atom_t{XCB_ATOM_NONE};
}

bool wait_for(const std::function<bool()> &condition) {
    for (int i = 0; i < 100; ++i) {
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return false;
}

struct Info {
    xcb_window_t parent = XCB_WINDOW_NONE;
    int x = 0, y = 0, width = 0, height = 0, parent_width = 0, parent_height = 0;
    bool viewable = false;
};

bool query(xcb_window_t window, Info &info) {
    std::unique_ptr<xcb_query_tree_reply_t, decltype(&std::free)> tree{xcb_query_tree_reply(c, xcb_query_tree(c, window), nullptr), &std::free};
    std::unique_ptr<xcb_get_geometry_reply_t, decltype(&std::free)> geometry{xcb_get_geometry_reply(c, xcb_get_geometry(c, window), nullptr), &std::free};
    std::unique_ptr<xcb_get_window_attributes_reply_t, decltype(&std::free)> attributes{
        xcb_get_window_attributes_reply(c, xcb_get_window_attributes(c, window), nullptr), &std::free};
    if (!tree || !geometry || !attributes) return false;
    std::unique_ptr<xcb_get_geometry_reply_t, decltype(&std::free)> parent{
        xcb_get_geometry_reply(c, xcb_get_geometry(c, tree->parent), nullptr), &std::free};
    info.parent = tree->parent;
    info.x = geometry->x; info.y = geometry->y; info.width = geometry->width; info.height = geometry->height;
    info.parent_width = parent ? parent->width : 0;
    info.parent_height = parent ? parent->height : 0;
    info.viewable = attributes->map_state == XCB_MAP_STATE_VIEWABLE;
    return true;
}

xcb_window_t make_icon(bool mapped) {
    auto window = xcb_generate_id(c);
    const uint32_t values[] = {0xff0000, XCB_EVENT_MASK_STRUCTURE_NOTIFY};
    xcb_create_window(c, XCB_COPY_FROM_PARENT, window, screen->root, 0, 0, 16, 16, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
                      screen->root_visual, XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK, values);
    const auto info = atom("_XEMBED_INFO");
    const uint32_t data[] = {0, mapped ? 1u : 0u};
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, window, info, info, 32, 2, data);
    return window;
}

void request_dock(xcb_window_t owner, xcb_window_t icon) {
    xcb_client_message_event_t message {};
    message.response_type = XCB_CLIENT_MESSAGE;
    message.format = 32;
    message.window = owner;
    message.type = atom("_NET_SYSTEM_TRAY_OPCODE");
    message.data.data32[0] = XCB_CURRENT_TIME;
    message.data.data32[1] = 0; // SYSTEM_TRAY_REQUEST_DOCK
    message.data.data32[2] = icon;
    xcb_send_event(c, 0, owner, 0, reinterpret_cast<const char *>(&message));
    xcb_flush(c);
}

bool got_embedded_notify(xcb_window_t owner) {
    const auto xembed = atom("_XEMBED");
    bool seen = false;
    while (auto *event = xcb_poll_for_event(c)) {
        if ((event->response_type & 0x7f) == XCB_CLIENT_MESSAGE) {
            auto *message = reinterpret_cast<xcb_client_message_event_t *>(event);
            if (message->type == xembed && message->data.data32[1] == 0 && message->data.data32[3] == owner) seen = true;
        }
        std::free(event);
    }
    return seen;
}
}

int main() {
    int screen_number = 0;
    c = xcb_connect(nullptr, &screen_number);
    if (xcb_connection_has_error(c)) return fail("cannot connect");
    screen = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
    const auto selection = atom("_NET_SYSTEM_TRAY_S" + std::to_string(screen_number));

    xcb_window_t owner = XCB_WINDOW_NONE;
    if (!wait_for([&] {
            std::unique_ptr<xcb_get_selection_owner_reply_t, decltype(&std::free)> reply{
                xcb_get_selection_owner_reply(c, xcb_get_selection_owner(c, selection), nullptr), &std::free};
            owner = reply ? reply->owner : xcb_window_t{XCB_WINDOW_NONE};
            return owner != XCB_WINDOW_NONE;
        }))
        return fail("tray selection was never acquired");

    auto cardinal_property = [&](const char *name, xcb_atom_t type) {
        std::unique_ptr<xcb_get_property_reply_t, decltype(&std::free)> reply{
            xcb_get_property_reply(c, xcb_get_property(c, 0, owner, atom(name), type, 0, 1), nullptr), &std::free};
        return reply && reply->format == 32 && xcb_get_property_value_length(reply.get()) == 4 ? *static_cast<uint32_t *>(xcb_get_property_value(reply.get())) : 0xffffffffu;
    };
    if (cardinal_property("_NET_SYSTEM_TRAY_ORIENTATION", XCB_ATOM_CARDINAL) != 0) return fail("orientation property missing or not horizontal");
    if (cardinal_property("_NET_SYSTEM_TRAY_VISUAL", XCB_ATOM_VISUALID) != screen->root_visual) return fail("visual property missing");

    auto first = make_icon(true), second = make_icon(true), hidden = make_icon(false);
    request_dock(owner, first);
    request_dock(owner, second);
    request_dock(owner, hidden);
    request_dock(owner, first); // duplicates are ignored

    bool notified = false;
    Info a, b, h;
    if (!wait_for([&] {
            notified = got_embedded_notify(owner) || notified;
            return notified && query(first, a) && query(second, b) && query(hidden, h) && a.viewable && b.viewable && a.x + a.width <= b.x;
        }))
        return fail("icons were not embedded and laid out");
    if (a.parent == screen->root || a.parent == owner || a.parent != b.parent) return fail("icons are not children of the bar");
    if (h.parent != a.parent || h.viewable) return fail("XEMBED unmapped icon is visible");
    if (a.x < 0 || a.y < 0 || b.x + b.width > a.parent_width || a.y + a.height > a.parent_height) return fail("icon outside the bar");
    if (a.width != a.height || a.width < 8) return fail("icon size is not square");

    // Removing the last icon moves the remaining one to the right edge.
    xcb_destroy_window(c, second);
    xcb_flush(c);
    const int expected = b.x;
    if (!wait_for([&] { return query(first, a) && a.x == expected && a.viewable; })) return fail("remaining icon did not move after removal");

    // XEmbed info flipping to mapped makes the hidden icon appear.
    const auto info = atom("_XEMBED_INFO");
    const uint32_t mapped[] = {0, 1};
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, hidden, info, info, 32, 2, mapped);
    xcb_flush(c);
    if (!wait_for([&] { return query(hidden, h) && h.viewable && h.parent == a.parent; })) return fail("icon did not appear after _XEMBED_INFO change");
    return EXIT_SUCCESS;
}
