import AppKit

func pref(_ key: String) -> String { String(cString: hub_get(key)) }
private var reports: [[UInt8]] = []

// No event tap, posts, real Bluetooth, ADB or clipboard. All reports terminate
// at a fake subscriber in this process.
@main struct CaptureChecks {
  static func main() throws {
    var dwell = EdgeDwell()
    for i in 0..<5 { precondition(!dwell.allows(0, target: 1, at: Double(i)/10)) }
    precondition(dwell.allows(0, target: 1, at: 0.5))
    precondition(!dwell.allows(1, target: 1, at: 0.55))
    precondition(dwell.due(1.2) && !dwell.allows(1, target: 2, at: 1.2))
    let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
    try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: root) }
    // The Auto regression below must never launch a real adb binary.
    setenv("PTRRELAY_ADB", "/usr/bin/false", 1)
    hub_init(root.path, root.path)
    defer { hub_shutdown() }
    hub_display(1600, 1000)
    hub_set("mode", "Bluetooth")
    hub_start(1)
    precondition(hub_running() == 1)
    hub_ble("mock", 1) { _, bytes, count in
      reports.append(Array(UnsafeBufferPointer(start: bytes, count: Int(count))))
    }
    hub_tick()
    precondition(hub_ready(0) == 1)
    precondition(hub_bluetooth_name("mock", "Demo Tablet") == 1)
    precondition(String(cString: hub_name(0)) == "Demo Tablet")
    hub_bt_display("mock", 2048, 1536, 320)
    hub_tick()
    precondition(hub_width(0) == 1024 && hub_height(0) == 768)
    precondition(String(cString: hub_status(0)).contains("蓝牙 HID"))
    precondition(hub_focus(0, 1023, 500) == 1)
    precondition(String(cString: hub_channel(0)) == "蓝牙 HID")
    precondition(reports.last == [2,0,127,0,0])
    hub_overflow(20, -1)
    precondition(reports.last == [2,0,20,255,0])
    hub_bt_display("mock", 1536, 2048, 320)
    precondition(hub_active() < 0 && hub_width(0) == 768)
    hub_bt_display("mock", 1600, 1600, 320)
    hub_tick()
    reports.removeAll()
    precondition(hub_sync(0, 1) == 0)
    precondition(!String(cString: hub_log()).contains("ADB"))
    var x: Int32 = 0, y: Int32 = 0
    for side: Int32 in 0...3 {
      precondition(hub_center(0, side) == 1)
      let offset: Int32 = side < 2 ? 500 : 800
      precondition(hub_cross(side, offset, &x, &y) == 0)
      precondition(hub_focus(0, x, y) == 1)
      precondition(hub_cross(side ^ 1, side < 2 ? y : x, &x, &y) == -1)
      precondition((side < 2 ? y : x) == offset)
      hub_release()
    }
    // A normal return places the Mac cursor six points from the edge.
    // A reversal at the seam must not require a second trip into the screen.
    precondition(hub_center(0, 0) == 1)
    var buttonHeld = false
    let seam = NativeInput(buttonHeld: { buttonHeld }) { _ in .success }
    let jump = CGEvent(keyboardEventSource: nil, virtualKey: 18, keyDown: true)!
    jump.flags = [.maskControl, .maskAlternate]
    precondition(seam.consume(.keyDown, jump) && hub_active() == 0)
    func edge(_ delta: Int64) -> Bool {
      let e = CGEvent(mouseEventSource: nil, mouseType: .mouseMoved,
                      mouseCursorPosition: CGPoint(x: 0, y: 500), mouseButton: .left)!
      e.flags = []
      e.setIntegerValueField(.mouseEventDeltaX, value: delta)
      return seam.consume(.mouseMoved, e)
    }
    precondition(edge(8) && hub_active() == -1)
    buttonHeld = true
    precondition(!edge(-8) && hub_active() == -1)
    buttonHeld = false
    precondition(edge(-8) && hub_active() == 0)
    hub_set("sticky", "1")
    for direction: Int64 in [8, -8] {
      let before = hub_active()
      let start = ProcessInfo.processInfo.systemUptime
      repeat {
        _ = edge(0)
        _ = edge(direction)
        if hub_active() != before { break }
        Thread.sleep(forTimeInterval: 0.01)
      } while ProcessInfo.processInfo.systemUptime - start < 1
      let elapsed = ProcessInfo.processInfo.systemUptime - start
      precondition(hub_active() != before && elapsed >= 0.5 && elapsed < 0.7, "direction=\(direction) time=\(elapsed) before=\(before) after=\(hub_active()) fault=\(seam.fault)")
      print("Sticky crossing", Int(elapsed*1000), "ms")
    }
    // One outward sample, then no mouseMoved events at the clamp.
    _ = edge(8)
    Thread.sleep(forTimeInterval: 0.52)
    seam.finishDwell(at: nil)
    precondition(hub_active() == -1)
    _ = edge(-8)
    Thread.sleep(forTimeInterval: 0.52)
    seam.finishDwell(at: CGPoint(x: 40, y: 500))
    precondition(hub_active() == -1)
    _ = edge(-8)
    Thread.sleep(forTimeInterval: 0.52)
    seam.finishDwell(at: CGPoint(x: 0, y: 500))
    precondition(hub_active() == 0)
    hub_set("sticky", "0")
    seam.stop()
    precondition(!edge(-8) && hub_active() == -1)
    precondition(hub_center(0, 3) == 1)
    // Stopping discards the hub callback even when the HID link survives.
    // Reattach the same endpoint on each start without restoring focus.
    for _ in 0..<3 {
      hub_start(0)
      precondition(hub_active() == -1 && hub_ready(0) == 0)
      hub_start(1)
      hub_ble("mock", 1) { _, bytes, count in
        reports.append(Array(UnsafeBufferPointer(start: bytes, count: Int(count))))
      }
      hub_tick()
      precondition(hub_count() == 1 && hub_ready(0) == 1 && hub_active() == -1)
    }
    let lease = InputLease(0)
    precondition(lease.check(0.3, renew: true))
    precondition(!lease.check(0.8, renew: false))
    precondition(!lease.check(0.81, renew: true))
    var pins = [CGPoint]()
    var failWarp = false
    let input = NativeInput(warp: { point in
      pins.append(point)
      return failWarp ? .failure : .success
    })
    func motion(_ dragged: Bool = false) -> Bool {
      let kind: CGEventType = dragged ? .leftMouseDragged : .mouseMoved
      let event = CGEvent(mouseEventSource: nil, mouseType: kind,
                          mouseCursorPosition: CGPoint(x: 200, y: 120), mouseButton: .left)!
      event.setIntegerValueField(.mouseEventDeltaX, value: 4)
      return input.consume(kind, event)
    }
    func key(_ code: UInt16, _ flags: CGEventFlags = []) -> Bool {
      let event = CGEvent(keyboardEventSource: nil, virtualKey: code, keyDown: true)!
      event.flags = flags
      return input.consume(.keyDown, event)
    }
    let chord: CGEventFlags = [.maskControl, .maskAlternate]
    precondition(!key(0))
    precondition(key(18, chord))
    // Opening the detail sheet stops just the input engine. The device
    // must stay connected, without retaining focus across a slow dialog.
    precondition(input.pauseForDetail())
    precondition(hub_active() == -1 && hub_running() == 1 && hub_ready(0) == 1)
    Thread.sleep(forTimeInterval: 0.55)
    precondition(input.poll() && input.fault.isEmpty && !input.active && !key(0))
    precondition(key(18, chord))
    let caps = CGEvent(keyboardEventSource: nil, virtualKey: 57, keyDown: true)!
    caps.flags = .maskAlphaShift
    let count = reports.count
    precondition(input.consume(.flagsChanged, caps) && input.consume(.flagsChanged, caps))
    precondition(reports.count == count + 2 && reports[count][3] == 57)
    precondition(reports.last == [1,0,0,0,0,0,0,0,0])
    caps.flags = []
    precondition(input.consume(.flagsChanged, caps) && reports.count == count + 4)
    precondition(key(40, chord) && reports.suffix(2).first?[3] == 57)
    precondition(reports.last == [1,0,0,0,0,0,0,0,0])
    precondition(key(48) && reports.last?[3] == 43)
    precondition(key(0) && reports.last?[3] == 4 && reports.last?[4] == 43)
    precondition(motion() && reports.last?[2] == 4)
    hub_button(1,1)
    precondition(motion(true) && pins.count == 2 && pins.first == pins.last)
    precondition(key(53, chord) && hub_active() == -1)
    precondition(reports.suffix(3).allSatisfy { $0.dropFirst().allSatisfy { $0 == 0 } })
    precondition(!key(0) && !key(18, chord) && !motion() && pins.count == 2)
    input.stop()
    precondition(key(18, chord))
    failWarp = true
    precondition(!motion() && hub_active() == -1 && !input.fault.isEmpty)
    failWarp = false
    input.stop()
    precondition(key(18, chord) && key(115, chord) && !key(0))
    precondition(key(18, chord) && key(53) && key(53) && !key(0))
    input.stop()
    precondition(key(18, chord))
    let event = CGEvent(source: nil)!
    precondition(!input.consume(.tapDisabledByTimeout, event) && hub_active() == -1)
    precondition(!key(0))
    precondition(!input.pauseForDetail() && !input.fault.isEmpty)
    input.stop()
    precondition(key(18, chord))
    hub_ble("mock", 0, nil)
    precondition(!key(0) && hub_active() == -1 && !input.fault.isEmpty)
    input.stop()
    input.restoringPad = { true }
    hub_ble("mock", 1) { _, _, _ in }
    hub_tick()
    precondition(key(18, chord))
    hub_ble("mock", 0, nil)
    precondition(!key(0) && hub_active() == -1 && input.fault.isEmpty)
    input.restoringPad = { false }
    hub_start(0)
    hub_set("mode", "Auto")
    hub_set("uhid", "0")
    hub_start(1)
    let routes = AutoRoutes.shared
    let addr = "02:00:00:00:00:01"
    func link(_ id: String, _ wired: Bool) -> AutoRoutes.Link {
      AutoRoutes.Link(serial: id, wired: wired, identity: "demo", address: addr, transport: id)
    }
    let cable = link("demo", true), network = link("demo._adb-tls-connect._tcp", false)
    let ip = link("local:1", false)
    routes.apply([network.serial: network, cable.serial: cable, ip.serial: ip])
    precondition(hub_count() == 1 && routes.match(addr)?.wired == true)
    routes.apply([network.serial: network, ip.serial: ip])
    precondition(hub_count() == 1 && routes.match(addr)?.serial == network.serial)
    precondition(hub_backup("demo", "paired") == 1)
    hub_ble("paired", 1) { _, _, _ in }
    for _ in 0..<20 { hub_tick(); usleep(5000) }
    precondition(hub_count() == 1 && hub_ready(0) == 1 && hub_center(0,2) == 1)
    precondition(hub_focus(0, 30, 40) == 1)
    routes.apply([cable.serial: cable])
    precondition(hub_count() == 1 && routes.match(addr)?.wired == true)
    hub_ble("paired", 0, nil)
    precondition(hub_active() == -1)
    routes.reset()
    print("PASS: native routing, key releases, emergency stop, home, lease, detach")
  }
}
