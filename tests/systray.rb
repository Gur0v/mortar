require 'rbconfig'
require 'timeout'

bar, client = ARGV.fetch(0), ARGV.fetch(1)
reader, writer = IO.pipe
server = Process.spawn('Xvfb', '-noreset', '-displayfd', '3', '-screen', '0', '800x600x24', 3 => writer, out: File::NULL, err: File::NULL)
writer.close
begin
  display = Timeout.timeout(10) { reader.gets }
  abort 'Xvfb failed to start' unless display
  env = { 'DISPLAY' => ":#{Integer(display)}" }
  settings = ['--mortar-settings', 'bottom', 'monospace 10', '0', '16777215', '2643319', '0']

  # With the tray enabled, a client can dock, is laid out inside the bar and survives removal of another icon.
  pid = Process.spawn(env, bar, *settings, '--', 'sleep', '60', err: File::NULL)
  begin
    abort 'tray client failed' unless Timeout.timeout(30) { system(env, client) }
    abort 'bar exited unexpectedly' unless Process.waitpid(pid, Process::WNOHANG).nil?
  ensure
    Process.kill('TERM', pid) rescue nil
    Process.wait(pid) rescue nil
  end

  # A second bar runs without the tray and leaves the owned one working; --no-tray creates none.
  pid = Process.spawn(env, bar, *settings, '--', 'sleep', '60', err: File::NULL)
  begin
    sleep 1
    other = Process.spawn(env, bar, *settings, '--', 'sleep', '60', err: File::NULL)
    sleep 0.5
    abort 'second bar exited' unless Process.waitpid(other, Process::WNOHANG).nil?
    abort 'tray stopped working with a second bar' unless Timeout.timeout(30) { system(env, client) }
    Process.kill('TERM', other); Process.wait(other)
  ensure
    Process.kill('TERM', pid) rescue nil
    Process.wait(pid) rescue nil
  end
  pid = Process.spawn(env, bar, *settings, '--no-tray', '--', 'sleep', '60', err: File::NULL)
  begin
    sleep 1
    abort 'tray client succeeded with --no-tray' if Timeout.timeout(30) { system(env, client, err: File::NULL) }
  ensure
    Process.kill('TERM', pid) rescue nil
    Process.wait(pid) rescue nil
  end
ensure
  reader.close
  Process.kill('TERM', server) rescue nil
  Process.wait(server)
end
