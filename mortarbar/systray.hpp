#pragma once

#include <cstdint>
#include <vector>
#include <xcb/xcb.h>

namespace mortarbar {

class Systray {
public:
    struct Icon {
        xcb_window_t window = XCB_WINDOW_NONE;
        bool visible = true;
        int x = 0, y = 0, size = 0;
    };

    Systray() = default;
    ~Systray() = default;
    Systray(const Systray&) = delete;
    Systray& operator=(const Systray&) = delete;

    bool init(xcb_connection_t* c, xcb_screen_t* screen, int screen_number);
    void shutdown(xcb_connection_t* c);
    bool active() const noexcept { return owner_ != XCB_WINDOW_NONE; }

    void attach(xcb_connection_t* c, xcb_window_t parent);
    xcb_window_t parent() const noexcept { return parent_ == owner_ ? xcb_window_t{XCB_WINDOW_NONE} : parent_; }

    bool handle_event(xcb_connection_t* c, const xcb_generic_event_t* event);

    int width(int size, int gap) const noexcept;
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
