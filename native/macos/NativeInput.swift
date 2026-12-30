import AppKit
import Carbon.HIToolbox

// The watchdog never touches the UI, devices or clipboard. Disabling the tap
// is the only operation it must be able to perform with a stalled main loop.
final class InputLease {
  private let lock = NSLock()
  private var last: TimeInterval
  private var failed = false
  init(_ now: TimeInterval) { last = now }
  func check(_ now: TimeInterval, renew: Bool) -> Bool {
    lock.lock()
    defer { lock.unlock() }
    if now - last > 0.45 { failed = true }
    if renew { last = now }
    return !failed
  }
}

struct EdgeDwell {
  private(set) var side: Int32 = -1
  private(set) var target: Int32 = -2
  private var start = 0.0
  func due(_ time: Double) -> Bool { side >= 0 && time - start >= 0.5 }
  mutating func allows(_ edge: Int32, target next: Int32, at time: Double) -> Bool {
    if side != edge || target != next {
      side = edge
      target = next
      start = time
    }
    return due(time)
  }
}

final class NativeInput {
  var restoringPad: () -> Bool = { false }
  private var dwell = EdgeDwell()
  private var tap: CFMachPort?
  private var source: CFRunLoopSource?
  private var watchdog: DispatchSourceTimer?
  private var lease: InputLease?
  // The session tap suppresses delivery to apps, but WindowServer may
  // already have moved the pointer. Never globally detach or hide it.
  private var anchor: CGPoint?
  private var physicalScreens: [CGRect] = []
  private let warp: (CGPoint) -> CGError
  private let buttonHeld: () -> Bool
  init(buttonHeld: @escaping () -> Bool = {
    CGEventSource.buttonState(.combinedSessionState, button: .left) ||
      CGEventSource.buttonState(.combinedSessionState, button: .right)
  }, warp: @escaping (CGPoint) -> CGError = CGWarpMouseCursorPosition) {
    self.buttonHeld = buttonHeld
    self.warp = warp
  }

  private var row: Int32 = -1
  private var x: Int32 = 0, y: Int32 = 0
  private var fractionX = 0.0, fractionY = 0.0
  private var buttons = 0
  private var armed = false
  private var locked = false
  private var lastCaps: Bool?
  private var repairingCaps = false
  private var lastEsc: TimeInterval = -10
  private var lastInput: TimeInterval = 0
  private var nextCheck: TimeInterval = 0
  private var clock: TimeInterval { ProcessInfo.processInfo.systemUptime }
  private(set) var fault = ""
  var active: Bool { tap != nil }
  var label: String {
    if !fault.isEmpty { return fault }
    guard active else { return "" }
    let target = row < 0 ? "这台 Mac" : String(cString: hub_name(row))
    return "控制中 · " + target + (locked ? " · 已锁定" : "")
  }

  func start() -> Bool {
    stop()
    fault = ""
    guard AXIsProcessTrusted() else { fault = "请授权辅助功能"; return false }
    // Model stops capture on a display change. Do not enumerate AppKit
    // screens inside the event tap for every motion against an edge.
    physicalScreens = NSScreen.screens.compactMap { screen in
      guard let id = screen.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber
        else { return nil }
      return CGDisplayBounds(id.uint32Value)
    }
    let types: [CGEventType] = [.mouseMoved, .leftMouseDragged, .rightMouseDragged,
      .otherMouseDragged, .leftMouseDown, .rightMouseDown, .otherMouseDown,
      .leftMouseUp, .rightMouseUp, .otherMouseUp, .scrollWheel, .keyDown, .keyUp,
      .flagsChanged]
    // NSEvent.systemDefined carries media keys (raw event type 14).
    let mask = types.reduce(CGEventMask(1) << 14) { $0 | (CGEventMask(1) << $1.rawValue) }
    guard let port = CGEvent.tapCreate(tap: .cgSessionEventTap, place: .headInsertEventTap,
      options: .defaultTap, eventsOfInterest: mask, callback: { _, type, event, ref in
        guard let ref else { return .passUnretained(event) }
        let engine = Unmanaged<NativeInput>.fromOpaque(ref).takeUnretainedValue()
        return engine.consume(type, event) ? nil : .passUnretained(event)
      }, userInfo: Unmanaged.passUnretained(self).toOpaque()) else {
      fault = "无法创建输入监听，请检查辅助功能权限"
      return false
    }
    guard let source = CFMachPortCreateRunLoopSource(nil, port, 0) else {
      CFMachPortInvalidate(port)
      fault = "无法创建输入事件源"
      return false
    }
    let guardrail = InputLease(clock)
    lease = guardrail
    tap = port
    self.source = source
    CFRunLoopAddSource(CFRunLoopGetMain(), source, .commonModes)
    CGEvent.tapEnable(tap: port, enable: true)
    let timer = DispatchSource.makeTimerSource(queue: .global(qos: .userInteractive))
    timer.schedule(deadline: .now() + .milliseconds(50), repeating: .milliseconds(50))
    timer.setEventHandler {
      if !guardrail.check(ProcessInfo.processInfo.systemUptime, renew: false) {
        CGEvent.tapEnable(tap: port, enable: false)
      }
    }
    watchdog = timer
    timer.resume()
    return true
  }

  private func home() {
    dwell = EdgeDwell()
    anchor = nil
    row = -1
    buttons = 0
    locked = false
    armed = false
    lastEsc = -10
    lastCaps = nil
    repairingCaps = false
    hub_release()
  }
  // Always disable capture before any operation that could block on a device.
  func stop(_ reason: String = "") {
    if let tap { CGEvent.tapEnable(tap: tap, enable: false) }
    watchdog?.cancel()
    watchdog = nil
    if let source { CFRunLoopRemoveSource(CFRunLoopGetMain(), source, .commonModes) }
    if let tap { CFMachPortInvalidate(tap) }
    source = nil
    tap = nil
    lease = nil
    fault = reason
    home()
  }
  private func trip(_ reason: String) {
    fault = reason + "，已归还本机，请手动重新启动"
    if let tap { CGEvent.tapEnable(tap: tap, enable: false) }
    home()
  }

  // Never service a pending edge crossing while entering a local dialog.
  func pauseForDetail() -> Bool {
    guard fault.isEmpty else { return false }
    if let lease, !lease.check(clock, renew: false) {
      trip("主循环超时")
      return false
    }
    stop()
    return true
  }

  func poll() -> Bool {
    guard let tap else { return true }
    let t = clock
    if !fault.isEmpty { return false }
    guard lease?.check(t, renew: true) == true else { trip("主循环超时"); return false }
    if row >= 0 && hub_active() != row && (pref("mode") == "Auto" || restoringPad()) {
      home()
      return true
    }
    if row >= 0 && (hub_active() != row || t - lastInput > 30) {
      trip("设备断开或长时间无输入")
      return false
    }
    if t >= nextCheck {
      nextCheck = t + 0.1
      guard CGEvent.tapIsEnabled(tap: tap), AXIsProcessTrusted(),
            row < 0 || (hub_layout_valid() != 0 && hub_rect(row).attached != 0 &&
                        !IsSecureEventInputEnabled()) else {
        trip("输入监听或布局不可用")
        return false
      }
    }
    if dwell.due(t) {
      guard CGEvent.tapIsEnabled(tap: tap), AXIsProcessTrusted() else {
        trip("输入监听不可用")
        return false
      }
      finishDwell(at: row < 0 ? CGEvent(source: nil)?.location : nil)
    }
    return fault.isEmpty
  }

  // WindowServer can stop delivering mouseMoved once the cursor is clamped.
  // Revalidate the seam on the existing input poll, without sleeping in the tap.
  func finishDwell(at point: CGPoint?) {
    guard dwell.due(clock) else { return }
    let side = dwell.side
    let offset: Int32
    defer { dwell = EdgeDwell() }
    guard !locked, buttons == 0, !buttonHeld(), !IsSecureEventInputEnabled(),
          pref("sticky") == "1" else { return }
    if row < 0 {
      let b = CGDisplayBounds(CGMainDisplayID())
      guard armed, let p = point, b.contains(p),
            (side == 0 && p.x < 1) || (side == 1 && p.x >= b.maxX - 1) ||
            (side == 2 && p.y < 1) || (side == 3 && p.y >= b.maxY - 1) else { return }
      offset = Int32(side < 2 ? p.y : p.x)
    } else {
      guard hub_active() == row else { return }
      offset = side < 2 ? y : x
    }
    _ = cross(side, offset)
  }

  private func enter(_ target: Int32, _ px: Int32, _ py: Int32) -> Bool {
    guard !IsSecureEventInputEnabled(), hub_focus(target, px, py) == 1 else {
      home()
      return false
    }
    if row < 0 {
      guard let point = CGEvent(source: nil)?.location else {
        trip("无法定位本机指针")
        return false
      }
      anchor = point
    }
    fractionX = 0; fractionY = 0
    dwell = EdgeDwell()
    row = target
    x = px
    y = py
    lastEsc = -10
    lastInput = clock
    return true
  }

  private func cross(_ side: Int32, _ offset: Int32) -> Bool {
    var px: Int32 = 0, py: Int32 = 0
    let target = hub_cross(side, offset, &px, &py)
    if target == -2 { dwell = EdgeDwell(); return false }
    if pref("sticky") == "1" && !dwell.allows(side, target: target, at: clock) { return false }
    if target >= 0 { return enter(target, px, py) }
    home()
    let bounds = CGDisplayBounds(CGMainDisplayID()).insetBy(dx: 6, dy: 6)
    let landing = CGPoint(x: min(bounds.maxX, max(bounds.minX, CGFloat(px))),
                          y: min(bounds.maxY, max(bounds.minY, CGFloat(py))))
    if warp(landing) != .success { trip("无法恢复本机指针") }
    else {
      // The six-point inset already separates this return from the seam.
      // Allow a deliberate reversal without requiring a 12-point detour.
      armed = true
    }
    return true
  }

  private func move(_ e: CGEvent) -> Bool {
    let dx = Int32(clamping: e.getIntegerValueField(.mouseEventDeltaX))
    let dy = Int32(clamping: e.getIntegerValueField(.mouseEventDeltaY))
    if row < 0 {
      var eligible = false
      defer { if !eligible { dwell = EdgeDwell() } }
      let p = e.location
      let b = CGDisplayBounds(CGMainDisplayID())
      if b.insetBy(dx: 12, dy: 12).contains(p) { armed = true; return false }
      guard armed, !locked, b.contains(p), e.type == .mouseMoved,
            e.flags.intersection([.maskCommand,.maskControl,.maskAlternate,.maskShift]).isEmpty else { return false }
      let side: Int32
      if p.x < 1 && dx < 0 { side = 0 }
      else if p.x >= b.maxX - 1 && dx > 0 { side = 1 }
      else if p.y < 1 && dy < 0 { side = 2 }
      else if p.y >= b.maxY - 1 && dy > 0 { side = 3 }
      else {
        // A diagonal push includes samples with no normal component.
        // Preserve an existing dwell without starting one on tangent motion.
        eligible = !buttonHeld() && ((dx == 0 &&
          ((dwell.side == 0 && p.x < 1) || (dwell.side == 1 && p.x >= b.maxX - 1))) ||
          (dy == 0 &&
          ((dwell.side == 2 && p.y < 1) || (dwell.side == 3 && p.y >= b.maxY - 1))))
        return false
      }
      guard !buttonHeld() else { return false }
      // A physical monitor across this edge has priority.
      var probe = p
      if side < 2 { probe.x += side == 0 ? -2 : 2 }
      else { probe.y += side == 2 ? -2 : 2 }
      if physicalScreens.contains(where: { $0.contains(probe) }) { return false }
      eligible = true
      return cross(side, Int32(side < 2 ? p.y : p.x))
    }
    // Pin only while processing a remote motion. No periodic warp, so
    // disabling the tap or exiting immediately restores local movement.
    guard let anchor, warp(anchor) == .success else {
      trip("无法固定本机指针")
      return false
    }
    let w = hub_width(row), h = hub_height(row)
    // Apply UHID speed before clipping so the logical and physical
    // cursors reach an edge together, even at fractional speeds.
    let speed = hub_uhid(row) == 1 ? hub_speed(row) : 1
    fractionX += Double(max(-4096, min(4096, dx))) * speed
    fractionY += Double(max(-4096, min(4096, dy))) * speed
    let nx = x + Int32(fractionX), ny = y + Int32(fractionY)
    fractionX -= Double(Int32(fractionX))
    fractionY -= Double(Int32(fractionY))
    x = max(0, min(w - 1, nx))
    y = max(0, min(h - 1, ny))
    let stillAtEdge = (dwell.side == 0 && x == 0 && dx <= 0) ||
      (dwell.side == 1 && x == w-1 && dx >= 0) ||
      (dwell.side == 2 && y == 0 && dy <= 0) ||
      (dwell.side == 3 && y == h-1 && dy >= 0)
    if locked || buttons != 0 || !stillAtEdge { dwell = EdgeDwell() }
    if !locked && buttons == 0 {
      if nx < 0 && cross(0, y) || nx >= w && cross(1, y) ||
         ny < 0 && cross(2, x) || ny >= h && cross(3, x) { return true }
    }
    hub_motion(x, y)
    // Relative HID may lag behind the logical boundary due to OS acceleration.
    if nx != x || ny != y { hub_overflow(nx - x, ny - y) }
    return true
  }
  // Physical ANSI positions; the receiver's own IME interprets the HID keys.
  private static let keys: [Int: Int32] = {
    var table: [Int: Int32] = [36:0xef0d,48:0xef09,49:32,51:0xef08,53:0xef1b,
      115:0xef50,116:0xef55,117:0xefff,119:0xef57,121:0xef56,
      123:0xef51,124:0xef53,125:0xef54,126:0xef52,76:0xef0d]
    for (i, c) in "asdfhgzxcv_bqweryt123465=97-80]ou[ip_lj'k;\\,/nm.__\u{60}".utf8.enumerated()
      where c != 95 { table[i] = Int32(c) }
    for (i, code) in [122,120,99,118,96,97,98,100,101,109,103,111].enumerated() {
      table[code] = 0xefbe + Int32(i)
    }
    for (i, code) in [82,83,84,85,86,87,88,89,91,92].enumerated() {
      table[code] = 48 + Int32(i)
    }
    return table
  }()

  func consume(_ type: CGEventType, _ e: CGEvent) -> Bool {
    if type == .tapDisabledByTimeout || type == .tapDisabledByUserInput {
      trip("系统已停用输入监听")
      return false
    }
    guard fault.isEmpty else { return false }
    let t = clock
    if let lease, !lease.check(t, renew: false) {
      trip("主循环超时")
      return false
    }
    if type != .mouseMoved { dwell = EdgeDwell() }
    if type.rawValue == 14 {
      guard row >= 0, hub_active() == row, let media = NSEvent(cgEvent: e),
            media.subtype.rawValue == 8 else { return false }
      let key: Int32
      switch media.data1 >> 16 {
      case 0: key = 57519
      case 1: key = 57518
      case 16: key = 57523
      default: return false
      }
      hub_key(key, 0, 0, ((media.data1 >> 8) & 255) == 10 ? 1 : 0)
      return true
    }
    let code = Int(e.getIntegerValueField(.keyboardEventKeycode))
    let down = type == .keyDown
    let repeating = e.getIntegerValueField(.keyboardEventAutorepeat) != 0
    let chord = e.flags.contains([.maskControl, .maskAlternate])
    if down && chord && code == 53 {
      trip("紧急停止")
      return true
    }
    if down && chord && code == 115 {
      home()
      return true
    }
    if row >= 0 && hub_active() != row && (pref("mode") == "Auto" || restoringPad()) {
      home()
      return false
    }
    if row >= 0 && (hub_active() != row || IsSecureEventInputEnabled()) {
      trip("输入目标不可用")
      return false
    }
    if row >= 0 && code == 40 && (down || type == .keyUp) {
      if down && chord && !repeating && buttons == 0 &&
          e.flags.intersection([.maskCommand, .maskShift]).isEmpty {
        repairingCaps = true
        hub_caps(1)
        lastInput = t
        return true
      }
      if repairingCaps {
        if !down { repairingCaps = false }
        return true
      }
    }
    if down && !repeating {
      if row >= 0 && code == 53 && t - lastEsc < 0.45 {
        trip("双击 Esc 停止")
        return true
      }
      lastEsc = code == 53 ? t : -10
      if chord && (18...21).contains(code) && buttons == 0 {
        for i in 0..<hub_count() where hub_edge(i) == code - 18 && hub_ready(i) != 0 {
          let side = hub_side(i)
          let w = hub_width(i), h = hub_height(i)
          return enter(i, side == 0 ? w-1 : side == 1 ? 0 : w/2,
                       side == 2 ? h-1 : side == 3 ? 0 : h/2)
        }
      }
      if let c = Self.keys[code], c > 0, c < 128,
         !e.flags.intersection([.maskCommand,.maskControl,.maskAlternate]).isEmpty {
        let combo = (e.flags.contains(.maskControl) ? "control+" : "") +
          (e.flags.contains(.maskAlternate) ? "alt+" : "") +
          (e.flags.contains(.maskShift) ? "shift+" : "") +
          (e.flags.contains(.maskCommand) ? "command+" : "") + String(UnicodeScalar(UInt8(c)))
        if combo.contains("+") && combo == pref("lock").lowercased() {
          locked.toggle()
          return true
        }
      }
    }
    if row >= 0 { lastInput = t }
    if type == .mouseMoved || type == .leftMouseDragged || type == .rightMouseDragged ||
       type == .otherMouseDragged { return move(e) }
    guard row >= 0 else { return false }
    switch type {
    case .leftMouseDown, .rightMouseDown, .otherMouseDown,
         .leftMouseUp, .rightMouseUp, .otherMouseUp:
      let n = e.getIntegerValueField(.mouseEventButtonNumber)
      guard (0...2).contains(n) else { return true }
      let pressed = type == .leftMouseDown || type == .rightMouseDown || type == .otherMouseDown
      if pressed { buttons |= 1 << n } else { buttons &= ~(1 << n) }
      hub_button(n == 0 ? 1 : n == 1 ? 3 : 2, pressed ? 1 : 0)
    case .scrollWheel:
      let wheel = e.getIntegerValueField(.scrollWheelEventDeltaAxis1)
      if wheel != 0 { hub_scroll(wheel > 0 ? -1 : 1) }
    case .keyDown, .keyUp, .flagsChanged:
      if code == 57 {
        let on = e.flags.contains(.maskAlphaShift)
        if type == .flagsChanged && lastCaps != on {
          lastCaps = on
          hub_caps(0)
        }
        return true
      }
      var mods: Int32 = 0
      if e.flags.contains(.maskShift) { mods |= 1 }
      if e.flags.contains(.maskControl) { mods |= 2 }
      if e.flags.contains(.maskAlternate) { mods |= 4 }
      if e.flags.contains(.maskCommand) { mods |= 16 }
      hub_key(Self.keys[code] ?? 0, mods, Int32(code + 1), down ? (repeating ? 2 : 1) : 0)
    default: return false
    }
    return true
  }
}
