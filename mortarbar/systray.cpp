#include "systray.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>

namespace mortarbar {
namespace {
constexpr std::uint32_t SYSTEM_TRAY_REQUEST_DOCK = 0;
constexpr std::uint32_t XEMBED_EMBEDDED_NOTIFY = 0;
constexpr std::uint32_t XEMBED_VERSION = 0;
constexpr std::uint32_t XEMBED_MAPPED = 1;
constexpr std::size_t MAX_ICONS = 64;

xcb_atom_t intern(xcb_connection_t* c, const std::string& name) {
    auto* reply = xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, static_cast<std::uint16_t>(name.size()), name.c_str()), nullptr);
    if (!reply) return XCB_ATOM_NONE;
    auto atom = reply->atom;
    std::free(reply);
    return atom;
}

void send_client_message(xcb_connection_t* c, xcb_window_t destination, std::uint32_t mask, xcb_window_t window,
                         xcb_atom_t type, std::uint32_t d0, std::uint32_t d1, std::uint32_t d2, std::uint32_t d3, std::uint32_t d4) {
    xcb_client_message_event_t message {};
    message.response_type = XCB_CLIENT_MESSAGE;
    message.format = 32;
    message.window = window;
    message.type = type;
    message.data.data32[0] = d0;
    message.data.data32[1] = d1;
    message.data.data32[2] = d2;
    message.data.data32[3] = d3;
    message.data.data32[4] = d4;
    xcb_send_event(c, 0, destination, mask, reinterpret_cast<const char*>(&message));
}
}

bool Systray::init(xcb_connection_t* c, xcb_screen_t* screen, int screen_number) {
    if (active()) return true;
    root_ = screen->root;
    const auto selection = intern(c, "_NET_SYSTEM_TRAY_S" + std::to_string(screen_number));
    const auto manager = intern(c, "MANAGER");
    const auto orientation = intern(c, "_NET_SYSTEM_TRAY_ORIENTATION");
    const auto visual = intern(c, "_NET_SYSTEM_TRAY_VISUAL");
    opcode_atom_ = intern(c, "_NET_SYSTEM_TRAY_OPCODE");
    xembed_atom_ = intern(c, "_XEMBED");
    xembed_info_atom_ = intern(c, "_XEMBED_INFO");
    if (!selection || !manager || !orientation || !visual || !opcode_atom_ || !xembed_atom_ || !xembed_info_atom_) return false;

    auto* current = xcb_get_selection_owner_reply(c, xcb_get_selection_owner(c, selection), nullptr);
    if (!current) return false;
    const bool taken = current->owner != XCB_WINDOW_NONE;
    std::free(current);
    if (taken) return false;

    const auto owner = xcb_generate_id(c);
    xcb_create_window(c, XCB_COPY_FROM_PARENT, owner, root_, -1, -1, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
                      screen->root_visual, 0, nullptr);
    const std::uint32_t horizontal = 0;
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, owner, orientation, XCB_ATOM_CARDINAL, 32, 1, &horizontal);
    const std::uint32_t visual_id = screen->root_visual;
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, owner, visual, XCB_ATOM_VISUALID, 32, 1, &visual_id);
    xcb_set_selection_owner(c, owner, selection, XCB_CURRENT_TIME);

    auto* check = xcb_get_selection_owner_reply(c, xcb_get_selection_owner(c, selection), nullptr);
    const bool acquired = check && check->owner == owner;
    std::free(check);
    if (!acquired) {
        xcb_destroy_window(c, owner);
        xcb_flush(c);
        return false;
    }
    owner_ = owner;
    parent_ = owner;
    send_client_message(c, root_, XCB_EVENT_MASK_STRUCTURE_NOTIFY, root_, manager, XCB_CURRENT_TIME, selection, owner, 0, 0);
    xcb_flush(c);
    return true;
}

void Systray::shutdown(xcb_connection_t* c) {
    if (!active()) return;
    if (c) {
        const std::uint32_t none = 0;
        for (const auto& icon : icons_) {
            xcb_change_window_attributes(c, icon.window, XCB_CW_EVENT_MASK, &none);
            xcb_unmap_window(c, icon.window);
            xcb_reparent_window(c, icon.window, root_, 0, 0);
        }
        xcb_destroy_window(c, owner_);
        xcb_flush(c);
    }
    icons_.clear();
    owner_ = parent_ = XCB_WINDOW_NONE;
}

void Systray::attach(xcb_connection_t* c, xcb_window_t parent) {
    if (!active()) return;
    if (parent == XCB_WINDOW_NONE) parent = owner_;
    if (parent == parent_) return;
    parent_ = parent;
    for (auto& icon : icons_) {
        xcb_reparent_window(c, icon.window, parent_, 0, 0);
        icon.size = 0;
    }
}

Systray::Icon* Systray::find(xcb_window_t window) {
    auto it = std::find_if(icons_.begin(), icons_.end(), [&](const Icon& icon) { return icon.window == window; });
    return it == icons_.end() ? nullptr : &*it;
}

void Systray::remove(std::size_t index) {
    icons_.erase(icons_.begin() + static_cast<std::ptrdiff_t>(index));
}

bool Systray::read_mapped(xcb_connection_t* c, xcb_window_t window) const {
    auto* reply = xcb_get_property_reply(c, xcb_get_property(c, 0, window, xembed_info_atom_, xembed_info_atom_, 0, 2), nullptr);
    // A client without _XEMBED_INFO is treated as wanting to be shown.
    bool mapped = true;
    if (reply && reply->format == 32 && xcb_get_property_value_length(reply) >= 8) {
        std::uint32_t info[2];
        std::memcpy(info, xcb_get_property_value(reply), sizeof(info));
        mapped = (info[1] & XEMBED_MAPPED) != 0;
    }
    std::free(reply);
    return mapped;
}

void Systray::dock(xcb_connection_t* c, xcb_window_t window) {
    if (window == XCB_WINDOW_NONE || window == owner_ || find(window) || icons_.size() >= MAX_ICONS) return;
    auto* attributes = xcb_get_window_attributes_reply(c, xcb_get_window_attributes(c, window), nullptr);
    if (!attributes) return;
    std::free(attributes);

    const std::uint32_t mask = XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_PROPERTY_CHANGE;
    xcb_change_window_attributes(c, window, XCB_CW_EVENT_MASK, &mask);
    xcb_change_save_set(c, XCB_SET_MODE_INSERT, window);
    xcb_reparent_window(c, window, parent_, 0, 0);
    send_client_message(c, window, XCB_EVENT_MASK_NO_EVENT, window, xembed_atom_, XCB_CURRENT_TIME, XEMBED_EMBEDDED_NOTIFY, 0, owner_, XEMBED_VERSION);
    Icon icon;
    icon.window = window;
    icon.visible = read_mapped(c, window);
    if (icon.visible) xcb_map_window(c, window);
    icons_.push_back(icon);
    xcb_flush(c);
}

bool Systray::handle_event(xcb_connection_t* c, const xcb_generic_event_t* event) {
    if (!active()) return false;
    switch (event->response_type & 0x7f) {
    case XCB_CLIENT_MESSAGE: {
        auto* message = reinterpret_cast<const xcb_client_message_event_t*>(event);
        if (message->window != owner_ || message->type != opcode_atom_ || message->format != 32) return false;
        if (message->data.data32[1] != SYSTEM_TRAY_REQUEST_DOCK) return false;
        const auto before = icons_.size();
        dock(c, message->data.data32[2]);
        return icons_.size() != before;
    }
    case XCB_SELECTION_CLEAR: {
        auto* clear = reinterpret_cast<const xcb_selection_clear_event_t*>(event);
        if (clear->owner != owner_) return false;
        shutdown(c);
        return true;
    }
    case XCB_DESTROY_NOTIFY: {
        auto* destroyed = reinterpret_cast<const xcb_destroy_notify_event_t*>(event);
        for (std::size_t i = 0; i < icons_.size(); ++i)
            if (icons_[i].window == destroyed->window) { remove(i); return true; }
        return false;
    }
    case XCB_REPARENT_NOTIFY: {
        // Only an icon that was taken away from us by its client is dropped;
        // our own reparents may produce stale notifications, so ask the server.
        auto* reparented = reinterpret_cast<const xcb_reparent_notify_event_t*>(event);
        for (std::size_t i = 0; i < icons_.size(); ++i) {
            if (icons_[i].window != reparented->window) continue;
            auto* tree = xcb_query_tree_reply(c, xcb_query_tree(c, reparented->window), nullptr);
            const bool ours = tree && tree->parent == parent_;
            std::free(tree);
            if (ours) return false;
            remove(i);
            return true;
        }
        return false;
    }
    case XCB_PROPERTY_NOTIFY: {
        auto* changed = reinterpret_cast<const xcb_property_notify_event_t*>(event);
        if (changed->atom != xembed_info_atom_) return false;
        auto* icon = find(changed->window);
        if (!icon) return false;
        const bool visible = read_mapped(c, icon->window);
        if (visible == icon->visible) return false;
        icon->visible = visible;
        if (visible) xcb_map_window(c, icon->window);
        else xcb_unmap_window(c, icon->window);
        return true;
    }
    default:
        return false;
    }
}

int Systray::width(int size, int gap) const noexcept {
    const auto count = std::count_if(icons_.begin(), icons_.end(), [](const Icon& icon) { return icon.visible; });
    return count ? static_cast<int>(count) * size + (static_cast<int>(count) - 1) * gap : 0;
}

void Systray::place(xcb_connection_t* c, int x, int y, int size, int gap) {
    for (auto& icon : icons_) {
        if (!icon.visible) continue;
        if (icon.size != size || icon.x != x || icon.y != y) {
            const std::uint32_t values[] = {static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y),
                                            static_cast<std::uint32_t>(size), static_cast<std::uint32_t>(size)};
            xcb_configure_window(c, icon.window, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, values);
            icon.x = x;
            icon.y = y;
            icon.size = size;
        }
        x += size + gap;
    }
}

}
