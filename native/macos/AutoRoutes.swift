import Foundation

// Keep ADB discovery off the event tap. Never group devices by their model
// or displayed name. A transport ID is valid only for the current ADB server.
final class AutoRoutes {
  static let shared = AutoRoutes()
  struct Link {
    let serial: String
    let wired: Bool
    let identity: String
    let address: String
    let transport: String
    var rank: Int { wired ? 0 : serial.contains("_adb-tls-connect") ? 1 : 2 }
  }
  private var links = [String: Link]()
  private var selected = [String: Link]()
  private var retry = [String: TimeInterval]()
  private var generation = UUID()
  private var busy = false
  private var next: TimeInterval = 0
  private(set) var message = ""
  private var clock: TimeInterval { ProcessInfo.processInfo.systemUptime }

  func reset() {
    generation = UUID()
    busy = false
    links.removeAll()
    selected.removeAll()
    retry.removeAll()
    next = 0
    message = ""
  }

  func match(_ address: String) -> Link? {
    let normalized = address.uppercased().replacingOccurrences(of: "-", with: ":")
    let matches = selected.values.filter { $0.address == normalized }
    return matches.count == 1 ? matches.first : nil
  }

  private static func run(_ adb: String, _ arguments: [String]) -> String? {
    guard adb.hasPrefix("/") else { return nil }
    let task = Process(), pipe = Pipe()
    task.executableURL = URL(fileURLWithPath: adb)
    task.arguments = arguments
    task.standardInput = FileHandle.nullDevice
    task.standardOutput = pipe
    task.standardError = FileHandle.nullDevice
    do { try task.run() } catch { return nil }
    DispatchQueue.global().asyncAfter(deadline: .now() + 2) {
      if task.isRunning { task.terminate() }
    }
    let data = pipe.fileHandleForReading.readDataToEndOfFile()
    task.waitUntilExit()
    guard task.terminationStatus == 0 else { return nil }
    return String(decoding: data, as: UTF8.self)
  }

  private static func discover(_ adb: String, cache: [String: Link]) -> ([String: Link], String) {
    guard let output = run(adb, ["devices", "-l"]) else { return ([:], "无法读取 ADB 设备") }
    let env = ProcessInfo.processInfo.environment
    var found = [String: Link]()
    var warning = ""
    for line in output.split(whereSeparator: \.isNewline) {
      let parts = line.split(whereSeparator: \.isWhitespace).map(String.init)
      guard parts.count >= 2 else { continue }
      let serial = parts[0]
      if let only = env["PTRRELAY_SERIAL"], !only.isEmpty && serial != only { continue }
      if parts[1] == "unauthorized" { warning = "请在 Android 上确认 USB 调试授权" }
      guard parts[1] == "device", let token = parts.first(where: { $0.hasPrefix("transport_id:") }),
            let number = UInt64(token.dropFirst(13)) else { continue }
      if let old = cache[serial], old.transport == token {
        found[serial] = old
        continue
      }
      guard let reply = run(adb, ["-t", String(number), "shell",
        "getprop ro.serialno; settings get secure bluetooth_address"]) else { continue }
      let lines = reply.components(separatedBy: .newlines)
      guard let id = lines.first, id.lowercased() != "unknown",
            id.range(of: #"^[a-zA-Z0-9_.-]{1,128}$"#, options: .regularExpression) != nil else { continue }
      if let expected = env["PTRRELAY_DEVICE"], !expected.isEmpty && id != expected { continue }
      let address = lines.dropFirst().first?.uppercased() ?? ""
      found[serial] = Link(serial: serial, wired: parts.contains { $0.hasPrefix("usb:") },
                           identity: id, address: address, transport: token)
    }
    return (found, warning)
  }

  func tick() {
    guard !busy, clock >= next, hub_running() == 1, pref("mode") == "Auto" else { return }
    busy = true
    let token = generation, cache = links, adb = String(cString: hub_adb_path())
    DispatchQueue.global(qos: .utility).async {
      let (found, warning) = Self.discover(adb, cache: cache)
      DispatchQueue.main.async {
        guard token == self.generation else { return }
        self.busy = false
        guard hub_running() == 1 && pref("mode") == "Auto" else { return }
        self.next = self.clock + 1
        self.message = warning
        self.apply(found)
      }
    }
  }

  func apply(_ found: [String: Link]) {
    links = found
    let groups = Dictionary(grouping: found.values, by: \.identity)
    for id in Array(selected.keys) where groups[id] == nil {
      hub_route(id, "", 0)
      selected[id] = nil
    }
    for (id, routes) in groups {
      if let old = selected[id], hub_route_failed(id) == 1, retry[old.serial] == nil {
        retry[old.serial] = clock + 10
      }
      let sorted = routes.sorted { ($0.rank, $0.serial) < ($1.rank, $1.serial) }
      guard let best = sorted.first(where: { retry[$0.serial, default: 0] <= clock }) else {
        if let old = selected[id], found[old.serial] == nil {
          hub_route(id, "", 0)
          selected[id] = nil
        }
        continue
      }
      if let old = selected[id], old.serial == best.serial && old.transport != best.transport {
        hub_route(id, "", 0)
      }
      retry[best.serial] = nil
      selected[id] = best
      hub_route(id, best.serial, best.wired ? 1 : 0)
    }
  }
}
