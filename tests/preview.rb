require 'timeout'

reader, writer = IO.pipe
server = Process.spawn('Xvfb', '-noreset', '-displayfd', '3', '-screen', '0', "800x600x#{ARGV[1] || 24}", *ARGV.drop(2), 3 => writer, out: File::NULL, err: File::NULL)
writer.close
begin
  display = Timeout.timeout(10) { reader.gets }
  abort 'Xvfb failed to start' unless display
  success = system({ 'DISPLAY' => ":#{Integer(display)}" }, ARGV.fetch(0))
  abort 'preview test failed' unless success
ensure
  Process.kill('TERM', server)
  Process.wait(server)
end
