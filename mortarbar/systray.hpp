#pragma once

#include <cstdint>
#include <vector>
#include <xcb/xcb.h>

namespace mortarbar {

// System tray host implementing the freedesktop.org System Tray Protocol
// (_NET_SYSTEM_TRAY_S<n> selection, REQUEST_DOCK) with XEmbed embedding.
//
// Icons are real X windows reparented into a "parent" window (normally one
// bar window). The owner of this class decides where the icons go with
// attach() and place().
class Systray {
public:
    struct Icon {
        xcb_window_t window = XCB_WINDOW_NONE;
        bool visible = true;  // XEMBED_MAPPED flag from _XEMBED_INFO
        int x = 0, y = 0, size = 0;  // last configured geometry (size 0: unplaced)
    };

    Systray() = default;
    ~Systray() = default;
    Systray(const Systray&) = delete;
    Systray& operator=(const Systray&) = delete;

    // Acquires the tray selection and announces it. Returns false if the
    // selection is already owned or the tray cannot be set up.
    bool init(xcb_connection_t* c, xcb_screen_t* screen, int screen_number);
    // Gives embedded icons back to the root window and releases the selection.
    void shutdown(xcb_connection_t* c);
    bool active() const noexcept { return owner_ != XCB_WINDOW_NONE; }

    // Reparents all icons into `parent`; XCB_WINDOW_NONE parks them in the
    // (never mapped) selection owner window so they survive without a bar.
    void attach(xcb_connection_t* c, xcb_window_t parent);
    xcb_window_t parent() const noexcept { return parent_ == owner_ ? xcb_window_t{XCB_WINDOW_NONE} : parent_; }

    // Processes one X event. Returns true if the icon set or visibility
    // changed, so the layout must be redrawn.
    bool handle_event(xcb_connection_t* c, const xcb_generic_event_t* event);

    // Width needed for the visible icons, 0 if there are none.
    int width(int size, int gap) const noexcept;
    // Positions the visible icons left to right starting at x.
    void place(xcb_connection_t* c, int x, int y, int size, int gap);

    const std::vector<Icon>& icons() const noexcept { return icons_; }

private:
    void dock(xcb_connection_t* c, xcb_window_t window);
    void remove(std::size_t index);
    Icon* find(xcb_window_t window);
    bool read_mapped(xcb_connection_t* c, xcb_window_t window) const;

    xcb_window_t root_ = XCB_WINDOW_NONE;
    xcb_window_t owner_ = XCB_WINDOW_NONE;
    xcb_window_t parent_ = XCB_WINDOW_NONE;
    xcb_atom_t opcode_atom_ = XCB_ATOM_NONE;
    xcb_atom_t xembed_atom_ = XCB_ATOM_NONE;
    xcb_atom_t xembed_info_atom_ = XCB_ATOM_NONE;
    std::vector<Icon> icons_;
};

}
