// process-spawn.swift - a child spawned with posix_spawn, its output read by two Foundation threads and its exit awaited
import Foundation

func log(_ s: String) { FileHandle.standardError.write((s + "\n").data(using: .utf8)!) }

var out = [Int32](repeating: 0, count: 2), err = [Int32](repeating: 0, count: 2)
precondition(pipe(&out) == 0 && pipe(&err) == 0)

var fa: posix_spawn_file_actions_t? = nil
posix_spawn_file_actions_init(&fa)
posix_spawn_file_actions_adddup2(&fa, out[1], 1)
posix_spawn_file_actions_adddup2(&fa, err[1], 2)
for fd in [out[0], out[1], err[0], err[1]] { posix_spawn_file_actions_addclose(&fa, fd) }

let args = ["/bin/echo", "hello"]
let cargs: [UnsafeMutablePointer<CChar>?] = args.map { strdup($0) } + [nil]
var pid: pid_t = 0
let rc = posix_spawn(&pid, "/bin/echo", &fa, nil, cargs, [nil])
log("spawn rc=\(rc) pid=\(pid)")
close(out[1]); close(err[1])

let group = DispatchGroup()
var results = ["", ""]
let lock = NSLock()
final class ThreadImpl: Thread {
  let task: () -> Void
  init(task: @escaping () -> Void) { self.task = task; super.init() }
  override func main() { task() }
}

func reader(_ idx: Int, _ fd: Int32) -> Thread {
  group.enter()
  let t = ThreadImpl(task: {
    log("reader \(idx) started")
    var data = Data()
    var buf = [UInt8](repeating: 0, count: 4096)
    while true {
      let n = read(fd, &buf, buf.count)
      if n <= 0 { break }
      data.append(contentsOf: buf[0..<n])
    }
    lock.lock(); results[idx] = String(decoding: data, as: UTF8.self); lock.unlock()
    log("reader \(idx) done")
    group.leave()
  })
  t.start()
  return t
}
_ = reader(0, out[0]); _ = reader(1, err[0])

var status: Int32 = 0
group.enter()
DispatchQueue.global().async {
  log("waitpid")
  waitpid(pid, &status, 0)
  group.leave()
}
if group.wait(timeout: .now() + 10) == .timedOut { log("TIMEOUT"); exit(1) }
print("status \(status) out \(results[0].trimmingCharacters(in: .whitespacesAndNewlines))")
print("DONE")
