require 'rbconfig'
require 'timeout'
require 'fiddle/import'
require 'json'

module X11
  extend Fiddle::Importer
  libdir = IO.popen(['pkg-config', '--variable=libdir', 'x11'], &:read).strip
  xtest = IO.popen(['pkg-config', '--variable=libdir', 'xtst'], &:read).strip
  dlload File.join(libdir, 'libX11.so.6'), File.join(xtest, 'libXtst.so.6')
  extern 'void *XOpenDisplay(char*)'
  extern 'unsigned long XDefaultRootWindow(void*)'
  extern 'int XQueryTree(void*, unsigned long, void*, void*, void*, void*)'
  extern 'int XGetGeometry(void*, unsigned long, void*, void*, void*, void*, void*, void*, void*)'
  extern 'int XFree(void*)'
  extern 'void *XGetImage(void*, unsigned long, int, int, unsigned int, unsigned int, unsigned long, int)'
  extern 'unsigned long XGetPixel(void*, int, int)'
  extern 'int XDestroyImage(void*)'
  extern 'int XCloseDisplay(void*)'
  extern 'unsigned long XInternAtom(void*, char*, int)'
  extern 'int XChangeProperty(void*, unsigned long, unsigned long, unsigned long, int, int, void*, int)'
  extern 'int XSync(void*, int)'
  extern 'unsigned char XKeysymToKeycode(void*, unsigned long)'
  extern 'int XTestFakeKeyEvent(void*, unsigned int, int, unsigned long)'
  extern 'int XTestFakeButtonEvent(void*, unsigned int, int, unsigned long)'
  extern 'int XTestFakeMotionEvent(void*, int, int, int, unsigned long)'
  extern 'int XGetWindowProperty(void*, unsigned long, unsigned long, long, long, int, unsigned long, void*, void*, void*, void*, void*)'
end

bar = ARGV.fetch(0)
reader, writer = IO.pipe
server = Process.spawn('Xvfb', '-noreset', '-displayfd', '3', '-screen', '0', '800x600x24', 3 => writer, out: File::NULL, err: File::NULL)
writer.close
begin
  display = Timeout.timeout(10) { reader.gets }
  abort 'Xvfb failed to start' unless display
  reader_status, writer_status = IO.pipe
  code = 'STDERR.write(ARGV.fetch(0)); STDOUT.write(%q({"version":1,"click_events":true}
[[{"full_text":"","background":"#ff00ff","border":"#ff00ff","min_width":200},{"full_text":"no separator","separator":false},{"full_text":"a very long status value that must be shortened","short_text":"S","min_width":40,"align":"right","urgent":true,"separator":true,"separator_block_width":0},{"full_text":"<span foreground=\"#ff0000\">é漢</span>","markup":"pango","name":"test","color":"#ffffff","background":"#00ff00","border":"#0000ff","border_top":2}]]
)); STDOUT.flush; STDIN.read'
  pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, RbConfig.ruby, '-e', code, 'a b', err: writer_status)
  writer_status.close
  abort 'status arguments changed' unless Timeout.timeout(10) { reader_status.read(3) } == 'a b'
  reader_status.close
  sleep 0.2
  abort 'bar exited unexpectedly' unless Process.waitpid(pid, Process::WNOHANG).nil?
  connection = X11.XOpenDisplay(":#{Integer(display)}")
  abort 'cannot open display' if connection.null?
  root = X11.XDefaultRootWindow(connection)
  root_return = Fiddle::Pointer.malloc(Fiddle::SIZEOF_LONG)
  parent = Fiddle::Pointer.malloc(Fiddle::SIZEOF_LONG)
  children = Fiddle::Pointer.malloc(Fiddle::SIZEOF_VOIDP)
  count = Fiddle::Pointer.malloc(Fiddle::SIZEOF_INT)
  abort 'cannot query windows' if X11.XQueryTree(connection, root, root_return, parent, children, count) == 0
  multi = ARGV[1] == 'outputs'
  # The first root child is the system tray selection owner, created before any bar.
  abort 'bar window count incorrect' unless count[0, Fiddle::SIZEOF_INT].unpack1('I') == (multi ? 4 : 2)
  list = Fiddle::Pointer.new(children[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
  windows = list[0, (multi ? 4 : 2) * Fiddle::SIZEOF_LONG].unpack('L!*')
  windows.shift
  window = multi ? windows[1] : windows.last
  X11.XFree(list)
  strut = X11.XInternAtom(connection, '_NET_WM_STRUT_PARTIAL', 0)
  actual_type = Fiddle::Pointer.malloc(Fiddle::SIZEOF_LONG)
  actual_format = Fiddle::Pointer.malloc(Fiddle::SIZEOF_INT)
  items = Fiddle::Pointer.malloc(Fiddle::SIZEOF_LONG)
  remaining = Fiddle::Pointer.malloc(Fiddle::SIZEOF_LONG)
  data = Fiddle::Pointer.malloc(Fiddle::SIZEOF_VOIDP)
  reservations = windows.first(multi ? 2 : 1).map do |bar_window|
  result = X11.XGetWindowProperty(connection, bar_window, strut, 0, 12, 0, 6, actual_type, actual_format, items, remaining, data)
  abort 'bar strut missing' unless result == 0 && items[0, Fiddle::SIZEOF_LONG].unpack1('L!') == 12
  values = Fiddle::Pointer.new(data[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
  reservation = values[0, 12 * Fiddle::SIZEOF_LONG].unpack('L!*')
  X11.XFree(values)
  reservation
  end
  geometry = Array.new(6) { Fiddle::Pointer.malloc(Fiddle::SIZEOF_INT) }
  abort 'cannot get bar geometry' if X11.XGetGeometry(connection, window, root_return, *geometry) == 0
  bar_height = geometry[3][0, Fiddle::SIZEOF_INT].unpack1('I')
  abort 'default bar height incorrect' unless bar_height > 6
  spans = reservations.map { |reservation| [reservation[3], reservation[10], reservation[11]] }.sort
  abort 'bar strut incorrect' unless spans == (multi ? [[bar_height, 0, 399], [bar_height, 400, 799]] : [[bar_height, 0, 799]])
  if multi
    geometry = Array.new(6) { Fiddle::Pointer.malloc(Fiddle::SIZEOF_INT) }
    abort 'cannot get lower bar geometry' if X11.XGetGeometry(connection, windows[2], root_return, *geometry) == 0
    abort 'lower bar geometry incorrect' unless geometry.first(4).map { |v| v[0, Fiddle::SIZEOF_INT].unpack1('i') } == [0, 500 - bar_height, 800, bar_height]
    local = X11.XInternAtom(connection, '_MORTAR_BAR_OUTPUT', 0)
    result = X11.XGetWindowProperty(connection, windows[2], local, 0, 4, 0, 6, actual_type, actual_format, items, remaining, data)
    abort 'local bar property missing' unless result == 0 && items[0, Fiddle::SIZEOF_LONG].unpack1('L!') == 4
    values = Fiddle::Pointer.new(data[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
    abort 'local bar output incorrect' unless values[0, 4 * Fiddle::SIZEOF_LONG].unpack('L!*') == [0, 300, 800, 200]
    X11.XFree(values)
    X11.XGetWindowProperty(connection, windows[2], strut, 0, 12, 0, 6, actual_type, actual_format, items, remaining, data)
    abort 'local bar has root strut' unless items[0, Fiddle::SIZEOF_LONG].unpack1('L!') == 0
  end
  names = X11.XInternAtom(connection, '_NET_DESKTOP_NAMES', 0)
  utf8 = X11.XInternAtom(connection, 'UTF8_STRING', 0)
  current = X11.XInternAtom(connection, '_NET_CURRENT_DESKTOP', 0)
  clients = X11.XInternAtom(connection, '_NET_CLIENT_LIST', 0)
  desktop = X11.XInternAtom(connection, '_NET_WM_DESKTOP', 0)
  sleep 0.2
  image = X11.XGetImage(connection, window, 0, 0, 100, bar_height, -1, 2)
  abort 'cannot capture empty workspace bar' if image.null?
  colors = (0...100).map { |x| X11.XGetPixel(image, x, 1) & 0xffffff }
  X11.XDestroyImage(image)
  abort 'empty workspace list drew a button' if colors.include?(0x285577) || colors.include?(0x4c7899)
  labels = "1\0 2\0".b
  X11.XChangeProperty(connection, root, names, utf8, 8, 0, labels, labels.bytesize)
  X11.XChangeProperty(connection, root, current, 6, 32, 0, [0].pack('L!'), 1)
  X11.XChangeProperty(connection, root, clients, 33, 32, 0, [window].pack('L!'), 1)
  X11.XChangeProperty(connection, window, desktop, 6, 32, 0, [1].pack('L!'), 1)
  X11.XSync(connection, 0)
  deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) + 10
  loop do
    image = X11.XGetImage(connection, window, 0, 0, 100, bar_height, -1, 2)
    abort 'cannot capture bar' if image.null?
    colors = (0...100).map { |x| X11.XGetPixel(image, x, 1) & 0xffffff }
    X11.XDestroyImage(image)
    break if colors.include?(0x285577) && colors.include?(0x222222) && colors.include?(0x333333)
    if Process.clock_gettime(Process::CLOCK_MONOTONIC) >= deadline
      abort "workspace backgrounds missing: active=#{colors.include?(0x285577)}, occupied=#{colors.include?(0x333333)}, observed=#{colors.uniq.map { |color| format('#%06x', color) }.join(', ')}"
    end
    sleep 0.02
  end
  image = X11.XGetImage(connection, window, 0, 0, 100, bar_height, -1, 2)
  abort 'focused border incorrect' unless X11.XGetPixel(image, 0, 0) & 0xffffff == 0x4c7899
  abort 'workspace inset incorrect' unless X11.XGetPixel(image, 1, 1) & 0xffffff == 0x285577
  abort 'bar background incorrect' unless X11.XGetPixel(image, 99, 0) & 0xffffff == 0
  text_rows = (0...bar_height).select do |y|
    (1...20).any? { |x| (X11.XGetPixel(image, x, y) & 0xffffff) != 0x285577 && (X11.XGetPixel(image, x, y) & 0xffffff) != 0x4c7899 }
  end
  abort 'workspace text not vertically centered' if text_rows.empty? || (text_rows.first + text_rows.last - (bar_height - 1)).abs > 10
  X11.XDestroyImage(image)
  X11.XChangeProperty(connection, root, current, 6, 32, 0, [1].pack('L!'), 1)
  Timeout.timeout(10) do
    loop do
      image = X11.XGetImage(connection, window, 1, 1, 1, 1, -1, 2)
      abort 'cannot capture workspace redraw' if image.null?
      pixel = X11.XGetPixel(image, 0, 0) & 0xffffff
      X11.XDestroyImage(image)
      break if pixel == 0x222222
      sleep 0.02
    end
  end
  X11.XChangeProperty(connection, root, current, utf8, 8, 0, 'bad', 3)
  X11.XSync(connection, 0)
  Timeout.timeout(10) do
    loop do
      image = X11.XGetImage(connection, window, 1, 1, 1, 1, -1, 2)
      abort 'cannot capture malformed-property redraw' if image.null?
      pixel = X11.XGetPixel(image, 0, 0) & 0xffffff
      X11.XDestroyImage(image)
      break if pixel == 0x285577
      sleep 0.02
    end
  end
  urgent = X11.XInternAtom(connection, '_MORTAR_URGENT_WORKSPACES', 0)
  X11.XChangeProperty(connection, root, urgent, 6, 32, 0, [1].pack('L!'), 1)
  X11.XSync(connection, 0)
  Timeout.timeout(10) do
    loop do
      image = X11.XGetImage(connection, window, 0, 0, 100, bar_height, -1, 2)
      abort 'cannot capture urgent workspace redraw' if image.null?
      colors = (0...100).map { |x| X11.XGetPixel(image, x, 1) & 0xffffff }
      X11.XDestroyImage(image)
      break if colors.include?(0x285577) && colors.include?(0x900000)
      sleep 0.02
    end
  end
  X11.XChangeProperty(connection, root, urgent, 6, 32, 0, ''.b, 0)
  X11.XSync(connection, 0)
  100.times do |i|
    selected = (i + 1) % 2
    X11.XChangeProperty(connection, root, current, 6, 32, 0, [selected].pack('L!'), 1)
    Timeout.timeout(10) do
      loop do
        image = X11.XGetImage(connection, window, 1, 1, 1, 1, -1, 2)
        abort 'cannot capture workspace redraw' if image.null?
        pixel = X11.XGetPixel(image, 0, 0) & 0xffffff
        X11.XDestroyImage(image)
        abort "workspace flickered: #{format('#%06x', pixel)}" unless [0x285577, 0x222222].include?(pixel)
        break if pixel == (selected == 0 ? 0x285577 : 0x222222)
      end
    end
  end
  X11.XChangeProperty(connection, root, current, 6, 32, 0, [0].pack('L!'), 1)
  X11.XChangeProperty(connection, window, desktop, 6, 32, 0, [0].pack('L!'), 1)
  X11.XSync(connection, 0)
  sleep 0.2
  image = X11.XGetImage(connection, window, 0, 0, 100, bar_height, -1, 2)
  colors = (0...100).map { |x| X11.XGetPixel(image, x, 1) & 0xffffff }
  abort 'inactive workspace background missing' unless colors.include?(0x222222)
  X11.XDestroyImage(image)
  unless multi
    metadata = X11.XInternAtom(connection, '_MORTAR_OUTPUT_WORKSPACES', 0)
    values = [1, 1, 0, 0, 800, 600, 0, 1, 0, 0xffffffff]
    X11.XChangeProperty(connection, root, metadata, 6, 32, 0, values.pack('L!*'), values.size)
    X11.XSync(connection, 0)
    sleep 0.2
    image = X11.XGetImage(connection, window, 0, 0, 100, bar_height, -1, 2)
    colors = (0...100).map { |x| X11.XGetPixel(image, x, 1) & 0xffffff }
    X11.XDestroyImage(image)
    abort 'single-output metadata did not hide empty workspace' unless colors.include?(0x285577) && !colors.include?(0x222222)
    values = [1, 1, 0, 0, 800, 600, 1, 1, 0, 1, 0xffffffff]
    X11.XChangeProperty(connection, root, metadata, 6, 32, 0, values.pack('L!*'), values.size)
    X11.XSync(connection, 0)
    sleep 0.2
    image = X11.XGetImage(connection, window, 0, 0, 100, bar_height, -1, 2)
    colors = (0...100).map { |x| X11.XGetPixel(image, x, 1) & 0xffffff }
    X11.XDestroyImage(image)
    abort 'single-output workspace update ignored' unless colors.include?(0x285577) && colors.include?(0x222222)
    X11.XChangeProperty(connection, root, metadata, 6, 32, 0, [2].pack('L!'), 1)
    X11.XSync(connection, 0)
  end
  if multi
    metadata = X11.XInternAtom(connection, '_MORTAR_OUTPUT_WORKSPACES', 0)
    values = [1, 2, 0, 0, 400, 600, 0, 1, 0, 0xffffffff,
              400, 0, 400, 600, 1, 0, 1, 0xffffffff]
    X11.XChangeProperty(connection, root, metadata, 6, 32, 0, values.pack('L!*'), values.size)
    X11.XSync(connection, 0)
    sleep 0.2
    colors_by_bar = windows.map do |bar_window|
      image = X11.XGetImage(connection, bar_window, 0, 0, 100, bar_height, -1, 2)
      colors = (0...100).map { |x| X11.XGetPixel(image, x, 1) & 0xffffff }
      X11.XDestroyImage(image)
      colors
    end
    abort 'focused output metadata ignored' unless colors_by_bar[0].include?(0x285577)
    abort 'visible output metadata ignored' unless colors_by_bar[1].include?(0x5f676a) && !colors_by_bar[1].include?(0x285577)
    values[0] = 2
    X11.XChangeProperty(connection, root, metadata, 6, 32, 0, values.pack('L!*'), values.size)
    X11.XSync(connection, 0)
    sleep 0.2
    image = X11.XGetImage(connection, windows[1], 0, 0, 100, bar_height, -1, 2)
    colors = (0...100).map { |x| X11.XGetPixel(image, x, 1) & 0xffffff }
    X11.XDestroyImage(image)
    abort 'invalid metadata did not fall back' unless colors.include?(0x285577)
  end
  long_name = ('W' * 400 + "\0").b
  X11.XChangeProperty(connection, root, names, utf8, 8, 0, long_name, long_name.bytesize)
  X11.XSync(connection, 0)
  sleep 0.2
  image = X11.XGetImage(connection, window, 0, 0, (multi ? 400 : 800), bar_height, -1, 2)
  abort 'cannot capture bar' if image.null?
  colors = (multi ? (200...400) : (600...800)).flat_map { |x| (0...bar_height).map { |y| X11.XGetPixel(image, x, y) & 0xffffff } }
  abort 'empty status block drawn' if colors.include?(0xff00ff)
  abort 'urgent background missing' unless colors.include?(0x900000)
  abort 'urgent border missing' unless colors.include?(0x2f343a)
  edge = (multi ? 400 : 800) - 1
  boundary = (1..edge).find { |x| (X11.XGetPixel(image, x - 1, 2) & 0xffffff) == 0x2f343a && (X11.XGetPixel(image, x, 2) & 0xffffff) == 0x0000ff }
  abort 'zero-width separator antialiasing incorrect' unless boundary && (X11.XGetPixel(image, boundary, 3) & 0xffffff) == 0x3636ae
  abort 'status background missing' unless colors.include?(0x00ff00)
  abort 'status border missing' unless colors.include?(0x0000ff)
  abort 'status foreground missing' unless colors.any? { |pixel| ((pixel >> 16) & 0xff) > ((pixel >> 8) & 0xff) + 32 }
  X11.XDestroyImage(image)
  X11.XCloseDisplay(connection)
  Process.kill('TERM', pid)
  Process.wait(pid)

  unless multi
    pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, '--mortar-settings', 'bottom', 'monospace 30',
                        '2236962', '16777215', '2643319', '3355443', '--no-tray', '--')
    sleep 0.3
    connection = X11.XOpenDisplay(":#{Integer(display)}")
    root = X11.XDefaultRootWindow(connection)
    abort 'X server reset between bars' unless X11.XInternAtom(connection, '_NET_DESKTOP_NAMES', 1) == names
    Timeout.timeout(10) do
      loop do
        X11.XQueryTree(connection, root, root_return, parent, children, count)
        break if count[0, Fiddle::SIZEOF_INT].unpack1('I') == 1
        list = Fiddle::Pointer.new(children[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
        X11.XFree(list) unless list.null?
        sleep 0.02
      end
    end
    list = Fiddle::Pointer.new(children[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
    large = list[0, Fiddle::SIZEOF_LONG].unpack1('L!')
    X11.XFree(list)
    geometry = Array.new(6) { Fiddle::Pointer.malloc(Fiddle::SIZEOF_INT) }
    X11.XGetGeometry(connection, large, root_return, *geometry)
    y, height = [geometry[1], geometry[3]].map { |v| v[0, Fiddle::SIZEOF_INT].unpack1('i') }
    abort 'large font height incorrect' unless height > 24 && y == 600 - height
    X11.XGetWindowProperty(connection, large, strut, 0, 12, 0, 6, actual_type, actual_format, items, remaining, data)
    values = Fiddle::Pointer.new(data[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
    abort 'large font strut incorrect' unless values[0, 12 * Fiddle::SIZEOF_LONG].unpack('L!*')[3] == height
    X11.XFree(values)
    X11.XCloseDisplay(connection)
    Process.kill('TERM', pid)
    Process.wait(pid)

    pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, '--mortar-settings', 'bottom', 'monospace 30',
                        '2236962', '16777215', '2643319', '3355443', '--workspace-colors',
                        '0', '16777215', '0', '16777215', '0', '8947848', '0', '16711680', '0', '--height', '40', '--status-padding', '4',
                        '--status-edge-padding', '20', '--no-tray', '--', RbConfig.ruby, '-e', code, 'a b', err: File::NULL)
    sleep 0.3
    connection = X11.XOpenDisplay(":#{Integer(display)}")
    root = X11.XDefaultRootWindow(connection)
    X11.XQueryTree(connection, root, root_return, parent, children, count)
    abort 'configured bar missing' unless count[0, Fiddle::SIZEOF_INT].unpack1('I') == 1
    list = Fiddle::Pointer.new(children[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
    configured = list[0, Fiddle::SIZEOF_LONG].unpack1('L!')
    X11.XFree(list)
    geometry = Array.new(6) { Fiddle::Pointer.malloc(Fiddle::SIZEOF_INT) }
    X11.XGetGeometry(connection, configured, root_return, *geometry)
    abort 'configured bar geometry incorrect' unless geometry.first(4).map { |v| v[0, Fiddle::SIZEOF_INT].unpack1('i') } == [0, 560, 800, 40]
    X11.XGetWindowProperty(connection, configured, strut, 0, 12, 0, 6, actual_type, actual_format, items, remaining, data)
    values = Fiddle::Pointer.new(data[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
    abort 'configured strut incorrect' unless values[0, 12 * Fiddle::SIZEOF_LONG].unpack('L!*')[3] == 40
    X11.XFree(values)
    Timeout.timeout(10) do
      loop do
        image = X11.XGetImage(connection, configured, 0, 0, 800, 40, -1, 2)
        correct = (X11.XGetPixel(image, 779, 0) & 0xffffff) == 0x222222 &&
          (X11.XGetPixel(image, 779, 4) & 0xffffff) == 0x0000ff && (X11.XGetPixel(image, 780, 4) & 0xffffff) == 0x222222
        X11.XDestroyImage(image)
        break if correct
        sleep 0.02
      end
    end
    X11.XChangeProperty(connection, root, names, utf8, 8, 0, "1\0".b, 2)
    X11.XChangeProperty(connection, root, current, 6, 32, 0, [0].pack('L!'), 1)
    X11.XSync(connection, 0)
    sleep 0.2
    image = X11.XGetImage(connection, configured, 0, 0, 50, 40, -1, 2)
    abort 'custom workspace background incorrect' unless (X11.XGetPixel(image, 0, 0) & 0xffffff) == 0
    pixels = (0...50).flat_map { |x| (0...40).map { |y| X11.XGetPixel(image, x, y) & 0xffffff } }
    abort 'custom workspace text missing' unless pixels.include?(0xffffff)
    X11.XDestroyImage(image)
    urgent = X11.XInternAtom(connection, '_MORTAR_URGENT_WORKSPACES', 0)
    X11.XChangeProperty(connection, root, urgent, 6, 32, 0, [0].pack('L!'), 1)
    X11.XSync(connection, 0)
    sleep 0.2
    image = X11.XGetImage(connection, configured, 0, 0, 50, 40, -1, 2)
    pixels = (0...50).flat_map { |x| (0...40).map { |y| X11.XGetPixel(image, x, y) & 0xffffff } }
    abort 'custom urgent text missing' unless pixels.include?(0xff0000)
    abort 'custom urgent border incorrect' unless (X11.XGetPixel(image, 0, 0) & 0xffffff) == 0 && !pixels.include?(0x2f343a)
    X11.XDestroyImage(image)
    X11.XChangeProperty(connection, root, urgent, 6, 32, 0, '', 0)
    X11.XSync(connection, 0)
    X11.XCloseDisplay(connection)
    Process.kill('TERM', pid)
    Process.wait(pid)
  end

  unless multi
    click_reader, click_writer = IO.pipe
    status = 'require "json"; STDOUT.puts({version: 1, click_events: true}.to_json); STDOUT.puts([[{full_text: "W" * 200, name: "clipped", background: "#ff0000"}, {full_text: "right", name: "right", instance: "one", min_width: 100, background: "#00ff00"}]].first.to_json.prepend("[")); STDOUT.flush; STDIN.each_line { |line| STDERR.write(line); STDERR.flush }'
    pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, '--mortar-settings', 'bottom', 'monospace 10',
                        '0', '16777215', '2643319', '0', '--no-tray', '--', RbConfig.ruby, '-e', status, err: click_writer)
    click_writer.close
    connection = X11.XOpenDisplay(":#{Integer(display)}")
    root = X11.XDefaultRootWindow(connection)
    label = ('W' * 20 + "\0").b
    X11.XChangeProperty(connection, root, names, utf8, 8, 0, label, label.bytesize)
    X11.XChangeProperty(connection, root, current, 6, 32, 0, [0].pack('L!'), 1)
    X11.XSync(connection, 0)
    Timeout.timeout(10) do
      loop do
        X11.XQueryTree(connection, root, root_return, parent, children, count)
        if count[0, Fiddle::SIZEOF_INT].unpack1('I') == 1
          list = Fiddle::Pointer.new(children[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
          window = list[0, Fiddle::SIZEOF_LONG].unpack1('L!')
          X11.XFree(list)
          image = X11.XGetImage(connection, window, 0, 0, 800, bar_height, -1, 2)
          ready = !image.null? && (X11.XGetPixel(image, 700, 2) & 0xffffff) == 0x00ff00 &&
            (X11.XGetPixel(image, 1, 2) & 0xffffff) == 0x285577 &&
            (X11.XGetPixel(image, 8, 2) & 0xffffff) == 0xff0000
          X11.XDestroyImage(image) unless image.null?
          break if ready
        end
        sleep 0.02
      end
    end
    image = X11.XGetImage(connection, window, 0, 0, 800, bar_height, -1, 2)
    workspace_end = (0...690).find { |x| (X11.XGetPixel(image, x, 2) & 0xffffff) == 0xff0000 }
    abort 'clipped status block missing' unless workspace_end
    abort 'status text spilled into adjacent block' if (750...790).any? { |x| (3...bar_height - 3).any? { |y| (X11.XGetPixel(image, x, y) & 0xffffff) != 0x00ff00 } }
    X11.XDestroyImage(image)
    [[workspace_end - 1, 3], [700, 1], [workspace_end, 3]].each do |x, button|
      X11.XTestFakeMotionEvent(connection, 0, x, 600 - bar_height + 4, 0)
      X11.XTestFakeButtonEvent(connection, button, 1, 0)
      X11.XTestFakeButtonEvent(connection, button, 0, 0)
      X11.XSync(connection, 0)
    end
    abort 'click stream missing opening bracket' unless Timeout.timeout(10) { click_reader.gets } == "[\n"
    first = JSON.parse(Timeout.timeout(10) { click_reader.gets })
    abort 'click stream missing separator' unless Timeout.timeout(10) { click_reader.gets } == ",\n"
    second = JSON.parse(Timeout.timeout(10) { click_reader.gets })
    abort "ordinary click incorrect: #{first}" unless first['name'] == 'right' && first['instance'] == 'one' && first['button'] == 1 && first['x'] == 700 && first['relative_x'] == 6 && first['width'] == 100 && first['height'] == bar_height
    abort "clipped click incorrect: #{second}" unless second['name'] == 'clipped' && second['button'] == 3 && second['x'] == workspace_end && second['relative_x'] == workspace_end + 116 && second['width'] == 801 && second['height'] == bar_height
    X11.XCloseDisplay(connection)
    click_reader.close
    Process.kill('TERM', pid)
    Process.wait(pid)

    [40, 41].each do |height|
      label_rows = []
      ['Hg', 'xy'].each do |label|
        status = "STDOUT.write(%q({\"version\":1}\n[[{\"full_text\":\"#{label}\"}]]\n)); STDOUT.flush; STDIN.read"
        pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, '--mortar-settings', 'bottom', 'monospace 10',
                            '0', '16777215', '0', '0', '--workspace-colors',
                            '0', '16777215', '0', '16777215', '0', '16777215', '0', '16777215', '3093562',
                            '--height', height.to_s, '--no-tray', '--', RbConfig.ruby, '-e', status)
        sleep 0.3
        connection = X11.XOpenDisplay(":#{Integer(display)}")
        root = X11.XDefaultRootWindow(connection)
        X11.XChangeProperty(connection, root, names, utf8, 8, 0, "#{label}\0".b, label.bytesize + 1)
        X11.XChangeProperty(connection, root, current, 6, 32, 0, [0].pack('L!'), 1)
        X11.XSync(connection, 0)
        sleep 0.2
        X11.XQueryTree(connection, root, root_return, parent, children, count)
        abort 'alignment bar missing' unless count[0, Fiddle::SIZEOF_INT].unpack1('I') == 1
        list = Fiddle::Pointer.new(children[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
        aligned = list[0, Fiddle::SIZEOF_LONG].unpack1('L!')
        X11.XFree(list)
        rows = nil
        deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) + 10
        loop do
          image = X11.XGetImage(connection, aligned, 0, 0, 800, height, -1, 2)
          rows = [(0...100), (700...800)].map do |columns|
            (0...height).select { |y| columns.any? { |x| (X11.XGetPixel(image, x, y) & 0xffffff) != 0 } }
          end
          X11.XDestroyImage(image)
          break if !rows[0].empty? && rows[0] == rows[1]
          abort "workspace/status baseline mismatch at height #{height}: #{rows.inspect}" if Process.clock_gettime(Process::CLOCK_MONOTONIC) >= deadline
          sleep 0.02
        end
        abort "text outside center at height #{height}: #{rows[0].inspect}" unless (rows[0].first + rows[0].last - (height - 1)).abs <= 10
        label_rows << rows[0]
        X11.XCloseDisplay(connection)
        Process.kill('TERM', pid)
        Process.wait(pid)
      end
      abort "different glyph ink unexpectedly shares bounds at height #{height}" if label_rows[0] == label_rows[1]
      abort "logical baseline changed with glyph ink at height #{height}: #{label_rows.inspect}" unless label_rows[0].first < label_rows[1].first && label_rows[0].last >= label_rows[1].last
    end
  end

  if multi
    [['right', 1], ['missing', 0], ['*', 3]].each do |name, expected|
      pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, '--mortar-settings', 'top', 'monospace 10',
                          '2236962', '16777215', '2643319', '3355443', '--no-tray', '--output', name, '--')
      sleep 0.2
      connection = X11.XOpenDisplay(":#{Integer(display)}")
      root = X11.XDefaultRootWindow(connection)
      Timeout.timeout(10) do
        loop do
          X11.XQueryTree(connection, root, root_return, parent, children, count)
          break if count[0, Fiddle::SIZEOF_INT].unpack1('I') == expected
          list = Fiddle::Pointer.new(children[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
          X11.XFree(list) unless list.null?
          sleep 0.02
        end
      end
      list = Fiddle::Pointer.new(children[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
      if expected == 1
        selected = list[0, Fiddle::SIZEOF_LONG].unpack1('L!')
        geometry = Array.new(6) { Fiddle::Pointer.malloc(Fiddle::SIZEOF_INT) }
        X11.XGetGeometry(connection, selected, root_return, *geometry)
        abort 'wrong selected output' unless geometry[0][0, Fiddle::SIZEOF_INT].unpack1('i') == 400
      end
      X11.XFree(list) unless list.null?
      X11.XCloseDisplay(connection)
      Process.kill('TERM', pid)
      Process.wait(pid)
    end
  end

  unless multi
    signals_reader, signals_writer = IO.pipe
    code = 'trap("USR1") { STDERR.puts("stop") }; trap("USR2") { STDERR.puts("continue") }; STDERR.sync = true; STDERR.puts(Process.pid); sleep 0.5; STDOUT.write(%Q({"version":1,"stop_signal":#{Signal.list["USR1"]},"cont_signal":#{Signal.list["USR2"]}}\n[[]\n)); STDOUT.flush; loop { sleep 1 }'
    pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, '--mortar-settings', 'top', 'monospace 10',
                        '2236962', '16777215', '2643319', '3355443', '--hidden', '--no-tray', '--', RbConfig.ruby, '-e', code, err: signals_writer)
    signals_writer.close
    status_pid = Integer(Timeout.timeout(10) { signals_reader.gets })
    sleep 0.2
    state = -> { IO.popen(['ps', '-o', 'stat=', '-p', status_pid.to_s], &:read).strip }
    abort 'status stopped before header' if state.call.start_with?('T')
    abort 'missing initial stop' unless Timeout.timeout(10) { signals_reader.gets } == "stop\n"
    connection = X11.XOpenDisplay(":#{Integer(display)}")
    root = X11.XDefaultRootWindow(connection)
    key = X11.XKeysymToKeycode(connection, 0xffeb)
    abort 'Super key unavailable' if key == 0
    get_windows = lambda do
      X11.XSync(connection, 0)
      X11.XQueryTree(connection, root, root_return, parent, children, count)
      n = count[0, Fiddle::SIZEOF_INT].unpack1('I')
      list = Fiddle::Pointer.new(children[0, Fiddle::SIZEOF_VOIDP].unpack1('J'))
      result = n == 0 ? [] : list[0, n * Fiddle::SIZEOF_LONG].unpack('L!*')
      X11.XFree(list) unless list.null?
      result
    end
    sleep 0.2
    abort 'hidden bar visible' unless get_windows.call.empty?
    X11.XTestFakeKeyEvent(connection, key, 1, 0)
    X11.XSync(connection, 0)
    Timeout.timeout(10) { sleep 0.02 until get_windows.call.size == 1 }
    abort 'missing continue' unless Timeout.timeout(10) { signals_reader.gets } == "continue\n"
    window = get_windows.call.first
    [strut, X11.XInternAtom(connection, '_MORTAR_BAR_OUTPUT', 0)].each do |property|
      X11.XGetWindowProperty(connection, window, property, 0, 12, 0, 6, actual_type, actual_format, items, remaining, data)
      abort 'revealed bar reserved space' unless items[0, Fiddle::SIZEOF_LONG].unpack1('L!') == 0
    end
    X11.XTestFakeKeyEvent(connection, key, 0, 0)
    X11.XSync(connection, 0)
    Timeout.timeout(10) { sleep 0.02 until get_windows.call.empty? }
    abort 'missing stop' unless Timeout.timeout(10) { signals_reader.gets } == "stop\n"
    urgent = X11.XInternAtom(connection, '_MORTAR_URGENT_WORKSPACES', 0)
    X11.XChangeProperty(connection, root, urgent, 6, 32, 0, [1].pack('L!'), 1)
    X11.XSync(connection, 0)
    Timeout.timeout(10) { sleep 0.02 until get_windows.call.size == 1 }
    abort 'missing urgent continue' unless Timeout.timeout(10) { signals_reader.gets } == "continue\n"
    X11.XTestFakeKeyEvent(connection, key, 1, 0)
    X11.XSync(connection, 0)
    X11.XChangeProperty(connection, root, urgent, 6, 32, 0, '', 0)
    X11.XSync(connection, 0)
    sleep 0.2
    abort 'modifier did not keep bar visible' unless get_windows.call.size == 1
    X11.XTestFakeKeyEvent(connection, key, 0, 0)
    X11.XSync(connection, 0)
    Timeout.timeout(10) { sleep 0.02 until get_windows.call.empty? }
    abort 'missing stop after urgency' unless Timeout.timeout(10) { signals_reader.gets } == "stop\n"
    X11.XChangeProperty(connection, root, urgent, 6, 32, 0, [1].pack('L!'), 1)
    X11.XSync(connection, 0)
    Timeout.timeout(10) { sleep 0.02 until get_windows.call.size == 1 }
    X11.XChangeProperty(connection, root, urgent, 6, 32, 0, '', 0)
    X11.XSync(connection, 0)
    Timeout.timeout(10) { sleep 0.02 until get_windows.call.empty? }
    X11.XCloseDisplay(connection)
    Process.kill('TERM', pid)
    Process.wait(pid)
    signals_reader.close
  end

  pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, RbConfig.ruby, '-e',
                      'STDOUT.write(%Q({"version":1}\n[[{"full_text":"overflow","border":"#ffffff","border_left":2147483647,"border_right":2147483647}]]\n)); STDOUT.flush; sleep 1')
  sleep 0.5
  abort 'bar exited on extreme border widths' unless Process.waitpid(pid, Process::WNOHANG).nil?
  Process.kill('TERM', pid)
  Process.wait(pid)

  unless multi
    ready_reader, ready_writer = IO.pipe
    code = 'trap("USR1") { STDOUT.reopen(File::NULL, "w"); STDERR.write("closed"); STDERR.flush }; STDERR.puts(Process.pid); STDERR.flush; sleep 30'
    pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, RbConfig.ruby, '-e', code, err: ready_writer)
    ready_writer.close
    status_pid = Integer(Timeout.timeout(10) { ready_reader.gets })
    pipe = File.readlink("/proc/#{status_pid}/fd/1") if File.directory?("/proc/#{pid}/fd")
    count_pipes = if !pipe && system('command -v procstat >/dev/null 2>&1')
      -> { IO.popen(['procstat', '-f', pid.to_s], &:read).lines.count { |line| line.match?(/\bpipe\b/) } }
    end
    before = count_pipes.call if count_pipes
    Process.kill('USR1', status_pid)
    # The bar shares this stderr pipe, so skip any unrelated diagnostics ahead of "closed".
    received = +''
    begin
      Timeout.timeout(10) { received << ready_reader.readpartial(256) until received.include?('closed') }
    rescue Timeout::Error, EOFError
      nil
    end
    abort "status did not close stdout (stderr: #{received.inspect})" unless received.include?('closed')
    if pipe
      Timeout.timeout(10) do
        sleep 0.02 while Dir.children("/proc/#{pid}/fd").any? { |fd| (File.readlink("/proc/#{pid}/fd/#{fd}") rescue '') == pipe }
      end
    else
      Timeout.timeout(10) { sleep 0.02 while before && before > 0 && count_pipes.call != before - 1 }
    end
    ready_reader.close
    Process.kill('TERM', pid)
    Process.wait(pid)
  end

  unless multi
    [false, true].each do |disabled|
      status_reader, status_writer = IO.pipe
      header = disabled ? '{"version":1,"stop_signal":0,"cont_signal":0}' : '{"version":1}'
      code = 'STDERR.puts(Process.pid); STDERR.flush; sleep 0.5; STDOUT.puts(ARGV[0]); STDOUT.puts("[[]"); STDOUT.flush; loop { sleep 1 }'
      pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, '--mortar-settings', 'top', 'monospace 10',
                          '2236962', '16777215', '2643319', '3355443', '--hidden', '--no-tray', '--', RbConfig.ruby, '-e', code, header, err: status_writer)
      status_writer.close
      status_pid = Integer(Timeout.timeout(10) { status_reader.gets })
      connection = X11.XOpenDisplay(":#{Integer(display)}")
      key = X11.XKeysymToKeycode(connection, 0xffeb)
      state = -> { IO.popen(['ps', '-o', 'stat=', '-p', status_pid.to_s], &:read).strip }
      if disabled
        sleep 0.8
        abort 'zero stop signal stopped status' if state.call.start_with?('T')
        X11.XTestFakeKeyEvent(connection, key, 1, 0)
        X11.XSync(connection, 0)
        sleep 0.2
        abort 'zero continue signal stopped status' if state.call.start_with?('T')
        X11.XTestFakeKeyEvent(connection, key, 0, 0)
        X11.XSync(connection, 0)
        sleep 0.2
        abort 'zero stop signal stopped status after reveal' if state.call.start_with?('T')
      else
        Timeout.timeout(10) { sleep 0.02 until state.call.start_with?('T') }
        X11.XTestFakeKeyEvent(connection, key, 1, 0)
        X11.XSync(connection, 0)
        Timeout.timeout(10) { sleep 0.02 while state.call.start_with?('T') }
        X11.XTestFakeKeyEvent(connection, key, 0, 0)
        X11.XSync(connection, 0)
        Timeout.timeout(10) { sleep 0.02 until state.call.start_with?('T') }
      end
      X11.XCloseDisplay(connection)
      Process.kill('TERM', pid)
      Timeout.timeout(10) { Process.wait(pid) }
      Timeout.timeout(10) { sleep 0.02 until state.call.empty? || state.call.start_with?('Z') }
      status_reader.close
    end
  end

  unless multi
    status_reader, status_writer = IO.pipe
    code = 'STDERR.puts(Process.pid); STDERR.flush; STDOUT.puts(%q({"version":1})); STDOUT.flush; loop { sleep 1 }'
    pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, '--mortar-settings', 'top', 'monospace 10',
                        '2236962', '16777215', '2643319', '3355443', '--hidden', '--no-tray', '--', RbConfig.ruby, '-e', code, err: status_writer)
    status_writer.close
    status_pid = Integer(Timeout.timeout(10) { status_reader.gets })
    state = -> { IO.popen(['ps', '-o', 'stat=', '-p', status_pid.to_s], &:read).strip }
    Timeout.timeout(10) { sleep 0.02 until state.call.start_with?('T') }
    Process.kill('KILL', pid)
    Process.wait(pid)
    Timeout.timeout(10) { sleep 0.02 until state.call.empty? || state.call.start_with?('Z') }
    status_reader.close
  end

  if File.file?('/proc/self/stat')
    [false, true].each do |leader_exits|
      child_reader, child_writer = IO.pipe
      code = "child = fork { loop { sleep 1 } }; STDERR.puts(child); STDERR.flush; #{leader_exits ? 'exit!' : 'loop { sleep 1 }'}"
      pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, RbConfig.ruby, '-e', code, err: child_writer)
      child_writer.close
      descendant = Integer(Timeout.timeout(10) { child_reader.gets })
      sleep 1.2 if leader_exits
      Process.kill('KILL', pid)
      Process.wait(pid)
      Timeout.timeout(10) do
        loop do
          state = File.read("/proc/#{descendant}/stat").split[2] rescue 'Z'
          break if state == 'Z'
          sleep 0.05
        end
      end
      child_reader.close
    end

    child_reader, child_writer = IO.pipe
    code = 'child = fork { loop { sleep 1 } }; STDERR.puts(child); STDERR.flush; loop { sleep 1 }'
    pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, RbConfig.ruby, '-e', code, err: child_writer)
    child_writer.close
    descendant = Integer(Timeout.timeout(10) { child_reader.gets })
    watchdog = Integer(File.read("/proc/#{descendant}/stat").split[4])
    Process.kill('KILL', watchdog)
    Timeout.timeout(10) { Process.wait(pid) }
    Timeout.timeout(10) do
      loop do
        state = File.read("/proc/#{descendant}/stat").split[2] rescue 'Z'
        break if state == 'Z'
        sleep 0.05
      end
    end
    child_reader.close

    child_reader, child_writer = IO.pipe
    code = 'child = fork { loop { sleep 1 } }; STDERR.puts(child); STDERR.flush; STDOUT.write(%Q({"version":1}\n[invalid]\n)); STDOUT.flush; loop { sleep 1 }'
    pid = Process.spawn({ 'DISPLAY' => ":#{Integer(display)}" }, bar, RbConfig.ruby, '-e', code, err: child_writer)
    child_writer.close
    descendant = Integer(Timeout.timeout(10) { child_reader.gets })
    diagnostics = Thread.new { child_reader.read }
    Timeout.timeout(10) do
      loop do
        state = File.read("/proc/#{descendant}/stat").split[2] rescue 'Z'
        break if state == 'Z'
        sleep 0.05
      end
    end
    Process.kill('TERM', pid)
    _, status = Process.wait2(pid)
    output = diagnostics.value
    abort "bar failed: #{output}" unless status.success?
    child_reader.close
  end
ensure
  reader.close
  Process.kill('TERM', server) rescue nil
  Process.wait(server)
end
