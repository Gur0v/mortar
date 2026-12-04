#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace mortar {

struct Rect {
    int x;
    int y;
    int width;
    int height;
    bool operator==(const Rect &) const = default;
};

enum class Split { horizontal, vertical };
enum class Direction { left, right, up, down };

struct Placement {
    std::uint32_t window;
    Rect bounds;
    bool operator==(const Placement &) const = default;
};

struct LayoutSnapshot {
    bool leaf;
    std::uint32_t window;
    Split direction;
    std::vector<LayoutSnapshot> children;
    std::vector<std::size_t> focus_order;
    std::vector<double> weights;
    bool resized;
    bool operator==(const LayoutSnapshot &) const = default;
};

class Layout {
public:
    LayoutSnapshot snapshot() const;
    static Layout restore(const LayoutSnapshot &snapshot);
    static Layout leaf(std::uint32_t window);
    static Layout split(Split direction, std::vector<Layout> children = {});
    bool insert(Layout child);
    bool insert_after(std::uint32_t focused, Layout child);
    bool set_split(std::uint32_t focused, Split direction);
    bool toggle_split(std::uint32_t focused);
    std::uint32_t neighbor(std::uint32_t focused, Direction direction, bool wrap = true) const;
    std::uint32_t sibling(std::uint32_t focused, bool previous) const;
    bool focus(std::uint32_t window);
    bool select_parent(std::uint32_t window);
    bool select_child();
    const std::optional<std::vector<std::size_t>> &selected_path() const { return selected_path_; }
    void clear_selection() { selected_path_.reset(); }
    std::optional<std::vector<std::size_t>> window_path(std::uint32_t window) const;
    std::optional<std::vector<std::size_t>> parent_path(const std::vector<std::size_t> &path) const;
    bool remove(std::uint32_t window);
    bool move(std::uint32_t window, Direction direction);
    bool drop(std::uint32_t window, std::uint32_t target, std::optional<Direction> edge);
    bool replace(std::uint32_t window, std::uint32_t replacement);
    bool resize(std::uint32_t window, Direction direction, int pixels, Rect bounds, bool clamp = false);

    bool resize_focused(std::uint32_t window, Direction direction, int pixels, Rect bounds);
    bool move_divider(std::uint32_t window, Direction direction, int pixels, Rect bounds);
    bool contains(std::uint32_t window) const;
    std::vector<Placement> geometry(Rect bounds) const;

private:
    bool resize_impl(std::uint32_t window, Direction direction, int pixels, Rect bounds, bool clamp, bool ancestors, std::size_t max_depth);
    Layout(bool leaf, std::uint32_t window, Split direction, std::vector<Layout> children);
    void arrange(Rect bounds, std::vector<Placement> &result) const;
    void identities(std::vector<std::uint32_t> &result) const;

    bool leaf_;
    std::uint32_t window_;
    Split direction_;
    std::vector<Layout> children_;
    std::vector<std::size_t> focus_order_;
    std::vector<double> weights_;
    bool resized_ = false;
    std::optional<std::vector<std::size_t>> selected_path_;
};

}
