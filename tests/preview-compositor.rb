require 'timeout'

reader, writer = IO.pipe
server = Process.spawn('Xvfb', '-noreset', '-displayfd', '3', '-screen', '0', '800x600x24', 3 => writer, out: File::NULL, err: File::NULL)
writer.close
compositor = nil
begin
  display = Timeout.timeout(10) { reader.gets }
  abort 'Xvfb failed to start' unless display
  env = { 'DISPLAY' => ":#{Integer(display)}" }
  compositor = Process.spawn(env, ARGV.fetch(1), '--config', '/dev/null', '--backend', 'xrender', out: File::NULL, err: File::NULL)
  sleep 0.5
  abort 'picom exited' unless Process.waitpid(compositor, Process::WNOHANG).nil?
  abort 'compositor preview test failed' unless system(env, ARGV.fetch(0))
ensure
  if compositor
    begin
      Process.kill('TERM', compositor)
      Process.wait(compositor)
    rescue Errno::ESRCH, Errno::ECHILD
    end
  end
  Process.kill('TERM', server)
  Process.wait(server)
end
