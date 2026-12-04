require 'fiddle/import'
require 'tmpdir'
require 'timeout'
require 'socket'

module X
  extend Fiddle::Importer
  dlload File.join(IO.popen(['pkg-config', '--variable=libdir', 'x11'], &:read).strip, 'libX11.so.6'),
         File.join(IO.popen(['pkg-config', '--variable=libdir', 'xtst'], &:read).strip, 'libXtst.so.6')
  extern 'void *XOpenDisplay(char *)'
  extern 'int XCloseDisplay(void *)'
  extern 'unsigned long XDefaultRootWindow(void *)'
  extern 'unsigned long XCreateSimpleWindow(void *, unsigned long, int, int, unsigned int, unsigned int, unsigned int, unsigned long, unsigned long)'
  extern 'int XMapWindow(void *, unsigned long)'
  extern 'int XSync(void *, int)'
  extern 'int XPending(void *)'
  extern 'int XNextEvent(void *, void *)'
  extern 'int XGetGeometry(void *, unsigned long, void *, void *, void *, void *, void *, void *, void *)'
  extern 'unsigned long XInternAtom(void *, char *, int)'
  extern 'int XChangeProperty(void *, unsigned long, unsigned long, unsigned long, int, int, void *, int)'
  extern 'int XGetWindowProperty(void *, unsigned long, unsigned long, long, long, int, unsigned long, void *, void *, void *, void *, void *)'
  extern 'int XFree(void *)'
  extern 'int XGetInputFocus(void *, void *, void *)'
  extern 'unsigned int XKeysymToKeycode(void *, unsigned long)'
  extern 'int XTestFakeKeyEvent(void *, unsigned int, int, unsigned long)'
  extern 'int XTestFakeButtonEvent(void *, unsigned int, int, unsigned long)'
  extern 'int XTestFakeMotionEvent(void *, int, int, int, unsigned long)'
end

def wait_for
  Timeout.timeout(10) do
    loop do
      value = yield
      return value if value
      sleep 0.01
    end
  end
end

def geometry(display, window)
  root = Fiddle::Pointer.malloc(Fiddle::SIZEOF_LONG)
  fields = Array.new(6) { Fiddle::Pointer.malloc(Fiddle::SIZEOF_INT) }
  raise 'XGetGeometry failed' if X.XGetGeometry(display, window, root, *fields) == 0
  fields.map { |field| field[0, Fiddle::SIZEOF_INT].unpack1('i!') }
end

def property(display, window, name)
  atom = X.XInternAtom(display, name, 0)
  type, format, count, remaining, data = [Fiddle::SIZEOF_LONG, Fiddle::SIZEOF_INT, Fiddle::SIZEOF_LONG, Fiddle::SIZEOF_LONG, Fiddle::SIZEOF_VOIDP].map { |size| Fiddle::Pointer.malloc(size) }
  raise 'XGetWindowProperty failed' unless X.XGetWindowProperty(display, window, atom, 0, 32, 0, 0, type, format, count, remaining, data) == 0
  address = data[0, Fiddle::SIZEOF_VOIDP].unpack1('J')
  begin
    return [] if address.zero?
    raise "invalid property #{name}" unless format[0, Fiddle::SIZEOF_INT].unpack1('i!') == 32
    Fiddle::Pointer.new(address)[0, count[0, Fiddle::SIZEOF_LONG].unpack1('L!') * Fiddle::SIZEOF_LONG].unpack('L!*')
  ensure
    X.XFree(address) unless address.zero?
  end
end

def focus(display)
  window = Fiddle::Pointer.malloc(Fiddle::SIZEOF_LONG)
  revert = Fiddle::Pointer.malloc(Fiddle::SIZEOF_INT)
  X.XGetInputFocus(display, window, revert)
  window[0, Fiddle::SIZEOF_LONG].unpack1('L!')
end

def workspace(number)
  UNIXSocket.open(ENV.fetch('MORTARSOCK')) do |socket|
    request = "eval (workspace #{number})"
    socket.write([request.bytesize].pack('N') + request)
    response = socket.read(socket.read(4).unpack1('N'))
    raise "workspace switch failed: #{response}" if response.include?('error')
  end
end

%w[center edge empty overlay switched].each do |scenario|
  Dir.mktmpdir('mortar-cross-output-') do |dir|
    xvfb = wm = display = nil
    begin
      reader, writer = IO.pipe
      xvfb = Process.spawn('Xvfb', '-noreset', '-displayfd', '3', '-screen', '0', '1600x600x24', 3 => writer, out: File::NULL, err: File::NULL)
      writer.close
      number = Timeout.timeout(10) { reader.gets }
      reader.close
      raise 'Xvfb failed' unless number
      ENV['DISPLAY'] = ":#{Integer(number)}"
      ENV['XDG_CONFIG_HOME'] = ENV['HOME'] = ENV['XDG_RUNTIME_DIR'] = dir
      ENV['MORTARSOCK'] = File.join(dir, 'socket')
      xrandr = ARGV.fetch(1)
      raise 'left monitor setup failed' unless system(xrandr, '--setmonitor', 'LEFT', '800/200x600/150+0+0', 'screen', out: File::NULL)
      raise 'right monitor setup failed' unless system(xrandr, '--setmonitor', 'RIGHT', '800/200x600/150+800+0', 'none', out: File::NULL)
      monitors = IO.popen([xrandr, '--listactivemonitors'], &:read)
      raise "expected two monitors: #{monitors}" unless monitors.include?('Monitors: 2') && monitors.include?('LEFT') && monitors.include?('RIGHT')
      Dir.mkdir(File.join(dir, 'mortar'))
      File.write(File.join(dir, 'mortar', 'config.scm'), "(bar-mode 'hide)\n(floating-modifier 8)\n")
      display = X.XOpenDisplay(nil)
      raise 'XOpenDisplay failed' if display.null?
      root = X.XDefaultRootWindow(display)
      wm = Process.spawn(File.expand_path(ARGV.fetch(0)), in: File::NULL, out: File::NULL, err: File.join(dir, 'wm.log'))
      wait_for { File.socket?(ENV['MORTARSOCK']) }
      create = lambda do |floating|
        window = X.XCreateSimpleWindow(display, root, 0, 0, 200, 150, 0, 0, 0)
        if floating
          X.XChangeProperty(display, window, X.XInternAtom(display, '_NET_WM_WINDOW_TYPE', 0), 4, 32, 0, [X.XInternAtom(display, '_NET_WM_WINDOW_TYPE_DIALOG', 0)].pack('L!'), 1)
        end
        X.XMapWindow(display, window)
        X.XSync(display, 0)
        wait_for { property(display, window, '_NET_WM_DESKTOP').length == 1 }
        window
      end
      source = create.call(false)
      protocols = X.XInternAtom(display, 'WM_PROTOCOLS', 0)
      take_focus = X.XInternAtom(display, 'WM_TAKE_FOCUS', 0)
      X.XChangeProperty(display, source, protocols, 4, 32, 0, [take_focus].pack('L!'), 1)
      X.XSync(display, 0)
      wait_for { geometry(display, source)[2] > 700 }
      workspace(2)
      target = create.call(false) unless scenario == 'empty'
      wait_for { geometry(display, target)[0] >= 800 } if target
      overlay = create.call(true) if scenario == 'overlay'
      wait_for { geometry(display, overlay)[0] >= 800 } if overlay
      windows = [source, target, overlay].compact
      before = windows.map { |window| geometry(display, window) }
      desktops = windows.map { |window| property(display, window, '_NET_WM_DESKTOP') }
      raise "unexpected desktops: #{desktops.inspect}" unless desktops == [[0]] + Array.new(windows.size - 1) { [1] }
      source_geometry = before.first
      destination = scenario == 'overlay' ? before.last : (target ? before[1] : [800, 0, 800, 600])
      x = destination[0] + (scenario == 'edge' ? 10 : destination[2] / 2)
      y = destination[1] + destination[3] / 2
      alt = X.XKeysymToKeycode(display, 0xffe9)
      raise 'Alt key missing' if alt == 0
      X.XTestFakeMotionEvent(display, -1, source_geometry[0] + source_geometry[2] / 2, source_geometry[1] + source_geometry[3] / 2, 0)
      X.XTestFakeKeyEvent(display, alt, 1, 0)
      X.XTestFakeButtonEvent(display, 1, 1, 0)
      X.XSync(display, 0)
      sleep 0.1
      X.XTestFakeMotionEvent(display, -1, x, y, 0)
      X.XSync(display, 0)
      sleep 0.1
      raise "#{scenario}: layout changed before release" unless windows.map { |window| geometry(display, window) } == before
      raise "#{scenario}: desktop changed before release" unless windows.map { |window| property(display, window, '_NET_WM_DESKTOP') } == desktops
      if scenario == 'switched'
        workspace(2)
        workspace(1)
      end
      event = Fiddle::Pointer.malloc(192)
      X.XNextEvent(display, event) while X.XPending(display) > 0
      X.XTestFakeButtonEvent(display, 1, 0, 0)
      X.XTestFakeKeyEvent(display, alt, 0, 0)
      X.XSync(display, 0)
      if scenario == 'overlay' || scenario == 'switched'
        sleep 0.2
        raise "#{scenario} accepted drop" unless windows.map { |window| geometry(display, window) } == before && windows.map { |window| property(display, window, '_NET_WM_DESKTOP') } == desktops
      else
        wait_for { property(display, source, '_NET_WM_DESKTOP') == [1] && focus(display) == source }
        timestamp = nil
        wait_for do
          X.XSync(display, 0)
          while X.XPending(display) > 0
            X.XNextEvent(display, event)
            if event[0, 4].unpack1('i!') == 33 && event[40, Fiddle::SIZEOF_LONG].unpack1('L!') == protocols &&
                event[56, Fiddle::SIZEOF_LONG].unpack1('L!') == take_focus
              timestamp = event[56 + Fiddle::SIZEOF_LONG, Fiddle::SIZEOF_LONG].unpack1('L!')
            end
          end
          timestamp
        end
        raise 'WM_TAKE_FOCUS used CurrentTime' if timestamp == 0
        wait_for { property(display, root, '_NET_CURRENT_DESKTOP') == [1] }
        if scenario == 'center'
          wait_for { property(display, target, '_NET_WM_DESKTOP') == [0] && geometry(display, source) == before[1] && geometry(display, target) == before[0] }
        elsif scenario == 'edge'
          wait_for { geometry(display, source)[0] >= 800 && geometry(display, source)[0] < geometry(display, target)[0] && property(display, target, '_NET_WM_DESKTOP') == [1] }
          sleep 0.2
          raise 'edge drop lost focus' unless focus(display) == source
        else
          wait_for { geometry(display, source)[0] >= 800 }
        end
      end
    ensure
      X.XCloseDisplay(display) if display && !display.null?
      [wm, xvfb].compact.each do |pid|
        begin
          Process.kill('TERM', pid)
          Process.wait(pid)
        rescue Errno::ESRCH, Errno::ECHILD
        end
      end
    end
  end
end
