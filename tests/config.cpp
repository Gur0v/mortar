#include "../mortar/config.hpp"

#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <unistd.h>

void check(bool value) {
    if (!value) std::abort();
}

struct Host {
    unsigned workspace = 99;
    unsigned move = 99;
    std::string workspace_name;
    bool fail = false;
    mortar::Config *config = nullptr;
    const char *path = nullptr;
    bool reenter = false;
    mortar::Split split = mortar::Split::horizontal;
    mortar::Direction direction = mortar::Direction::left;
    int pixels = 0;
    bool closed = false;
    std::uint32_t target = 0;
    std::vector<mortar::Config::WindowAction> window_actions;
    std::vector<mortar::Config::WorkspaceNavigation> navigation;
    std::vector<std::string> arguments;
};

void workspace(void *data, unsigned digit) {
    auto &host = *static_cast<Host *>(data);
    if (host.fail) throw std::runtime_error("failure");
    if (host.reenter) {
        check(!host.config->load(host.path));
        check(host.config->run_binding(0) == mortar::Config::Result::failure);
        check(!host.config->evaluate("1").success);
    }
    host.workspace = digit;
}

void move(void *data, unsigned digit, std::uint32_t target) { auto &host = *static_cast<Host *>(data); host.move = digit; host.target = target; }

void split(void *data, mortar::Split value) { static_cast<Host *>(data)->split = value; }
void focus(void *data, mortar::Direction value) { static_cast<Host *>(data)->direction = value; }
void close_action(void *data, std::uint32_t target) { auto &host = *static_cast<Host *>(data); host.closed = true; host.target = target; }
void spawn(void *data, const std::vector<std::string> &args) {
    auto &host = *static_cast<Host *>(data);
    if (host.fail) throw std::runtime_error("failure");
    host.arguments = args;
}

void window_action(void *data, mortar::Config::WindowAction action, std::uint32_t target) {
    auto &host = *static_cast<Host *>(data);
    if (host.fail) throw std::runtime_error("failure");
    host.window_actions.push_back(action);
    host.target = target;
}

void navigate(void *data, mortar::Config::WorkspaceNavigation action) {
    auto &host = *static_cast<Host *>(data);
    if (host.fail) throw std::runtime_error("failure");
    host.navigation.push_back(action);
}

int main() {
    char path[] = "/tmp/mortar-config-XXXXXX";
    int fd = mkstemp(path);
    check(fd >= 0);
    close(fd);
    auto write = [&](const char *text) { std::ofstream file(path); file << text; check(file.good()); };
    Host host;
    mortar::Config config(&host, workspace, move, split, focus, close_action, spawn, nullptr, nullptr, window_action, navigate);
    host.config = &config;
    host.path = path;
    using Result = mortar::Config::Result;
    check(config.bar_status().empty());
    check(!config.evaluate("1").success);
    check(config.gaps().inner == 0 && config.gaps().outer == 0);
    write("(gaps 5 9)");
    check(config.stage(path) && config.gaps().inner == 0);
    config.commit();
    check(config.gaps().inner == 5 && config.gaps().outer == 9);
    for (const char *invalid : {"(gaps -1 0)", "(gaps 0 65536)", "(gaps 1 2) (error \"bad\")"}) {
        write(invalid);
        check(!config.load(path) && config.gaps().inner == 5 && config.gaps().outer == 9);
    }
    check(!config.evaluate("(gaps 1 2)").success);
    write("#t");
    check(config.load(path) && config.gaps().inner == 0 && config.gaps().outer == 0);
    check(!config.mouse_modifier());
    write("(floating-modifier 64)");
    check(config.stage(path) && config.staged_mouse_modifier() == 64 && !config.mouse_modifier());
    config.commit();
    check(config.mouse_modifier() == 64);
    for (const char *invalid : {"(floating-modifier -1)", "(floating-modifier 256)", "(floating-modifier 'alt)", "(floating-modifier 8) (error \"bad\")"}) {
        write(invalid);
        check(!config.load(path) && config.mouse_modifier() == 64);
    }
    check(!config.evaluate("(floating-modifier 8)").success);
    write("(floating-modifier 0)");
    check(config.load(path) && config.mouse_modifier() == 0);
    write("#t");
    check(config.load(path) && !config.mouse_modifier());
    config.focused_resize([](void *data, mortar::Direction direction, int pixels) {
        auto &host = *static_cast<Host *>(data);
        host.direction = direction;
        host.pixels = pixels;
    });
    check(config.evaluate("(resize-focused 'down -20)").success);
    check(host.direction == mortar::Direction::down && host.pixels == -20);
    check(!config.evaluate("(resize-focused 'down 0)").success);
    check(!config.evaluate("(resize-focused 'bad 20)").success);
    check(config.bar().bottom && config.bar().font == "monospace 10" &&
          config.bar().background == 0x000000 && config.bar().foreground == 0xffffff &&
          config.bar().focused == 0x285577 && config.bar().unfocused == 0x333333);
    check(config.bar().tray_enabled && config.bar().workspace_buttons && !config.bar().wrap_scroll && !config.bar().workspace_colors);
    check(config.bar().height == 0 && config.bar().status_padding == 1 && config.bar().status_edge_padding == 6);
    write("(bar-tray-enabled #f)");
    check(config.stage(path) && !config.staged_bar().tray_enabled && config.bar().tray_enabled);
    config.discard();
    check(config.bar().tray_enabled);
    check(config.load(path) && !config.bar().tray_enabled);
    write("(bar-height 40) (bar-status-padding 4) (bar-status-edge-padding 12) (bar-workspace-buttons #f) (bar-wrap-scroll #t) (bar-mode 'hide) (bar-position 'top) (bar-font \"sans 12\") (bar-colors 1 2 3 4) (bar-output \"left\") (bar-output \"right\")");
    check(config.stage(path) && config.staged_bar().hidden && !config.bar().hidden && !config.staged_bar().bottom && config.staged_bar().font == "sans 12" &&
          config.staged_bar().background == 1 && config.staged_bar().foreground == 2 &&
          config.staged_bar().focused == 3 && config.staged_bar().unfocused == 4 && config.bar().bottom);
    check(config.staged_bar().outputs == std::vector<std::string>({"left", "right"}) && config.bar().outputs.empty());
    check(config.staged_bar().height == 40 && config.staged_bar().status_padding == 4 && config.staged_bar().status_edge_padding == 12 && config.bar().height == 0);
    check(!config.staged_bar().workspace_buttons && config.staged_bar().wrap_scroll && config.bar().workspace_buttons);
    config.discard();
    write("(bar-workspace-colors 0 1 2 3 4 5 6 16777215)");
    check(config.stage(path) && config.staged_bar().workspace_colors == std::array<std::uint32_t, 9>{0, 1, 2, 3, 4, 5, 6, 16777215, 0x2f343a} && !config.bar().workspace_colors);
    write("(bar-workspace-colors 0 1 2 3 4 5 6 7 0)");
    check(config.stage(path) && config.staged_bar().workspace_colors == std::array<std::uint32_t, 9>{0, 1, 2, 3, 4, 5, 6, 7, 0});
    config.discard();
    write("(bar-height 40) (bar-status-padding 4) (bar-status-edge-padding 12) (bar-workspace-buttons #f) (bar-wrap-scroll #t) (bar-mode 'hide) (bar-position 'top) (bar-font \"sans 12\") (bar-colors 1 2 3 4) (bar-output \"left\") (bar-output \"right\")");
    check(config.bar().bottom && config.staged_bar().bottom && config.bar().outputs.empty());
    check(config.load(path) && !config.bar().bottom && config.bar().font == "sans 12");
    check(config.bar().outputs == std::vector<std::string>({"left", "right"}));
    check(!config.bar().workspace_buttons && config.bar().wrap_scroll);
    for (const char *invalid : {"(bar-height 0)", "(bar-height 65536)", "(bar-status-padding -1)", "(bar-status-padding 32768)", "(bar-status-edge-padding 65536)", "(bar-tray-enabled 1)", "(bar-tray-enabled 'yes)", "(bar-workspace-buttons 1)", "(bar-wrap-scroll 'yes)", "(bar-mode 'show)", "(bar-output \"\")", "(bar-output 1)", "(bar-output (string #\\nul))", "(bar-position 'left)", "(bar-font \"\")", "(bar-font 1)",
                                "(bar-font (string #\\nul))", "(bar-colors 0 0 0 #x1000000)",
                                "(bar-colors 0 -1 0 0)", "(bar-workspace-colors 0 0 0 0 0 0 0 0 -1)", "(bar-workspace-colors 0 0 0 0 0 0 0 0 #x1000000)", "(bar-workspace-colors 0 0 0 0 0 0 0 #x1000000)",
                                "(bar-workspace-colors 0 0 0 0 0 0 -1 0)", "(bar-position 'top) (error \"bad\")"}) {
        write(invalid);
        check(!config.load(path) && !config.bar().bottom && config.bar().font == "sans 12");
    }
    check(!config.evaluate("(bar-height 30)").success);
    check(!config.evaluate("(bar-position 'top)").success);
    check(!config.evaluate("(bar-wrap-scroll #f)").success);
    check(!config.evaluate("(bar-tray-enabled #f)").success);
    write("#t");
    check(config.load(path) && config.bar().bottom && config.bar().font == "monospace 10");
    write("(window-rule \"Editor\" 2 (quote floating))");
    check(config.load(path));
    check(config.window_rules().size() == 1 && config.window_rules()[0].workspace == 2 &&
          config.window_rules()[0].floating == true);
    write("(window-rule \"Other\" #f (quote tiled)) (error \"bad\")");
    check(!config.load(path) && config.window_rules().size() == 1 &&
          config.window_rules()[0].window_class == "Editor");
    write("(window-rule \"Other\" #f (quote tiled))");
    check(config.stage(path) && config.window_rules()[0].window_class == "Editor");
    config.commit();
    check(config.window_rules().size() == 1 && !config.window_rules()[0].workspace &&
          config.window_rules()[0].floating == false);
    write("(window-rule \"Bad\" #f #f)");
    check(!config.load(path) && config.window_rules()[0].window_class == "Other");
    write("(window-rule #f 3 'floating \"instance\" \"title\")");
    check(config.stage(path) && config.window_rules()[0].window_class == "Other");
    config.discard();
    check(config.window_rules()[0].window_class == "Other");
    check(config.load(path) && config.window_rules().size() == 1 &&
          !config.window_rules()[0].window_class && config.window_rules()[0].instance == "instance" &&
          config.window_rules()[0].title == "title");
    for (const char *invalid : {"(window-rule #f 1 #f)", "(window-rule #f 1 #f #f #f)",
                                "(window-rule #f 1 #f 1)", "(window-rule #f 1 #f \"\")",
                                "(window-rule #f 1 #f #f (string #\\nul))"}) {
        write(invalid);
        check(!config.load(path) && config.window_rules()[0].title == "title");
    }
    write("(window-rule \"Editor.*\" 1 #f)");
    check(config.load(path));
    check(config.window_rules()[0].matches("Editor.*", {}, {}));
    check(!config.window_rules()[0].matches("EditorX", {}, {}));
    write("(window-rule-regex \"Edit(or)?\" 2 'floating \"^term\" \"file$\")");
    check(config.load(path));
    check(config.window_rules()[0].matches("MyEditor", "terminal", "a file"));
    check(!config.window_rules()[0].matches("MyEditor", "xterminal", "a file"));
    check(!config.window_rules()[0].matches("MyEditor", {}, "a file"));
    write("(window-rule-regex \"[\" 1 #f)");
    check(!config.load(path) && config.window_rules()[0].workspace == 2);
    write("(window-rule-regex #f 3 #f #f \"^(a+)+$\")");
    check(config.load(path));
    std::string hostile(4096, 'a');
    hostile += 'b';
    FILE *errors = std::tmpfile();
    check(errors != nullptr);
    int saved_stderr = dup(STDERR_FILENO);
    check(saved_stderr >= 0 && dup2(fileno(errors), STDERR_FILENO) >= 0);
    check(!config.window_rules()[0].matches({}, {}, "b"));
    check(std::fflush(stderr) == 0 && std::ftell(errors) == 0);
    check(!config.window_rules()[0].matches({}, {}, hostile));
    check(std::fflush(stderr) == 0 && std::ftell(errors) > 0);
    std::rewind(errors);
    char message[256]{};
    check(std::fgets(message, sizeof(message), errors) != nullptr);
    check(std::string(message).find("match limit exceeded") != std::string::npos);
    check(dup2(saved_stderr, STDERR_FILENO) >= 0);
    close(saved_stderr);
    std::fclose(errors);
    write("(bind-key 65 8 (lambda () (workspace 2)))\n"
          "(bind-key 65 8 (lambda () (workspace 5)))\n"
          "(bind-key 66 9 (lambda () (error \"failure\")))\n"
          "(bind-key 67 0 (lambda () (move-to-workspace 7)))\n");
    check(config.load(path));
    auto evaluation = config.evaluate("(begin (define evaluation-value 42) (+ evaluation-value 1))");
    check(evaluation.success && evaluation.text == "43");
    check(config.evaluate("evaluation-value").text == "42");
    check(config.evaluate("(workspace 6)").success && host.workspace == 6);
    config.workspace_names(
        [](void *data, unsigned digit, const std::string &name) { auto &h = *static_cast<Host *>(data); h.workspace = digit; h.workspace_name = name; },
        [](void *data, const std::string &name) { static_cast<Host *>(data)->workspace_name = name; });
    check(config.evaluate("(rename-workspace 0 \"web\")").success && host.workspace == 0 && host.workspace_name == "web");
    check(config.evaluate("(workspace \"web\")").success && host.workspace_name == "web");
    check(!config.evaluate("(rename-workspace 10 \"bad\")").success);
    check(!config.evaluate("(workspace \"\")").success);
    check(!config.evaluate("(workspace (string #\\a #\\nul))").success);
    check(!config.evaluate("(bind-key 70 0 (lambda () #t))").success);
    check(!config.evaluate("(error \"evaluation failure\")").success);
    check(!config.evaluate("(").success);
    check(!config.evaluate("(make-string 10000 #\\x)").success);
    check(config.evaluate("42").success);
    check(config.evaluate("(begin (use-modules (srfi srfi-9) (srfi srfi-9 gnu)) (define saved-port #f) "
                          "(define-record-type <capture> (make-capture) capture?) "
                          "(set-record-type-printer! <capture> "
                          "(lambda (value port) (set! saved-port port) (display \"ok\" port))) "
                          "(make-capture))").success);
    check(!config.evaluate("(begin (display \"bad\" saved-port) (force-output saved-port))").success);
    scm_gc();
    check(config.bindings().size() == 3);
    check(config.bindings()[0].keysym == 65 && config.bindings()[0].modifiers == 8);
    check(config.run_binding(config.bindings()[0].callback) == Result::success && host.workspace == 5);
    check(config.run_binding(config.bindings()[1].callback) == Result::failure);
    check(config.run_binding(2) == Result::success && host.move == 7);
    check(config.run_binding(3) == Result::absent);
    host.reenter = true;
    check(config.run_binding(0) == Result::success);
    host.reenter = false;
    check(config.evaluate("(move-to-workspace 7)").success && host.move == 7);
    host.fail = true;
    check(config.run_binding(0) == Result::failure);
    host.fail = false;
    write("(bind-key 67 0 (lambda () (workspace 8))) (error \"bad\")");
    check(!config.load(path));
    scm_gc();
    check(config.bindings().size() == 3 && config.bindings()[0].keysym == 65);
    check(config.run_binding(0) == Result::success && host.workspace == 5);
    write("(bind-key 67 0 (lambda () (workspace 8)))");
    check(config.stage(path));
    scm_gc();
    check(config.staged_bindings().size() == 1 && config.staged_bindings()[0].keysym == 67);
    check(config.run_binding(0) == Result::success && host.workspace == 5);
    config.discard();
    check(config.run_binding(0) == Result::success && host.workspace == 5);
    check(config.stage(path));
    scm_gc();
    config.commit();
    check(config.run_binding(0) == Result::success && host.workspace == 8);
    write("(bind-key 65 8 (lambda () (workspace 5)))");
    check(config.load(path));
    write("(bind-key 0 0 (lambda () #t))");
    check(!config.load(path));
    write("(bind-key 65 65536 (lambda () #t))");
    check(!config.load(path));
    write("(bind-key 65 0 42)");
    check(!config.load(path));
    write("(bind-key '(alt shift j) (lambda () (workspace 6))) "
          "(bind-key '(control mod4 Return) (lambda () #t))");
    check(config.load(path) && config.bindings().size() == 2);
    check(config.bindings()[0].keysym == 106 && config.bindings()[0].modifiers == 1 &&
          config.bindings()[0].dynamic_alt);
    check(config.run_binding(0) == Result::success && host.workspace == 6);
    check(config.bindings()[1].keysym == 0xff0d && config.bindings()[1].modifiers == 68);
    for (const char *invalid : {"(bind-key '() (lambda () #t))", "(bind-key '(alt) (lambda () #t))",
                                "(bind-key '(j k) (lambda () #t))", "(bind-key '(not-a-keysym) (lambda () #t))",
                                "(bind-key '(alt 5) (lambda () #t))", "(bind-key '(alt . j) (lambda () #t))"}) {
        write(invalid);
        check(!config.load(path) && config.bindings().size() == 2);
    }
    write("(bind-key 65 8 (lambda () (workspace 5)))");
    check(config.load(path));
    host.workspace = 4;
    write("(workspace 8)");
    check(!config.load(path) && host.workspace == 4);
    write("(move-to-workspace 8)");
    check(!config.load(path) && host.move == 7);
    for (const char *obsolete : {"(bind-workspace 1 (lambda () #t))", "(bind-move-workspace 1 (lambda () #t))"}) {
        write(obsolete);
        check(!config.load(path));
    }
    write("(throw 'misc-error)");
    check(!config.load(path));
    write("(bind-key 1 0 (lambda () (split 'vertical) (focus 'down) (close) (spawn \"printf\" \"a b\" \"\"))) "
          "(bind-key 2 0 (lambda () (spawn 5))) "
          "(bind-key 3 0 (lambda () (spawn \"\"))) "
          "(bind-key 4 0 (lambda () (split 'bad))) "
          "(bind-key 5 0 (lambda () (focus 'bad))) "
          "(bind-key 6 0 (lambda () (spawn \"ok\" (string #\\nul))))");
    check(config.load(path));
    check(config.run_binding(0) == Result::success);
    check(host.split == mortar::Split::vertical && host.direction == mortar::Direction::down && host.closed);
    check(host.arguments == std::vector<std::string>({"printf", "a b", ""}));
    for (unsigned i = 1; i < 6; ++i) check(config.run_binding(i) == Result::failure);
    host.fail = true;
    check(config.run_binding(0) == Result::failure);
    host.fail = false;
    write("(split 'horizontal)");
    check(!config.load(path));
    write("(focus 'left)");
    check(!config.load(path));
    write("(close)");
    check(!config.load(path));
    write("(spawn \"true\")");
    check(!config.load(path));
    write("#t");
    check(config.load(path));
    check(config.bindings().empty() && config.run_binding(0) == Result::absent);
    check(!config.load("/nonexistent/mortar-config"));
    write("(bar-status \"program\" \"a b\" \"\")");
    check(config.load(path));
    check(config.bar_status() == std::vector<std::string>({"program", "a b", ""}));
    write("(bar-status \"other\") (error \"bad\")");
    check(!config.load(path) && config.bar_status()[0] == "program");
    write("(bar-status \"other\")");
    check(config.stage(path) && config.bar_status()[0] == "program");
    config.discard();
    check(config.bar_status()[0] == "program");
    write("(bar-status \"\")");
    check(!config.load(path));
    write("(bar-status 42)");
    check(!config.load(path));
    check(!config.evaluate("(bar-status \"bad\")").success);
    write("#t");
    check(config.load(path) && config.bar_status().empty());
    check(config.border().width == 0 && config.border().focused == 0x4c7899 &&
          config.border().unfocused == 0x333333);
    write("(border 0 #x123456 #xabcdef) (bar-status \"kept\")");
    check(config.stage(path));
    check(config.staged_border().width == 0 && config.staged_border().focused == 0x123456 &&
          config.staged_border().unfocused == 0xabcdef && config.border().width == 0);
    config.discard();
    check(config.border().width == 0 && config.staged_border().width == 0);
    check(config.load(path));
    check(config.border().width == 0 && config.bar_status()[0] == "kept");
    write("(border 65535 0 #xffffff) (error \"bad\")");
    check(!config.load(path) && config.border().focused == 0x123456 && config.bar_status()[0] == "kept");
    write("(border 65535 0 #xffffff)");
    check(config.stage(path) && config.staged_border().width == 65535);
    config.commit();
    check(config.border().width == 65535 && config.border().focused == 0 &&
          config.border().unfocused == 0xffffff);
    for (const char *invalid : {"(border -1 0 0)", "(border 65536 0 0)",
                                "(border 1 -1 0)", "(border 1 0 #x1000000)",
                                "(border 1 0 #f)"}) {
        write(invalid);
        check(!config.load(path) && config.border().width == 65535);
    }
    write("(border 2 #x285577 #x222222 #xff0000)");
    check(config.load(path) && config.border().urgent == 0xff0000);
    write("(border 2 0 0 #x1000000)");
    check(!config.load(path) && config.border().urgent == 0xff0000);
    write("(border 2 0 0)");
    check(config.load(path) && !config.border().urgent);
    check(!config.evaluate("(border 1 0 0)").success);
    write("(bind-key 1 0 (lambda () (toggle-split) (focus-mode-toggle) (floating-toggle) (scratchpad-move) (scratchpad-show) (fullscreen-toggle)))");
    check(config.load(path) && config.run_binding(0) == Result::success);
    check(host.window_actions == std::vector<mortar::Config::WindowAction>({
        mortar::Config::WindowAction::toggle_split, mortar::Config::WindowAction::focus_mode_toggle, mortar::Config::WindowAction::floating, mortar::Config::WindowAction::scratch_move,
        mortar::Config::WindowAction::scratch_show, mortar::Config::WindowAction::fullscreen}));
    host.fail = true;
    check(config.run_binding(0) == Result::failure);
    host.fail = false;
    check(config.evaluate("(move-to-workspace 3 42)").success && host.move == 3 && host.target == 42);
    check(!config.evaluate("(move-to-workspace 3 0)").success);
    for (const char *action : {"close", "floating-toggle", "fullscreen-toggle", "scratchpad-move"}) {
        check(config.evaluate(std::string("(") + action + " 42)").success && host.target == 42);
        for (const char *value : {"0", "-1", "4294967296", "#f", "'bad"})
            check(!config.evaluate(std::string("(") + action + " " + value + ")").success);
    }
    for (const char *action : {"(toggle-split)", "(focus-mode-toggle)", "(floating-toggle)", "(scratchpad-move)", "(scratchpad-show)", "(fullscreen-toggle)", "(exit)"}) {
        write(action);
        check(!config.load(path));
        check(config.evaluate(action).success);
    }
    check(host.window_actions.back() == mortar::Config::WindowAction::exit);
    write("(bind-key 1 0 (lambda () (exit)))");
    check(config.load(path) && config.run_binding(0) == Result::success);
    check(host.window_actions.back() == mortar::Config::WindowAction::exit);
    write("(restart)");
    check(!config.load(path));
    check(config.evaluate("(restart)").success);
    check(host.window_actions.back() == mortar::Config::WindowAction::restart && host.target == 0);
    check(!config.evaluate("(restart 1)").success);
    write("(bind-key 1 0 (lambda () (restart)))");
    check(config.load(path) && config.run_binding(0) == Result::success);
    check(host.window_actions.back() == mortar::Config::WindowAction::restart);
    host.fail = true;
    check(!config.evaluate("(restart)").success);
    host.fail = false;
    write("(reload)");
    check(!config.load(path));
    check(config.evaluate("(reload)").success);
    check(host.window_actions.back() == mortar::Config::WindowAction::reload && host.target == 0);
    check(!config.evaluate("(reload 1)").success);
    write("(bind-key 1 0 (lambda () (reload)))");
    check(config.load(path) && config.run_binding(0) == Result::success);
    check(host.window_actions.back() == mortar::Config::WindowAction::reload && host.target == 0);
    host.fail = true;
    check(!config.evaluate("(reload)").success);
    host.fail = false;
    for (const char *action : {"(focus-output-next)", "(focus-output-previous)", "(move-to-output-next)", "(move-to-output-previous)"}) {
        write(action);
        check(!config.load(path));
        check(config.evaluate(action).success);
    }
    using WindowAction = mortar::Config::WindowAction;
    check(std::vector<WindowAction>(host.window_actions.end() - 4, host.window_actions.end()) ==
          std::vector<WindowAction>({WindowAction::focus_output_next, WindowAction::focus_output_previous,
                                     WindowAction::move_output_next, WindowAction::move_output_previous}));
    check(config.evaluate("(focus-parent)").success);
    check(host.window_actions.back() == WindowAction::focus_parent);
    check(config.evaluate("(focus-child)").success);
    check(host.window_actions.back() == WindowAction::focus_child);
    check(config.evaluate("(focus-sibling-next)").success);
    check(config.evaluate("(focus-sibling-previous)").success);
    check(host.window_actions[host.window_actions.size() - 2] == WindowAction::focus_sibling_next);
    check(host.window_actions.back() == WindowAction::focus_sibling_previous);
    write("(focus-sibling-next)");
    check(!config.load(path));
    host.fail = true;
    check(!config.evaluate("(focus-output-next)").success);
    host.fail = false;
    for (const char *action : {"(workspace-next)", "(workspace-previous)", "(workspace-back-and-forth)"}) {
        write(action);
        check(!config.load(path));
        check(config.evaluate(action).success);
    }
    using Navigation = mortar::Config::WorkspaceNavigation;
    check(host.navigation == std::vector<Navigation>({Navigation::next, Navigation::previous, Navigation::back_and_forth}));
    host.fail = true;
    check(!config.evaluate("(workspace-next)").success);
    host.fail = false;
    write("#t");
    check(config.load(path) && config.border().width == 0);
    std::remove(path);
}
