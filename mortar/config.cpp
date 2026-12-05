#include "config.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <utility>
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <xkbcommon/xkbcommon.h>

#ifdef __clang__
#pragma clang diagnostic ignored "-Wdeprecated-volatile"
#endif

namespace mortar {

struct RuleRegex {
    std::unique_ptr<pcre2_code, decltype(&pcre2_code_free)> code{nullptr, pcre2_code_free};

    explicit RuleRegex(const std::string &pattern) {
        int error;
        PCRE2_SIZE offset;
        code.reset(pcre2_compile(reinterpret_cast<PCRE2_SPTR>(pattern.data()), pattern.size(),
                                 PCRE2_UTF | PCRE2_UCP, &error, &offset, nullptr));
        if (!code) throw std::invalid_argument("invalid regular expression");
    }

    bool matches(std::string_view value) const {
        std::unique_ptr<pcre2_match_data, decltype(&pcre2_match_data_free)> data{
            pcre2_match_data_create_from_pattern(code.get(), nullptr), pcre2_match_data_free};
        std::unique_ptr<pcre2_match_context, decltype(&pcre2_match_context_free)> context{
            pcre2_match_context_create(nullptr), pcre2_match_context_free};
        if (!data || !context) {
            std::fprintf(stderr, "mortar: window rule regex match allocation failed\n");
            return false;
        }
        pcre2_set_match_limit(context.get(), 10000);
        pcre2_set_depth_limit(context.get(), 1000);
        pcre2_set_heap_limit(context.get(), 1024);
        int result = pcre2_match(code.get(), reinterpret_cast<PCRE2_SPTR>(value.data()), value.size(), 0, 0,
                                 data.get(), context.get());
        if (result < 0 && result != PCRE2_ERROR_NOMATCH) {
            PCRE2_UCHAR message[256];
            if (pcre2_get_error_message(result, message, sizeof(message)) >= 0)
                std::fprintf(stderr, "mortar: window rule regex match failed: %s (%d)\n", message, result);
            else std::fprintf(stderr, "mortar: window rule regex match failed: error %d\n", result);
        }
        return result >= 0;
    }
};

bool Config::WindowRule::matches(std::optional<std::string_view> class_name,
                                 std::optional<std::string_view> instance_name,
                                 std::optional<std::string_view> window_title) const {
    auto match = [](const auto &criterion, const auto &pattern, const auto &value) {
        return !criterion || (value && (pattern ? pattern->matches(*value) : *value == *criterion));
    };
    return match(window_class, class_regex, class_name) && match(instance, instance_regex, instance_name) &&
           match(title, title_regex, window_title);
}

struct ConfigRuntime {
    Config *config;
    std::vector<Config::Binding> bindings;
    std::vector<SCM> callbacks;
    std::vector<std::string> bar_status;
    Config::Gaps gaps;
    Config::Border border;
    Config::Bar bar;
    std::optional<std::uint16_t> mouse_modifier;
    std::vector<Config::WindowRule> window_rules;
    const char *path;
    SCM callback;
    SCM previous_module;
    SCM module;
    SCM output_port_value;
    const std::string *expression;
    std::string *output;
    bool changed_module;
    bool failed;

    static thread_local ConfigRuntime *active;

    static unsigned digit(SCM value) {
        if (!scm_is_integer(value) || scm_is_false(scm_geq_p(value, scm_from_int(0))) ||
            scm_is_false(scm_leq_p(value, scm_from_int(9)))) {
            scm_out_of_range("workspace digit", value);
        }
        return scm_to_uint(value);
    }

    static SCM floating_modifier(SCM modifiers) {
        if (!active || !active->path)
            scm_misc_error("floating-modifier", "setting is only allowed while loading", SCM_EOL);
        if (!scm_is_unsigned_integer(modifiers, 0, 0xff))
            scm_out_of_range("floating-modifier", modifiers);
        active->mouse_modifier = static_cast<std::uint16_t>(scm_to_uint(modifiers));
        return SCM_UNSPECIFIED;
    }

    static SCM bind_key(SCM keysym, SCM modifiers, SCM procedure) {
        if (!active || !active->path) {
            scm_misc_error("bind-key", "binding is only allowed while loading", SCM_EOL);
        }
        std::uint32_t key = 0;
        std::uint16_t mods = 0;
        bool dynamic_alt = false;
        if (SCM_UNBNDP(procedure)) {
            procedure = modifiers;
            if (!scm_is_true(scm_list_p(keysym)) || scm_is_null(keysym))
                scm_wrong_type_arg_msg("bind-key", 1, keysym, "nonempty list of symbols");
            SCM list = keysym;
            while (scm_is_pair(list)) {
                SCM part = scm_car(list);
                if (!scm_is_symbol(part)) scm_wrong_type_arg_msg("bind-key", 1, part, "symbol");
                if (scm_is_eq(part, scm_from_utf8_symbol("alt"))) dynamic_alt = true;
                else if (scm_is_eq(part, scm_from_utf8_symbol("shift"))) mods |= 1;
                else if (scm_is_eq(part, scm_from_utf8_symbol("control"))) mods |= 4;
                else if (scm_is_eq(part, scm_from_utf8_symbol("mod1"))) mods |= 8;
                else if (scm_is_eq(part, scm_from_utf8_symbol("mod2"))) mods |= 16;
                else if (scm_is_eq(part, scm_from_utf8_symbol("mod3"))) mods |= 32;
                else if (scm_is_eq(part, scm_from_utf8_symbol("mod4"))) mods |= 64;
                else if (scm_is_eq(part, scm_from_utf8_symbol("mod5"))) mods |= 128;
                else {
                    if (key) scm_misc_error("bind-key", "multiple key symbols", SCM_EOL);
                    SCM name = scm_symbol_to_string(part);
                    size_t length = 0;
                    char *text = scm_to_utf8_stringn(name, &length);
                    if (std::strlen(text) == length) key = xkb_keysym_from_name(text, XKB_KEYSYM_NO_FLAGS);
                    std::free(text);
                    if (!key) scm_misc_error("bind-key", "unknown key symbol", SCM_EOL);
                }
                list = scm_cdr(list);
            }
            if (!key) scm_misc_error("bind-key", "missing key symbol", SCM_EOL);
        } else {
            if (!scm_is_unsigned_integer(keysym, 1, UINT32_MAX)) scm_out_of_range("bind-key", keysym);
            if (!scm_is_unsigned_integer(modifiers, 0, 0xff)) scm_out_of_range("bind-key", modifiers);
            key = scm_to_uint32(keysym);
            mods = static_cast<std::uint16_t>(scm_to_uint(modifiers));
        }
        if (scm_is_false(scm_procedure_p(procedure))) {
            scm_wrong_type_arg_msg("bind-key", 0, procedure, "procedure");
        }
        for (std::size_t i = 0; i < active->bindings.size(); ++i) {
            if (active->bindings[i].keysym == key && active->bindings[i].modifiers == mods &&
                active->bindings[i].dynamic_alt == dynamic_alt) {
                auto binding = active->bindings[i];
                scm_gc_protect_object(procedure);
                scm_gc_unprotect_object(active->callbacks[binding.callback]);
                active->callbacks[binding.callback] = procedure;
                active->bindings.erase(active->bindings.begin() + static_cast<std::ptrdiff_t>(i));
                active->bindings.push_back(binding);
                return SCM_UNSPECIFIED;
            }
        }
        bool failed = false;
        try {
            if (active->callbacks.size() >= UINT32_MAX) throw std::bad_alloc();
            active->bindings.push_back({key, mods, static_cast<std::uint32_t>(active->callbacks.size()), dynamic_alt});
            try {
                active->callbacks.push_back(procedure);
            } catch (...) {
                active->bindings.pop_back();
                throw;
            }
        } catch (...) {
            failed = true;
        }
        if (failed) scm_misc_error("bind-key", "cannot register binding", SCM_EOL);
        scm_gc_protect_object(procedure);
        return SCM_UNSPECIFIED;
    }

    static SCM action(SCM value, bool move_action, SCM target_value = SCM_UNDEFINED) {
        if (!active) {
            scm_misc_error("workspace action", "no active configuration", SCM_EOL);
        }
        if (active->path) {
            scm_misc_error("workspace action", "action is not allowed while loading", SCM_EOL);
        }
        unsigned index = digit(value);
        Config *config = active->config;
        auto window = target(target_value, "move-to-workspace");
        bool available = move_action ? config->move_workspace_ != nullptr : config->workspace_ != nullptr;
        bool failed = false;
        try {
            if (available) {
                if (move_action) config->move_workspace_(config->host_, index, window);
                else config->workspace_(config->host_, index);
            }
        } catch (...) {
            failed = true;
        }
        if (failed || !available) {
            scm_misc_error("workspace action", "native action failed", SCM_EOL);
        }
        return SCM_UNSPECIFIED;
    }

    static SCM named_workspace(SCM value, SCM name) {
        const bool rename = !SCM_UNBNDP(name);
        const char *operation = rename ? "rename-workspace" : "workspace";
        require_action(operation);
        unsigned index = rename ? digit(value) : 0;
        SCM text_value = rename ? name : value;
        if (!scm_is_string(text_value)) scm_wrong_type_arg_msg(operation, rename ? 2 : 1, text_value, "string");
        size_t length = 0;
        char *text = scm_to_utf8_stringn(text_value, &length);
        bool failed = !length || length > 4096 || std::memchr(text, 0, length);
        try {
            if (!failed) {
                std::string name_string(text, length);
                if (rename && active->config->rename_workspace_)
                    active->config->rename_workspace_(active->config->host_, index, name_string);
                else if (!rename && active->config->switch_workspace_name_)
                    active->config->switch_workspace_name_(active->config->host_, name_string);
                else failed = true;
            }
        } catch (...) { failed = true; }
        std::free(text);
        if (failed) scm_misc_error(operation, "invalid name or native action failed", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static SCM workspace_action(SCM value) {
        return scm_is_string(value) ? named_workspace(value, SCM_UNDEFINED) : action(value, false);
    }
    static SCM rename_workspace(SCM value, SCM name) { return named_workspace(value, name); }
    static SCM move_action(SCM value, SCM window) { return action(value, true, window); }

    static void require_action(const char *name) {
        if (!active || active->path) scm_misc_error(name, "action is only allowed in a binding", SCM_EOL);
    }

    static SCM workspace_navigation(const char *name, Config::WorkspaceNavigation action) {
        require_action(name);
        bool failed = false;
        try {
            if (active->config->workspace_navigation_) active->config->workspace_navigation_(active->config->host_, action);
            else failed = true;
        } catch (...) { failed = true; }
        if (failed) scm_misc_error(name, "native action failed", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static SCM workspace_next() { return workspace_navigation("workspace-next", Config::WorkspaceNavigation::next); }
    static SCM workspace_previous() { return workspace_navigation("workspace-previous", Config::WorkspaceNavigation::previous); }
    static SCM workspace_back_and_forth() { return workspace_navigation("workspace-back-and-forth", Config::WorkspaceNavigation::back_and_forth); }

    static SCM split_action(SCM value) {
        require_action("split");
        Split direction;
        if (scm_is_eq(value, scm_from_utf8_symbol("horizontal"))) direction = Split::horizontal;
        else if (scm_is_eq(value, scm_from_utf8_symbol("vertical"))) direction = Split::vertical;
        else scm_wrong_type_arg_msg("split", 1, value, "horizontal or vertical symbol");
        bool failed = false;
        try {
            if (active->config->split_) active->config->split_(active->config->host_, direction);
            else failed = true;
        } catch (...) { failed = true; }
        if (failed) scm_misc_error("split", "native action failed", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static Direction direction(SCM value, const char *name) {
        if (scm_is_eq(value, scm_from_utf8_symbol("left"))) return Direction::left;
        if (scm_is_eq(value, scm_from_utf8_symbol("right"))) return Direction::right;
        if (scm_is_eq(value, scm_from_utf8_symbol("up"))) return Direction::up;
        if (scm_is_eq(value, scm_from_utf8_symbol("down"))) return Direction::down;
        scm_wrong_type_arg_msg(name, 1, value, "direction symbol");
        return Direction::left;
    }

    static SCM directional_action(SCM value, bool move) {
        const char *name = move ? "move" : "focus";
        require_action(name);
        auto dir = direction(value, name);
        bool failed = false;
        try {
            auto function = move ? active->config->move_ : active->config->focus_;
            if (function) function(active->config->host_, dir);
            else failed = true;
        } catch (...) { failed = true; }
        if (failed) scm_misc_error(name, "native action failed", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static SCM focus_action(SCM value) { return directional_action(value, false); }
    static SCM move_direction_action(SCM value) { return directional_action(value, true); }

    static SCM resize_action(SCM value, SCM amount) {
        require_action("resize");
        auto dir = direction(value, "resize");
        if (!scm_is_signed_integer(amount, -65535, 65535) || scm_is_true(scm_zero_p(amount)))
            scm_out_of_range("resize", amount);
        int pixels = scm_to_int(amount);
        bool failed = false;
        try {
            if (active->config->resize_) active->config->resize_(active->config->host_, dir, pixels);
            else failed = true;
        } catch (...) { failed = true; }
        if (failed) scm_misc_error("resize", "native action failed", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static SCM move_divider_action(SCM value, SCM amount) {
        require_action("move-divider");
        auto dir = direction(value, "move-divider");
        if (!scm_is_signed_integer(amount, 1, 65535)) scm_out_of_range("move-divider", amount);
        bool failed = false;
        try {
            if (active->config->divider_move_) active->config->divider_move_(active->config->host_, dir, scm_to_int(amount));
            else failed = true;
        } catch (...) { failed = true; }
        if (failed) scm_misc_error("move-divider", "native action failed", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static SCM resize_focused_action(SCM value, SCM amount) {
        require_action("resize-focused");
        auto dir = direction(value, "resize-focused");
        if (!scm_is_signed_integer(amount, -65535, 65535) || scm_is_true(scm_zero_p(amount)))
            scm_out_of_range("resize-focused", amount);
        bool failed = false;
        try {
            if (active->config->focused_resize_) active->config->focused_resize_(active->config->host_, dir, scm_to_int(amount));
            else failed = true;
        } catch (...) { failed = true; }
        if (failed) scm_misc_error("resize-focused", "native action failed", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static std::uint32_t target(SCM value, const char *name) {
        if (SCM_UNBNDP(value)) return 0;
        if (!scm_is_unsigned_integer(value, 1, UINT32_MAX)) scm_out_of_range(name, value);
        return scm_to_uint32(value);
    }

    static SCM close_action(SCM value) {
        require_action("close");
        auto window = target(value, "close");
        bool failed = false;
        try {
            if (active->config->close_) active->config->close_(active->config->host_, window);
            else failed = true;
        } catch (...) { failed = true; }
        if (failed) scm_misc_error("close", "native action failed", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static SCM window_action(const char *name, Config::WindowAction action, SCM value = SCM_UNDEFINED) {
        require_action(name);
        auto window = target(value, name);
        bool failed = false;
        try {
            if (active->config->window_action_) active->config->window_action_(active->config->host_, action, window);
            else failed = true;
        } catch (...) { failed = true; }
        if (failed) scm_misc_error(name, "native action failed", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static SCM toggle_split() { return window_action("toggle-split", Config::WindowAction::toggle_split); }
    static SCM focus_mode_toggle() { return window_action("focus-mode-toggle", Config::WindowAction::focus_mode_toggle); }
    static SCM focus_parent() { return window_action("focus-parent", Config::WindowAction::focus_parent); }
    static SCM focus_child() { return window_action("focus-child", Config::WindowAction::focus_child); }
    static SCM focus_sibling_next() { return window_action("focus-sibling-next", Config::WindowAction::focus_sibling_next); }
    static SCM focus_sibling_previous() { return window_action("focus-sibling-previous", Config::WindowAction::focus_sibling_previous); }
    static SCM floating_toggle(SCM value) { return window_action("floating-toggle", Config::WindowAction::floating, value); }
    static SCM scratchpad_move(SCM value) { return window_action("scratchpad-move", Config::WindowAction::scratch_move, value); }
    static SCM scratchpad_show() { return window_action("scratchpad-show", Config::WindowAction::scratch_show); }
    static SCM fullscreen_toggle(SCM value) { return window_action("fullscreen-toggle", Config::WindowAction::fullscreen, value); }
    static SCM exit_action() { return window_action("exit", Config::WindowAction::exit); }
    static SCM restart_action() { return window_action("restart", Config::WindowAction::restart); }
    static SCM reload_action() { return window_action("reload", Config::WindowAction::reload); }
    static SCM focus_output_next() { return window_action("focus-output-next", Config::WindowAction::focus_output_next); }
    static SCM focus_output_previous() { return window_action("focus-output-previous", Config::WindowAction::focus_output_previous); }
    static SCM move_output_next() { return window_action("move-to-output-next", Config::WindowAction::move_output_next); }
    static SCM move_output_previous() { return window_action("move-to-output-previous", Config::WindowAction::move_output_previous); }

    struct SpawnArguments {
        SCM values;
        std::vector<std::string> arguments;
        bool failed;
    };

    static SCM collect_spawn(void *data) {
        auto *state = static_cast<SpawnArguments *>(data);
        for (SCM rest = state->values; scm_is_pair(rest); rest = scm_cdr(rest)) {
            SCM value = scm_car(rest);
            if (!scm_is_string(value)) scm_wrong_type_arg_msg("spawn", 0, value, "string");
            size_t length = 0;
            char *text = scm_to_utf8_stringn(value, &length);
            bool invalid = std::memchr(text, '\0', length) != nullptr;
            bool failed = false;
            try {
                if (!invalid) state->arguments.emplace_back(text, length);
            } catch (...) { failed = true; }
            std::free(text);
            if (invalid || failed) scm_misc_error("spawn", "invalid argument or allocation failure", SCM_EOL);
        }
        return SCM_UNSPECIFIED;
    }

    static SCM spawn_error(void *data, SCM, SCM) {
        static_cast<SpawnArguments *>(data)->failed = true;
        return SCM_UNSPECIFIED;
    }

    static SCM spawn_action(SCM values) {
        require_action("spawn");
        if (scm_is_null(values)) scm_misc_error("spawn", "expected executable", SCM_EOL);
        bool failed = false;
        {
            SpawnArguments state{values, {}, false};
            scm_c_catch(SCM_BOOL_T, collect_spawn, &state, spawn_error, &state, nullptr, nullptr);
            if (!state.failed && !state.arguments.front().empty()) {
                try {
                    if (active->config->spawn_) active->config->spawn_(active->config->host_, state.arguments);
                    else state.failed = true;
                } catch (...) { state.failed = true; }
            } else state.failed = true;
            failed = state.failed;
        }
        if (failed) scm_misc_error("spawn", "invalid arguments or native action failed", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static SCM bar_status_action(SCM values) {
        if (!active || !active->path) scm_misc_error("bar-status", "only allowed while loading", SCM_EOL);
        if (scm_is_null(values)) scm_misc_error("bar-status", "expected executable", SCM_EOL);
        bool failed = false;
        {
            SpawnArguments state{values, {}, false};
            scm_c_catch(SCM_BOOL_T, collect_spawn, &state, spawn_error, &state, nullptr, nullptr);
            if (!state.failed && !state.arguments.front().empty()) active->bar_status.swap(state.arguments);
            else failed = true;
        }
        if (failed) scm_misc_error("bar-status", "invalid arguments", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static SCM collect_rule(void *data) {
        auto *state = static_cast<SpawnArguments *>(data);
        for (SCM rest = state->values; scm_is_pair(rest); rest = scm_cdr(rest)) {
            SCM value = scm_car(rest);
            if (scm_is_false(value)) {
                try { state->arguments.emplace_back(); } catch (...) { state->failed = true; }
            } else {
                size_t length = 0;
                char *text = scm_to_utf8_stringn(value, &length);
                if (!length || std::memchr(text, 0, length)) state->failed = true;
                else try { state->arguments.emplace_back(text, length); } catch (...) { state->failed = true; }
                std::free(text);
            }
            if (state->failed) return SCM_UNSPECIFIED;
        }
        return SCM_UNSPECIFIED;
    }

    static SCM window_rule_impl(SCM name, SCM workspace, SCM floating, SCM instance, SCM title, bool regex) {
        if (!active || !active->path) scm_misc_error("window-rule", "only allowed while loading", SCM_EOL);
        if (SCM_UNBNDP(instance)) instance = SCM_BOOL_F;
        if (SCM_UNBNDP(title)) title = SCM_BOOL_F;
        for (SCM criterion : {name, instance, title})
            if (!scm_is_false(criterion) && !scm_is_string(criterion))
                scm_wrong_type_arg_msg("window-rule", 0, criterion, "string or #f");
        if (scm_is_false(name) && scm_is_false(instance) && scm_is_false(title))
            scm_misc_error("window-rule", "expected a criterion", SCM_EOL);
        if (!scm_is_false(workspace)) digit(workspace);
        if (!scm_is_false(floating) && !scm_is_eq(floating, scm_from_utf8_symbol("floating")) &&
            !scm_is_eq(floating, scm_from_utf8_symbol("tiled")))
            scm_wrong_type_arg_msg("window-rule", 3, floating, "#f, floating or tiled");
        if (scm_is_false(workspace) && scm_is_false(floating))
            scm_misc_error("window-rule", "expected an assignment", SCM_EOL);
        bool failed = false;
        {
            SpawnArguments state{scm_list_3(name, instance, title), {}, false};
            scm_c_catch(SCM_BOOL_T, collect_rule, &state, spawn_error, &state, nullptr, nullptr);
            if (!state.failed) {
                try {
                    auto criterion = [&](size_t i) -> std::optional<std::string> {
                        return state.arguments[i].empty() ? std::nullopt : std::optional<std::string>(state.arguments[i]);
                    };
                    Config::WindowRule rule{criterion(0),
                        scm_is_false(workspace) ? std::nullopt : std::optional<unsigned>(digit(workspace)),
                        scm_is_false(floating) ? std::nullopt :
                            std::optional<bool>(scm_is_eq(floating, scm_from_utf8_symbol("floating"))),
                        criterion(1), criterion(2), {}, {}, {}};
                    if (regex) {
                        if (rule.window_class) rule.class_regex = std::make_shared<RuleRegex>(*rule.window_class);
                        if (rule.instance) rule.instance_regex = std::make_shared<RuleRegex>(*rule.instance);
                        if (rule.title) rule.title_regex = std::make_shared<RuleRegex>(*rule.title);
                    }
                    active->window_rules.push_back(std::move(rule));
                } catch (...) { failed = true; }
            } else failed = true;
        }
        if (failed) scm_misc_error("window-rule", "invalid criterion or allocation failure", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static SCM window_rule(SCM name, SCM workspace, SCM floating, SCM instance, SCM title) {
        return window_rule_impl(name, workspace, floating, instance, title, false);
    }

    static SCM window_rule_regex(SCM name, SCM workspace, SCM floating, SCM instance, SCM title) {
        return window_rule_impl(name, workspace, floating, instance, title, true);
    }

    static SCM set_gaps(SCM inner, SCM outer) {
        if (!active || !active->path) scm_misc_error("gaps", "only allowed while loading", SCM_EOL);
        if (!scm_is_unsigned_integer(inner, 0, UINT16_MAX)) scm_out_of_range("gaps", inner);
        if (!scm_is_unsigned_integer(outer, 0, UINT16_MAX)) scm_out_of_range("gaps", outer);
        active->gaps = {scm_to_uint16(inner), scm_to_uint16(outer)};
        return SCM_UNSPECIFIED;
    }

    static SCM set_border(SCM width, SCM focused, SCM unfocused, SCM urgent) {
        if (!active || !active->path) scm_misc_error("border", "only allowed while loading", SCM_EOL);
        if (!scm_is_unsigned_integer(width, 0, UINT16_MAX)) scm_out_of_range("border", width);
        if (!scm_is_unsigned_integer(focused, 0, 0xffffff)) scm_out_of_range("border", focused);
        if (!scm_is_unsigned_integer(unfocused, 0, 0xffffff)) scm_out_of_range("border", unfocused);
        if (!SCM_UNBNDP(urgent) && !scm_is_unsigned_integer(urgent, 0, 0xffffff)) scm_out_of_range("border", urgent);
        active->border = {static_cast<std::uint16_t>(scm_to_uint(width)),
                          scm_to_uint32(focused), scm_to_uint32(unfocused),
                          SCM_UNBNDP(urgent) ? std::nullopt : std::optional{scm_to_uint32(urgent)}};
        return SCM_UNSPECIFIED;
    }

    static SCM bar_height(SCM value) {
        if (!active || !active->path) scm_misc_error("bar-height", "only allowed while loading", SCM_EOL);
        if (!scm_is_unsigned_integer(value, 1, 65535)) scm_out_of_range("bar-height", value);
        active->bar.height = scm_to_uint16(value);
        return SCM_UNSPECIFIED;
    }

    static SCM bar_status_padding(SCM value) {
        if (!active || !active->path) scm_misc_error("bar-status-padding", "only allowed while loading", SCM_EOL);
        if (!scm_is_unsigned_integer(value, 0, 32767)) scm_out_of_range("bar-status-padding", value);
        active->bar.status_padding = scm_to_uint16(value);
        return SCM_UNSPECIFIED;
    }

    static SCM bar_status_edge_padding(SCM value) {
        if (!active || !active->path) scm_misc_error("bar-status-edge-padding", "only allowed while loading", SCM_EOL);
        if (!scm_is_unsigned_integer(value, 0, 65535)) scm_out_of_range("bar-status-edge-padding", value);
        active->bar.status_edge_padding = scm_to_uint16(value);
        return SCM_UNSPECIFIED;
    }

    static SCM bar_mode(SCM value) {
        if (!active || !active->path) scm_misc_error("bar-mode", "only allowed while loading", SCM_EOL);
        if (scm_is_eq(value, scm_from_utf8_symbol("dock"))) active->bar.hidden = false;
        else if (scm_is_eq(value, scm_from_utf8_symbol("hide"))) active->bar.hidden = true;
        else scm_wrong_type_arg_msg("bar-mode", 1, value, "dock or hide symbol");
        return SCM_UNSPECIFIED;
    }

    static SCM bar_tray_enabled(SCM value) {
        if (!active || !active->path) scm_misc_error("bar-tray-enabled", "only allowed while loading", SCM_EOL);
        if (!scm_is_bool(value)) scm_wrong_type_arg_msg("bar-tray-enabled", 1, value, "boolean");
        active->bar.tray_enabled = scm_is_true(value);
        return SCM_UNSPECIFIED;
    }

    static SCM bar_workspace_buttons(SCM value) {
        if (!active || !active->path) scm_misc_error("bar-workspace-buttons", "only allowed while loading", SCM_EOL);
        if (!scm_is_bool(value)) scm_wrong_type_arg_msg("bar-workspace-buttons", 1, value, "boolean");
        active->bar.workspace_buttons = scm_is_true(value);
        return SCM_UNSPECIFIED;
    }

    static SCM bar_wrap_scroll(SCM value) {
        if (!active || !active->path) scm_misc_error("bar-wrap-scroll", "only allowed while loading", SCM_EOL);
        if (!scm_is_bool(value)) scm_wrong_type_arg_msg("bar-wrap-scroll", 1, value, "boolean");
        active->bar.wrap_scroll = scm_is_true(value);
        return SCM_UNSPECIFIED;
    }

    static SCM bar_position(SCM value) {
        if (!active || !active->path) scm_misc_error("bar-position", "only allowed while loading", SCM_EOL);
        if (scm_is_eq(value, scm_from_utf8_symbol("top"))) active->bar.bottom = false;
        else if (scm_is_eq(value, scm_from_utf8_symbol("bottom"))) active->bar.bottom = true;
        else scm_wrong_type_arg_msg("bar-position", 1, value, "top or bottom symbol");
        return SCM_UNSPECIFIED;
    }

    static SCM bar_output(SCM value) {
        if (!active || !active->path) scm_misc_error("bar-output", "only allowed while loading", SCM_EOL);
        if (!scm_is_string(value)) scm_wrong_type_arg_msg("bar-output", 1, value, "string");
        size_t length = 0;
        char *text = scm_to_utf8_stringn(value, &length);
        bool failed = !length || length > 4096 || std::memchr(text, 0, length) || active->bar.outputs.size() >= 64;
        try {
            if (!failed) active->bar.outputs.emplace_back(text, length);
        } catch (...) { failed = true; }
        std::free(text);
        if (failed) scm_misc_error("bar-output", "invalid output or allocation failure", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static SCM bar_font(SCM value) {
        if (!active || !active->path) scm_misc_error("bar-font", "only allowed while loading", SCM_EOL);
        if (!scm_is_string(value)) scm_wrong_type_arg_msg("bar-font", 1, value, "string");
        size_t length = 0;
        char *text = scm_to_utf8_stringn(value, &length);
        bool failed = !length || length > 4096 || std::memchr(text, 0, length);
        try {
            if (!failed) active->bar.font.assign(text, length);
        } catch (...) { failed = true; }
        std::free(text);
        if (failed) scm_misc_error("bar-font", "invalid font or allocation failure", SCM_EOL);
        return SCM_UNSPECIFIED;
    }

    static SCM bar_colors(SCM background, SCM foreground, SCM focused, SCM unfocused) {
        if (!active || !active->path) scm_misc_error("bar-colors", "only allowed while loading", SCM_EOL);
        for (SCM value : {background, foreground, focused, unfocused})
            if (!scm_is_unsigned_integer(value, 0, 0xffffff)) scm_out_of_range("bar-colors", value);
        active->bar.background = scm_to_uint32(background);
        active->bar.foreground = scm_to_uint32(foreground);
        active->bar.focused = scm_to_uint32(focused);
        active->bar.unfocused = scm_to_uint32(unfocused);
        return SCM_UNSPECIFIED;
    }

    static SCM bar_workspace_colors(SCM focused_background, SCM focused_text, SCM visible_background, SCM visible_text,
                                    SCM inactive_background, SCM inactive_text, SCM urgent_background, SCM urgent_text, SCM urgent_border) {
        if (!active || !active->path) scm_misc_error("bar-workspace-colors", "only allowed while loading", SCM_EOL);
        std::array<SCM, 8> values{focused_background, focused_text, visible_background, visible_text,
                                  inactive_background, inactive_text, urgent_background, urgent_text};
        std::array<std::uint32_t, 9> colors;
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (!scm_is_unsigned_integer(values[i], 0, 0xffffff)) scm_out_of_range("bar-workspace-colors", values[i]);
            colors[i] = scm_to_uint32(values[i]);
        }
        if (!SCM_UNBNDP(urgent_border) && !scm_is_unsigned_integer(urgent_border, 0, 0xffffff)) scm_out_of_range("bar-workspace-colors", urgent_border);
        colors[8] = SCM_UNBNDP(urgent_border) ? 0x2f343a : scm_to_uint32(urgent_border);
        active->bar.workspace_colors = colors;
        return SCM_UNSPECIFIED;
    }

    static SCM load_body(void *data) {
        auto *runtime = static_cast<ConfigRuntime *>(data);
        SCM module = scm_c_eval_string("(make-fresh-user-module)");
        runtime->module = module;
        scm_gc_protect_object(module);
        runtime->previous_module = scm_set_current_module(module);
        runtime->changed_module = true;
        scm_c_define_gsubr("bind-key", 2, 1, 0, reinterpret_cast<scm_t_subr>(bind_key));
        scm_c_define_gsubr("floating-modifier", 1, 0, 0, reinterpret_cast<scm_t_subr>(floating_modifier));
        scm_c_define_gsubr("workspace", 1, 0, 0, reinterpret_cast<scm_t_subr>(workspace_action));
        scm_c_define_gsubr("rename-workspace", 2, 0, 0, reinterpret_cast<scm_t_subr>(rename_workspace));
        scm_c_define_gsubr("workspace-next", 0, 0, 0, reinterpret_cast<scm_t_subr>(workspace_next));
        scm_c_define_gsubr("workspace-previous", 0, 0, 0, reinterpret_cast<scm_t_subr>(workspace_previous));
        scm_c_define_gsubr("workspace-back-and-forth", 0, 0, 0, reinterpret_cast<scm_t_subr>(workspace_back_and_forth));
        scm_c_define_gsubr("move-to-workspace", 1, 1, 0, reinterpret_cast<scm_t_subr>(move_action));
        scm_c_define_gsubr("split", 1, 0, 0, reinterpret_cast<scm_t_subr>(split_action));
        scm_c_define_gsubr("move", 1, 0, 0, reinterpret_cast<scm_t_subr>(move_direction_action));
        scm_c_define_gsubr("resize", 2, 0, 0, reinterpret_cast<scm_t_subr>(resize_action));
        scm_c_define_gsubr("resize-focused", 2, 0, 0, reinterpret_cast<scm_t_subr>(resize_focused_action));
        scm_c_define_gsubr("move-divider", 2, 0, 0, reinterpret_cast<scm_t_subr>(move_divider_action));
        scm_c_define_gsubr("focus", 1, 0, 0, reinterpret_cast<scm_t_subr>(focus_action));
        scm_c_define_gsubr("close", 0, 1, 0, reinterpret_cast<scm_t_subr>(close_action));
        scm_c_define_gsubr("exit", 0, 0, 0, reinterpret_cast<scm_t_subr>(exit_action));
        scm_c_define_gsubr("restart", 0, 0, 0, reinterpret_cast<scm_t_subr>(restart_action));
        scm_c_define_gsubr("reload", 0, 0, 0, reinterpret_cast<scm_t_subr>(reload_action));
        scm_c_define_gsubr("focus-output-next", 0, 0, 0, reinterpret_cast<scm_t_subr>(focus_output_next));
        scm_c_define_gsubr("focus-output-previous", 0, 0, 0, reinterpret_cast<scm_t_subr>(focus_output_previous));
        scm_c_define_gsubr("move-to-output-next", 0, 0, 0, reinterpret_cast<scm_t_subr>(move_output_next));
        scm_c_define_gsubr("move-to-output-previous", 0, 0, 0, reinterpret_cast<scm_t_subr>(move_output_previous));
        scm_c_define_gsubr("floating-toggle", 0, 1, 0, reinterpret_cast<scm_t_subr>(floating_toggle));
        scm_c_define_gsubr("scratchpad-move", 0, 1, 0, reinterpret_cast<scm_t_subr>(scratchpad_move));
        scm_c_define_gsubr("scratchpad-show", 0, 0, 0, reinterpret_cast<scm_t_subr>(scratchpad_show));
        scm_c_define_gsubr("toggle-split", 0, 0, 0, reinterpret_cast<scm_t_subr>(toggle_split));
        scm_c_define_gsubr("focus-mode-toggle", 0, 0, 0, reinterpret_cast<scm_t_subr>(focus_mode_toggle));
        scm_c_define_gsubr("focus-parent", 0, 0, 0, reinterpret_cast<scm_t_subr>(focus_parent));
        scm_c_define_gsubr("focus-child", 0, 0, 0, reinterpret_cast<scm_t_subr>(focus_child));
        scm_c_define_gsubr("focus-sibling-next", 0, 0, 0, reinterpret_cast<scm_t_subr>(focus_sibling_next));
        scm_c_define_gsubr("focus-sibling-previous", 0, 0, 0, reinterpret_cast<scm_t_subr>(focus_sibling_previous));
        scm_c_define_gsubr("fullscreen-toggle", 0, 1, 0, reinterpret_cast<scm_t_subr>(fullscreen_toggle));
        scm_c_define_gsubr("bar-status", 0, 0, 1, reinterpret_cast<scm_t_subr>(bar_status_action));
        scm_c_define_gsubr("bar-height", 1, 0, 0, reinterpret_cast<scm_t_subr>(bar_height));
        scm_c_define_gsubr("bar-status-padding", 1, 0, 0, reinterpret_cast<scm_t_subr>(bar_status_padding));
        scm_c_define_gsubr("bar-status-edge-padding", 1, 0, 0, reinterpret_cast<scm_t_subr>(bar_status_edge_padding));
        scm_c_define_gsubr("bar-mode", 1, 0, 0, reinterpret_cast<scm_t_subr>(bar_mode));
        scm_c_define_gsubr("bar-tray-enabled", 1, 0, 0, reinterpret_cast<scm_t_subr>(bar_tray_enabled));
        scm_c_define_gsubr("bar-workspace-buttons", 1, 0, 0, reinterpret_cast<scm_t_subr>(bar_workspace_buttons));
        scm_c_define_gsubr("bar-wrap-scroll", 1, 0, 0, reinterpret_cast<scm_t_subr>(bar_wrap_scroll));
        scm_c_define_gsubr("bar-position", 1, 0, 0, reinterpret_cast<scm_t_subr>(bar_position));
        scm_c_define_gsubr("bar-font", 1, 0, 0, reinterpret_cast<scm_t_subr>(bar_font));
        scm_c_define_gsubr("bar-output", 1, 0, 0, reinterpret_cast<scm_t_subr>(bar_output));
        scm_c_define_gsubr("bar-colors", 4, 0, 0, reinterpret_cast<scm_t_subr>(bar_colors));
        scm_c_define_gsubr("bar-workspace-colors", 8, 1, 0, reinterpret_cast<scm_t_subr>(bar_workspace_colors));
        scm_c_define_gsubr("window-rule", 3, 2, 0, reinterpret_cast<scm_t_subr>(window_rule));
        scm_c_define_gsubr("window-rule-regex", 3, 2, 0, reinterpret_cast<scm_t_subr>(window_rule_regex));
        scm_c_define_gsubr("gaps", 2, 0, 0, reinterpret_cast<scm_t_subr>(set_gaps));
        scm_c_define_gsubr("border", 3, 1, 0, reinterpret_cast<scm_t_subr>(set_border));
        scm_c_define_gsubr("spawn", 0, 0, 1, reinterpret_cast<scm_t_subr>(spawn_action));
        return scm_c_primitive_load(runtime->path);
    }

    static size_t write_output(SCM port, SCM bytes, size_t start, size_t count) {
        if (!active || !active->output || !scm_is_eq(port, active->output_port_value))
            scm_misc_error("evaluate", "output port is no longer active", SCM_EOL);
        auto *output = active->output;
        if (count > Config::evaluation_limit - output->size()) {
            scm_misc_error("evaluate", "rendered output exceeds limit", SCM_EOL);
        }
        bool failed = false;
        try {
            output->append(reinterpret_cast<const char *>(SCM_BYTEVECTOR_CONTENTS(bytes)) + start, count);
        } catch (...) { failed = true; }
        if (failed) scm_misc_error("evaluate", "cannot render output", SCM_EOL);
        return count;
    }

    static SCM output_port() {
        static char name[] = "mortar-evaluation";
        static scm_t_port_type *type = scm_make_port_type(name, nullptr, write_output);
        return scm_c_make_port(type, SCM_WRTNG, 0);
    }

    static SCM evaluate_body(void *data) {
        auto *runtime = static_cast<ConfigRuntime *>(data);
        SCM source = scm_from_utf8_stringn(runtime->expression->data(), runtime->expression->size());
        SCM result = scm_eval_string_in_module(source, runtime->config->module_);
        SCM port = output_port();
        runtime->output_port_value = port;
        scm_write(result, port);
        scm_force_output(port);
        return SCM_UNSPECIFIED;
    }

    struct Error {
        SCM key;
        SCM arguments;
    };

    static SCM evaluate_error_body(void *data) {
        auto *error = static_cast<Error *>(data);
        SCM port = output_port();
        active->output_port_value = port;
        scm_print_exception(port, SCM_BOOL_F, error->key, error->arguments);
        scm_force_output(port);
        return SCM_UNSPECIFIED;
    }

    static SCM run_body(void *data) {
        return scm_call_0(static_cast<ConfigRuntime *>(data)->callback);
    }

    static SCM report(void *data) {
        auto *error = static_cast<Error *>(data);
        return scm_handle_by_message_noexit(nullptr, error->key, error->arguments);
    }

    static SCM ignore_report_error(void *, SCM, SCM) {
        return SCM_UNSPECIFIED;
    }

    static SCM evaluate_error(void *data, SCM key, SCM arguments) {
        auto *runtime = static_cast<ConfigRuntime *>(data);
        runtime->failed = true;
        runtime->output->clear();
        Error error{key, arguments};
        scm_c_catch(SCM_BOOL_T, evaluate_error_body, &error, ignore_report_error, nullptr, nullptr, nullptr);
        return SCM_UNSPECIFIED;
    }

    static SCM handle(void *data, SCM key, SCM arguments) {
        static_cast<ConfigRuntime *>(data)->failed = true;
        Error error{key, arguments};
        scm_c_catch(SCM_BOOL_T, report, &error, ignore_report_error, nullptr, nullptr, nullptr);
        return SCM_UNSPECIFIED;
    }
};

thread_local ConfigRuntime *ConfigRuntime::active = nullptr;

Config::Config(void *host, Action workspace, MoveWorkspaceAction move_workspace, SplitAction split,
               FocusAction focus, CloseAction close, SpawnAction spawn, FocusAction move, ResizeAction resize,
               WindowActionCallback window_action, WorkspaceNavigationCallback workspace_navigation)
    : host_(host), workspace_(workspace), move_workspace_(move_workspace), split_(split),
      focus_(focus), move_(move), resize_(resize), close_(close), spawn_(spawn), window_action_(window_action),
      workspace_navigation_(workspace_navigation) {
    scm_init_guile();
}

Config::~Config() {
    discard();
    if (!scm_is_false(module_)) scm_gc_unprotect_object(module_);
    for (SCM callback : callbacks_) scm_gc_unprotect_object(callback);

}

bool Config::load(const char *path) {
    if (!stage(path)) return false;
    commit();
    return true;
}

bool Config::stage(const char *path) {
    if (!path || ConfigRuntime::active) return false;
    discard();
    staged_ = std::make_unique<ConfigRuntime>();
    auto &runtime = *staged_;
    runtime.config = this;
    runtime.module = SCM_BOOL_F;
    runtime.path = path;
    ConfigRuntime::active = &runtime;
    scm_c_catch(SCM_BOOL_T, ConfigRuntime::load_body, &runtime, ConfigRuntime::handle, &runtime, nullptr, nullptr);
    if (runtime.changed_module) scm_set_current_module(runtime.previous_module);
    ConfigRuntime::active = nullptr;
    if (runtime.failed) {
        discard();
        return false;
    }
    return true;
}

const std::vector<Config::Binding> &Config::staged_bindings() const noexcept {
    return staged_ ? staged_->bindings : bindings_;
}

const Config::Border &Config::staged_border() const noexcept {
    return staged_ ? staged_->border : border_;
}

const Config::Bar &Config::staged_bar() const noexcept {
    return staged_ ? staged_->bar : bar_;
}

std::optional<std::uint16_t> Config::staged_mouse_modifier() const noexcept {
    return staged_ ? staged_->mouse_modifier : mouse_modifier_;
}

void Config::commit() noexcept {
    if (!staged_) return;
    std::swap(module_, staged_->module);
    bindings_.swap(staged_->bindings);
    callbacks_.swap(staged_->callbacks);
    bar_status_.swap(staged_->bar_status);
    std::swap(gaps_, staged_->gaps);
    std::swap(border_, staged_->border);
    std::swap(bar_, staged_->bar);
    std::swap(mouse_modifier_, staged_->mouse_modifier);
    window_rules_.swap(staged_->window_rules);
    discard();
}

void Config::discard() noexcept {
    if (!staged_) return;
    auto &runtime = *staged_;
    if (!scm_is_false(runtime.module)) scm_gc_unprotect_object(runtime.module);
    for (SCM callback : runtime.callbacks) scm_gc_unprotect_object(callback);
    staged_.reset();
}

Config::Evaluation Config::evaluate(const std::string &expression) {
    if (ConfigRuntime::active) return {false, "configuration is busy"};
    if (scm_is_false(module_)) return {false, "no configuration loaded"};
    Evaluation result{true, {}};
    ConfigRuntime runtime{};
    runtime.config = this;
    runtime.expression = &expression;
    runtime.output = &result.text;
    ConfigRuntime::active = &runtime;
    scm_c_catch(SCM_BOOL_T, ConfigRuntime::evaluate_body, &runtime, ConfigRuntime::evaluate_error, &runtime, nullptr, nullptr);
    ConfigRuntime::active = nullptr;
    result.success = !runtime.failed;
    if (!result.success && result.text.empty()) result.text = "evaluation failed";
    return result;
}

Config::Result Config::run(SCM callback) {
    if (ConfigRuntime::active) return Result::failure;
    if (scm_is_false(callback)) return Result::absent;
    ConfigRuntime runtime{};
    runtime.config = this;
    runtime.callback = callback;
    ConfigRuntime::active = &runtime;
    scm_c_catch(SCM_BOOL_T, ConfigRuntime::run_body, &runtime, ConfigRuntime::handle, &runtime, nullptr, nullptr);
    ConfigRuntime::active = nullptr;
    return runtime.failed ? Result::failure : Result::success;
}

Config::Result Config::run_binding(std::uint32_t callback) {
    return callback < callbacks_.size() ? run(callbacks_[callback]) : Result::absent;
}

}
