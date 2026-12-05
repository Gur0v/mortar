;; mortar configuration, evaluated as Guile Scheme with your user privileges.
;; Copy this file to $XDG_CONFIG_HOME/mortar/config.scm (when XDG_CONFIG_HOME
;; is nonempty and absolute), or $HOME/.config/mortar/config.scm when HOME
;; is nonempty and absolute. Reload with Alt+Shift+C. A failed reload keeps
;; the previous bindings and settings,
;; but cannot undo Scheme side effects already performed.
;;
;; mortar has no built-in key bindings. The bindings below use Alt as mapped
;; by XKB. Key names are case-sensitive XKB keysyms; modifiers are alt, shift,
;; control, and mod1 through mod5. Later bindings replace earlier ones.
;; A callback is a zero-argument procedure: actions run when the key is pressed,
;; not while the file is loaded. Keyboard layouts may require extra modifiers.

;; Programs: change these to executables available on your PATH. spawn passes
;; each string as a separate argument, without interpreting shell syntax.
(bind-key '(alt Return) (lambda () (spawn "x-terminal-emulator")))
(bind-key '(alt d) (lambda () (spawn "dmenu_run")))
;; Example with arguments:
;; (bind-key '(alt F1) (lambda () (spawn "xterm" "-e" "top")))

;; Splits and tree navigation. A horizontal split arranges children side by
;; side; a vertical split arranges them above and below one another.
(bind-key '(alt b) (lambda () (split 'horizontal)))
(bind-key '(alt v) (lambda () (split 'vertical)))
(bind-key '(alt e) toggle-split)
(bind-key '(alt a) focus-parent)
;; Other tree actions have no default keys:
;; (bind-key '(alt F2) focus-child)
;; (bind-key '(alt F3) focus-sibling-previous)
;; (bind-key '(alt F4) focus-sibling-next)

;; Alt+H/J/K/L or arrow keys focus left/down/up/right. Add Shift to move.
(for-each
 (lambda (entry)
   (let ((key (car entry)) (direction (cdr entry)))
     (bind-key (list 'alt key) (lambda () (focus direction)))
     (bind-key (list 'alt 'shift key) (lambda () (move direction)))))
 '((h . left) (j . down) (k . up) (l . right)
   (Left . left) (Down . down) (Up . up) (Right . right)))

(for-each
 (lambda (entry)
   (let ((key (car entry)) (direction (cdr entry)))
     (bind-key (list 'alt 'control key) (lambda () (resize direction 10)))))
 '((Left . left) (Down . down) (Up . up) (Right . right)))

(for-each
 (lambda (entry)
   (bind-key (list 'control 'mod4 (car entry))
             (lambda () (move-divider (cdr entry) 60))))
 '((Left . left) (Right . right) (Up . up) (Down . down)))

;; Windows and session.
(bind-key '(alt shift q) close)
(bind-key '(alt shift space) floating-toggle)
(bind-key '(alt space) focus-mode-toggle) ; switch between floating and tiled
(bind-key '(alt f) fullscreen-toggle)
(bind-key '(alt shift minus) scratchpad-move)
(bind-key '(alt minus) scratchpad-show)
(bind-key '(alt shift c) reload)
(bind-key '(alt shift r) restart)
;; No exit shortcut is enabled by default. Exit has no prompt.
;; (bind-key '(alt shift e) exit)

;; Alt+digit switches workspace; Alt+Shift+digit moves the focused window.
;; Digits 1-9 select workspaces 1-9, and 0 selects workspace 10. On layouts
;; where digits need Shift, these bindings can overlap; adjust them as needed.
(for-each
 (lambda (digit)
   (let ((key (string->symbol (number->string digit))))
     (bind-key (list 'alt key) (lambda () (workspace digit)))
     (bind-key (list 'alt 'shift key) (lambda () (move-to-workspace digit)))))
 '(1 2 3 4 5 6 7 8 9 0))

;; Optional workspace navigation and naming actions:
;; (bind-key '(alt F5) workspace-previous)
;; (bind-key '(alt F6) workspace-next)
;; (bind-key '(alt Tab) workspace-back-and-forth)
;; (bind-key '(alt F7) (lambda () (rename-workspace 1 "work")))
;; (bind-key '(alt F8) (lambda () (workspace "work")))

;; Optional output actions cycle through monitors; moving does not change
;; output focus. They do nothing when fewer than two outputs are available.
;; (bind-key '(alt F9) focus-output-previous)
;; (bind-key '(alt F10) focus-output-next)
;; (bind-key '(alt shift F9) move-to-output-previous)
;; (bind-key '(alt shift F10) move-to-output-next)

;; Appearance. Gaps are inner and outer pixels; borders take width and
;; focused/unfocused RGB colors, with an optional urgent RGB color.
;; The built-in defaults have no gaps or borders:
;; (gaps 0 0)
;; (border 0 #x4c7899 #x333333)
;; For example, enable a two-pixel border with a red urgent color:
;; (border 2 #x4c7899 #x333333 #xff0000)

;; Mouse: by default Alt+left-drag moves floating windows, and Alt+right-drag
;; resizes floating or tiled windows. Set an X modifier mask to change this;
;; 64 is Mod4 and 0 disables both gestures. Keyboard bindings are unaffected.
;; (floating-modifier 64)

;; Rules apply when a window is managed, not retroactively on reload. Arguments
;; are class, workspace index, floating state, and optional instance and title.
;; Index 0 is the first workspace; #f leaves a criterion or assignment unset.
;; At least one criterion and one assignment are required. Exact rules match
;; all supplied criteria; later matching rules override earlier assignments.
;; (window-rule "Example" 1 'floating)
;; (window-rule #f #f 'tiled "example-instance" "Example title")
;; Regex rules search PCRE2 patterns; anchor them with ^ and $ for full matches.
;; (window-rule-regex "^Example$" 1 #f)

;; Bar. mortar starts mortarbar separately by default. These commented settings
;; show defaults; height is normally determined by the font. 'hide reveals
;; the bar while Mod4 is held or a workspace is urgent, without reserving space.
;; (bar-position 'bottom)          ; or 'top
;; (bar-mode 'dock)                ; or 'hide
;; (bar-font "monospace 10")
;; (bar-workspace-buttons #t)
;; (bar-tray-enabled #t)          ; show system tray icons on the right
;; (bar-wrap-scroll #f)
;; (bar-status-padding 1)
;; (bar-status-edge-padding 6)
;; (bar-colors #x000000 #xffffff #x285577 #x333333)
;; (bar-height 30)                 ; optional height in pixels
;; By default bars appear on all outputs. Repeat bar-output to select outputs.
;; (bar-output "HDMI-1")
;; Optional workspace background/text pairs: focused, visible, inactive,
;; urgent; the final urgent border color is optional.
;; (bar-workspace-colors #x285577 #xffffff #x333333 #xffffff
;;                       #x000000 #xffffff #x900000 #xffffff #x2f343a)
;; No status program is started by default. It must produce an i3bar status
;; stream on stdout; arguments are passed directly, without a shell.
;; (bar-status "my-status-program" "argument")
