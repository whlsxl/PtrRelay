import AppKit
import CoreBluetooth
import CryptoKit
import IOBluetooth

final class Radio: NSObject, ObservableObject, CBPeripheralManagerDelegate, IOBluetoothL2CAPChannelDelegate {
  static let shared = Radio()
  @Published private(set) var display: PadScreen?
  @Published private(set) var details = ""
  @Published private(set) var canProbe = false
  private var probing = false
  private let proof = PadProof()

  // Only a short reversible mouse movement on the verified tablet. No tap.
  func probePointer() {
    guard canProbe, !probing else { return }
    probing = true
    let token = session
    for i in 0..<32 {
      DispatchQueue.main.asyncAfter(deadline: .now() + Double(i) * 0.08) {
        guard self.session == token else { return }
        if i == 31 { self.probing = false }
        guard self.canProbe, self.viaPad, self.proof.valid(self.remote?.addressString),
              self.ready, self.approved, hub_running() == 0 else { return }
        self.enqueue(.init(index: 1, bytes: Data([0, i % 8 < 4 ? 3 : 253, 0, 0])))
      }
    }
  }
  private var viaPad = false
  @Published private(set) var fingerprint: String?
  @Published private(set) var capsLED: Bool?
  @Published private var trusted: PadSession?
  private var retryUntil = 0.0, nextRetry = 0.0
  private var standbyUntil: TimeInterval?
  @Published private(set) var standbySeconds = 0

  // hub_start(0) detaches every device, including its HID send callback.
  // Only keep the already authenticated link, never a capture or input queue.
  func stopService(keepPad: Bool) {
    guard keepPad, hub_running() == 0, retryAllowed, !hid.suspended else {
      enable(false)
      return
    }
    registered = false
    session = UUID()
    probing = false
    scheduled = false
    nextKeyboard = 0
    nextMotion = 0
    queue = ReportQueue()
    standbyUntil = clock + 90
    for index in 0...2 {
      enqueue(.init(index: index, bytes: ReportQueue.neutral(index)))
    }
    update()
  }
  private func endStandby() {
    standbyUntil = nil
    if standbySeconds != 0 { standbySeconds = 0 }
  }
  @Published private(set) var recovering = false
  private var verifiedSession: PadSession? {
    guard !recovering, ready, approved, viaPad, pref("mode") == "Bluetooth",
          proof.valid(remote?.addressString) else { return nil }
    return proof.identity
  }
  var canAuthorizeRetry: Bool { verifiedSession != nil }
  var retryAllowed: Bool { trusted != nil && trusted == verifiedSession }
  func setRetryAllowed(_ allow: Bool) {
    guard let identity = verifiedSession else { return }
    trusted = allow ? identity : nil
  }
  var canRetryTest: Bool { canProbe && retryAllowed }
  func testRecovery() {
    guard !probing, canRetryTest, hub_running() == 0 else { return }
    proof.clear()
    update()
  }
  private func lost(_ reason: String) {
    guard standbyUntil == nil, let saved = trusted, active, pref("mode") == "Bluetooth" else { disconnect(reason); return }
    let end = retryUntil == 0 ? clock + 90 : retryUntil
    disconnect("蓝牙重连中 · 已归还本机")
    trusted = saved
    recovering = true
    retryUntil = end
    nextRetry = clock + 2
  }
  private func resumePad() {
    guard let trusted, clock < retryUntil,
          let device = paired.first(where: { $0.addressString == trusted.address }) else {
      disconnect("重连已结束，请重新验证")
      return
    }
    if viaPad { return }
    if let code = proof.code {
      guard proof.identity == trusted else {
        disconnect("设备或会话已变化，请重新核对指纹")
        return
      }
      fingerprint = code
      confirmPad(code, reconnect: true)
    } else if proof.address == nil && clock >= nextRetry {
      nextRetry = clock + 5
      proof.request(device, retry: true)
    }
  }
  func verifyPad(_ peer: IOBluetoothDevice) {
    guard available, remote == nil, pref("mode") == "Bluetooth" else { return }
    proof.request(peer)
  }
  func confirmPad(_ code: String, reconnect: Bool = false) {
    guard pref("mode") == "Bluetooth", code == fingerprint, code == proof.code,
          let peer = paired.first(where: { $0.addressString == proof.address }),
          remote == nil || remote?.addressString == proof.address else {
      status = "验证设备不匹配，请重新选择平板"
      return
    }
    proof.confirm(code)
    guard proof.valid(peer.addressString) else { return }
    fingerprint = nil
    trusted = reconnect ? proof.identity : nil
    viaPad = true
    if remote == nil { connect(peer) } else { approve() }
  }
  private var manager: CBPeripheralManager?
  private var record: IOBluetoothSDPServiceRecord?
  private var listeners = [IOBluetoothUserNotification]()
  private var control: IOBluetoothL2CAPChannel?
  private var interrupt: IOBluetoothL2CAPChannel?
  private var hid = HIDControl()
  private var queue = ReportQueue()
  private var writes = [UnsafeMutableRawPointer: (packet: NSData, time: TimeInterval)]()
  private var started: TimeInterval = 0
  private var remote: IOBluetoothDevice?
  private var approved = false
  private var registered = false
  private var opening = false
  private var lastKeyboard: TimeInterval = 0
  private var nextKeyboard: TimeInterval = 0
  private var nextMotion: TimeInterval = 0
  private var scheduled = false
  private var writeID = 0
  private var session = UUID()
  private var checking = false
  private var verifiedUntil: TimeInterval = 0
  private var key = ""
  private var clock: TimeInterval { ProcessInfo.processInfo.systemUptime }
  @Published private(set) var active = false
  @Published private(set) var status = "蓝牙已关闭"
  var available: Bool { record != nil }
  var pending: Bool { ready && !approved }
  var connected: Bool { remote != nil }
  var name: String { remote?.name ?? "蓝牙设备" }
  private var ready: Bool { control != nil && interrupt != nil && !opening }
  var paired: [IOBluetoothDevice] {
    guard available else { return [] }
    return (IOBluetoothDevice.pairedDevices() as? [IOBluetoothDevice] ?? []).filter {
      [1,2].contains(Int(($0.classOfDevice >> 8) & 31)) && $0.name != nil
    }
  }
  func pair() {
    guard available else { return }
    if let controller = IOBluetoothHostController.default() {
      // The OS expires this temporary keyboard + mouse class automatically.
      let deviceClass = (controller.classOfDevice() & 0xffe000) | 0x05c0
      let result = controller.setClassOfDevice(deviceClass, forTimeInterval: 90)
      status = result == 0 ? "90 秒内在对端选择这台 Mac，核对配对码" : "请在系统蓝牙设置中进行配对"
    }
    if let url = URL(string: "x-apple.systempreferences:com.apple.BluetoothSettings") {
      NSWorkspace.shared.open(url)
    }
  }
  func enable(_ on: Bool) {
    if !on {
      active = false
      teardown()
      status = "蓝牙已关闭"
      return
    }
    guard !active else { return }
    active = true
    status = "正在检查蓝牙权限…"
    if let manager { peripheralManagerDidUpdateState(manager) }
    else { manager = CBPeripheralManager(delegate: self, queue: .main) }
  }
  private func teardown() {
    for token in listeners { token.unregister() }
    listeners.removeAll()
    disconnect()
    _ = record?.remove()
    record = nil
  }
  func peripheralManagerDidUpdateState(_ peripheral: CBPeripheralManager) {
    guard active else { return }
    guard peripheral.state == .poweredOn else {
      teardown()
      status = peripheral.state == .unauthorized ? "请在隐私与安全性中允许蓝牙" : "请打开 Mac 蓝牙"
      return
    }
    guard record == nil else { return }
    var count: Int32 = 0
    let bytes = hub_descriptor(&count)!
    let descriptor = Data(bytes: bytes, count: Int(count))
    guard let service = IOBluetoothSDPServiceRecord.publishedServiceRecord(
      with: HIDService.attributes(descriptor)) else {
      status = "无法注册经典蓝牙 HID 服务，请关闭其他键鼠共享应用后重试"
      active = false
      return
    }
    record = service
    var psm: UInt16 = 0
    let extra = service.getAttributeDataElement(0x000d)?.getArrayValue()?.first as? IOBluetoothSDPDataElement
    let transport = extra?.getArrayValue()?.first as? IOBluetoothSDPDataElement
    let second = transport?.getArrayValue()?.last as? IOBluetoothSDPDataElement
    guard service.getL2CAPPSM(&psm) == 0, psm == 17, second?.getNumberValue()?.intValue == 19 else {
      enable(false)
      status = "蓝牙 HID 控制通道已被占用"
      return
    }
    for port: UInt16 in [17, 19] {
      guard let token = IOBluetoothL2CAPChannel.register(
        forChannelOpenNotifications: self, selector: #selector(incoming(_:channel:)),
        withPSM: port, direction: kIOBluetoothUserNotificationChannelDirectionIncoming) else {
        enable(false)
        status = "蓝牙 HID 通道监听失败"
        return
      }
      listeners.append(token)
    }
    status = "经典蓝牙 HID 已就绪 · 请在平板上配对这台 Mac"
  }

  func disconnect(_ reason: String = "已断开，等待蓝牙连接") {
    endStandby()
    trusted = nil
    recovering = false
    retryUntil = 0
    canProbe = false
    probing = false
    details = ""
    viaPad = false
    display = nil
    proof.clear()
    fingerprint = nil
    capsLED = nil
    session = UUID()
    nextKeyboard = 0
    nextMotion = 0
    scheduled = false
    checking = false
    verifiedUntil = 0
    let old = [control, interrupt]
    control = nil
    interrupt = nil
    if registered { registered = false; hub_ble(key, 0, nil) }
    for channel in old.compactMap({ $0 }) {
      _ = channel.setDelegate(nil)
      _ = channel.close()
    }
    approved = false
    opening = false
    writes.removeAll()
    remote = nil
    queue = ReportQueue()
    hid = HIDControl()
    status = reason
  }

  private func select(_ device: IOBluetoothDevice) {
    remote = device
    started = clock
    key = SHA256.hash(data: Data(device.addressString.utf8)).prefix(12)
      .map { String(format: "%02x", $0) }.joined()
    status = "正在连接 · " + name
  }
  func connect(_ device: IOBluetoothDevice, reconnect: Bool = false) {
    guard available, remote == nil, device.isPaired(), device.addressString != nil else { return }
    select(device)
    approved = true
    let token = session
    if reconnect && device.isConnected() {
      guard device.closeConnection() == 0 else { disconnect("请在系统中断开该设备后重试"); return }
      DispatchQueue.main.asyncAfter(deadline: .now() + 3) {
        if token == self.session { self.page(device) }
      }
    } else { page(device) }
  }
  private func page(_ device: IOBluetoothDevice) {
    let token = session
    // Paging may take seconds. Never block the input tap's main run loop.
    DispatchQueue.global().async {
      let result = device.isConnected() ? 0 : device.openConnection(nil, withPageTimeout: 0x2000, authenticationRequired: true)
      DispatchQueue.main.async {
        guard token == self.session else { return }
        guard result == 0 else { self.lost("无法建立蓝牙连接，请检查平板是否在附近"); return }
        if self.control == nil { self.open(17) }
      }
    }
  }
  private func open(_ port: UInt16) {
    guard let remote else { return }
    opening = true
    var channel: IOBluetoothL2CAPChannel?
    let result = remote.openL2CAPChannelAsync(&channel, withPSM: port, delegate: self)
    guard result == 0, let channel else { lost("连接失败，请检查配对与输入设备开关"); return }
    if port == 17 { control = channel } else { interrupt = channel }
  }
  func l2capChannelOpenComplete(_ channel: IOBluetoothL2CAPChannel!, status error: IOReturn) {
    guard channel != nil && (channel === control || channel === interrupt) else { return }
    guard error == 0 else { lost("对端拒绝 HID 连接，请从平板蓝牙设置重新连接"); return }
    if channel === control && interrupt == nil, let peer = remote {
      let token = session
      DispatchQueue.global().async {
        let result = peer.requestAuthentication()
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.18) {
          guard token == self.session, self.interrupt == nil else { return }
          guard result == 0 else { self.disconnect("蓝牙身份认证失败"); return }
          self.open(19)
        }
      }
      return
    }
    opening = false
    update()
  }
  @objc private func incoming(_ notification: IOBluetoothUserNotification, channel: IOBluetoothL2CAPChannel) {
    guard !recovering, !approved, active, listeners.contains(where: { $0 === notification }),
          let peer = channel.device, peer.addressString != nil, channel.isIncoming(),
          remote == nil || peer.addressString == remote?.addressString else { return }
    let isControl = channel.psm == 17
    guard (isControl ? control : interrupt) == nil else { return }
    if remote == nil { select(peer) }
    guard channel.setDelegate(self) == 0 else { disconnect("通道接管失败"); return }
    if isControl { control = channel } else { interrupt = channel }
    update()
  }

  func approve() {
    guard pending, remote?.isPaired() == true else { return }
    approved = true
    update()
  }
  private var secure: Bool {
    guard let remote else { return false }
    guard remote.isPaired(), remote.isConnected() else { return false }
    if pref("mode") == "Bluetooth" {
      if viaPad { return proof.valid(remote.addressString) }
      if proof.valid(remote.addressString) { viaPad = true; return true }
      return proof.address == nil && remote.getEncryptionMode() != 0
    }
    let automatic = pref("mode") == "Auto"
    let route = AutoRoutes.shared.match(remote.addressString ?? "")
    if automatic && remote.getEncryptionMode() != 0 { return true }
    if !automatic && pref("mode") != "BluetoothADB" { return remote.getEncryptionMode() != 0 }
    if automatic && route == nil { return false }
    guard approved else { return false }
    if checking || clock + 4 < verifiedUntil { return verifiedUntil > clock }
    guard let pad = remote.addressString,
          let controller = IOBluetoothHostController.default(),
          let mac = controller.addressAsString(), let localName = controller.nameAsString() else { return false }
    let token = session, adb = String(cString: hub_adb_path())
    checking = true
    if !registered { status = "正在通过 ADB 验证蓝牙加密…" }
    DispatchQueue.global().async {
      let valid = AndroidLink.check(adb: adb, route: automatic ? route?.serial : nil, pad: pad, mac: mac, name: localName)
      DispatchQueue.main.async {
        guard token == self.session else { return }
        self.checking = false
        if automatic && AutoRoutes.shared.match(pad)?.serial != route?.serial {
          self.update()
          return
        }
        guard valid, pref("mode") == (automatic ? "Auto" : "BluetoothADB") else {
          self.disconnect("未能验证加密，请检查已授权的 ADB 设备和蓝牙连接")
          return
        }
        self.verifiedUntil = self.clock + 7
        self.update()
      }
    }
    return verifiedUntil > clock
  }
  func update() {
    if active && record == nil && status == "正在检查蓝牙权限…", let manager,
       manager.state != .unknown && manager.state != .resetting {
      peripheralManagerDidUpdateState(manager)
    }
    if available && pref("mode") == "Bluetooth" {
      proof.tick()
      if recovering { resumePad() }
      if !recovering && remote == nil && !proof.message.isEmpty && status != proof.message { status = proof.message }
      let code = proof.confirmed ? nil : proof.code
      if fingerprint != code { fingerprint = code }
    } else if recovering { disconnect(); return } else if proof.address != nil {
      proof.clear()
      if fingerprint != nil { fingerprint = nil }
    }
    if let deadline = standbyUntil {
      guard clock < deadline, retryAllowed else {
        disconnect("蓝牙会话已结束，请重新验证 Pad")
        return
      }
      if hub_running() != 0 {
        endStandby()
      } else {
        let remaining = max(1, Int(ceil(deadline - clock)))
        if standbySeconds != remaining { standbySeconds = remaining }
      }
    }
    let current = proof.code != nil ? proof.screen : nil
    if current != display { display = current }
    let label = proof.info?.label ?? ""
    if details != label { details = label }
    let probe = ready && approved && viaPad && proof.valid(remote?.addressString) && hub_running() == 0
    if canProbe != probe { canProbe = probe }
    guard remote != nil else { return }
    if viaPad && !proof.valid(remote?.addressString) {
      lost("Pad 验证已中断，已停止发送")
      return
    }
    if writes.values.contains(where: { clock - $0.time > 1 }) {
      lost("蓝牙写入超时，已断开")
      return
    }
    guard ready else {
      if clock - started > 30 { lost("蓝牙通道连接超时") }
      return
    }
    guard approved else {
      if !status.hasPrefix("请确认") { status = "请确认接收键鼠的设备 · " + name }
      if clock - started > 60 { disconnect("等待确认超时") }
      return
    }
    guard secure else {
      if registered || clock - started > 60 { disconnect("蓝牙验证已失效，已停止发送") }
      else if pref("mode") == "Bluetooth" && status != "请在 Pad 连接此 Mac 并核对指纹" {
        status = "请在 Pad 连接此 Mac 并核对指纹"
      }
      return
    }
    if recovering { recovering = false; retryUntil = 0 }
    if hub_running() == 0 {
      let message = standbySeconds > 0 ? "已停止接管 · 保留蓝牙连接" : "已配对 · 请启动服务"
      if status != message { status = message }
      return
    }
    if !registered {
      if pref("mode") == "Auto" {
        guard let route = AutoRoutes.shared.match(remote?.addressString ?? ""),
              hub_backup(route.identity, key) == 1 else {
          if clock - started > 30 { disconnect("未找到蓝牙对应的 Android，请先连接 ADB") }
          return
        }
      }
      registered = true
      hub_ble(key, 1) { id, bytes, count in
        let radio = Radio.shared
        guard let id, let bytes, radio.registered, String(cString: id) == "BLE " + radio.key else { return }
        let index = Int(bytes[0]) - 1
        guard (0...2).contains(index), count == [9, 5, 3][index] else { return }
        radio.enqueue(.init(index: index, bytes: Data(bytes: bytes + 1, count: Int(count - 1))))
      }
      guard hub_bluetooth_name(key, name) == 1 else {
        disconnect("设备位置已满")
        return
      }
      enqueue(.init(index: 0, bytes: ReportQueue.neutral(0)))
      status = (pref("mode") == "Auto" ? "蓝牙备用已就绪 · " : "蓝牙已连接 · ") + name
    }
    if viaPad, proof.valid(remote?.addressString), let display { hub_bt_display(key, display.width, display.height, display.dpi) }
  }
  private func write(_ data: NSData, to channel: IOBluetoothL2CAPChannel) -> Bool {
    writeID = writeID == Int.max ? 1 : writeID + 1
    let tag = UnsafeMutableRawPointer(bitPattern: writeID)!
    writes[tag] = (data, clock)
    return channel.writeAsync(UnsafeMutableRawPointer(mutating: data.bytes), length: UInt16(data.length),
                              refcon: tag) == 0
  }
  private func enqueue(_ report: ReportQueue.Report) {
    guard ready, approved, !hid.suspended else { return }
    queue.append(report)
    pump()
  }
  private func pump() {
    if viaPad && !proof.valid(remote?.addressString) { return }
    // Keep a bounded window so mouse motion cannot delay key-up by one
    // controller acknowledgement per queued report.
    while let interrupt, writes.count < 5, let first = queue.pending.first {
      // Separate the first keyboard report from a motion burst. Sending
      // both back-to-back can lose the initial Shift transition on Android.
      let motion = first.index == 1 && first.bytes[0] == hid.inputs[1][0] &&
        first.bytes[3] == 0 && (first.bytes[1] != 0 || first.bytes[2] != 0)
      let caps = first.index == 0 && first.bytes.dropFirst(2).contains(57)
      if caps { nextMotion = max(nextMotion, lastKeyboard + 0.06) }
      let deadline = first.index == 0 ? max(nextKeyboard, nextMotion) : nextMotion
      if clock < deadline && ((motion && queue.pending.count == 1) || first.index == 0) {
        if !scheduled {
          scheduled = true
          let token = session
          DispatchQueue.main.asyncAfter(deadline: .now() + max(0, deadline - clock)) {
            guard token == self.session else { return }
            self.scheduled = false
            self.pump()
          }
        }
        return
      }
      if motion {
        nextMotion = clock + 0.008
        nextKeyboard = clock + 0.035
      }
      // A Caps Lock tap contains two immediately adjacent keyboard reports.
      // Give the receiver a distinct down interval before sending neutral.
      if first.index == 0 { lastKeyboard = clock }
      if caps {
        nextMotion = clock + 0.075
      }
      guard let next = queue.take() else { return }
      let packet = (Data([0xa1, UInt8(next.index + 1)]) + next.bytes) as NSData
      hid.inputs[next.index] = next.bytes
      if !write(packet, to: interrupt) {
        DispatchQueue.main.async { [weak self] in
          if self?.interrupt === interrupt { self?.lost("蓝牙发送失败") }
        }
        return
      }
    }
  }
  func l2capChannelWriteComplete(_ channel: IOBluetoothL2CAPChannel!, refcon: UnsafeMutableRawPointer?,
                                 status: IOReturn) {
    guard channel != nil, channel === interrupt || channel === control,
          let refcon, writes.removeValue(forKey: refcon) != nil else { return }
    guard status == 0 else { lost("蓝牙写入失败"); return }
    pump()
  }
  func l2capChannelClosed(_ channel: IOBluetoothL2CAPChannel!) {
    if channel != nil && (channel === control || channel === interrupt) { lost("蓝牙已断开") }
  }
  func l2capChannelData(_ channel: IOBluetoothL2CAPChannel!, data ptr: UnsafeMutableRawPointer!,
                        length: Int) {
    guard channel != nil, channel === control || channel === interrupt, let ptr,
          (1...64).contains(length) else { return }
    let data = Array(UnsafeRawBufferPointer(start: ptr, count: length))
    if channel === interrupt && data.first != 0xa2 { return }
    if let response = hid.receive(data), channel === control {
      if !write(Data(response) as NSData, to: channel) { disconnect("蓝牙协商失败"); return }
    }
    if (data.first == 0xa2 || data.first == 0x52) && data.count == 3 && data[1] == 1 {
      capsLED = hid.leds & 2 != 0
    }
    if hid.unplugged || hid.suspended { disconnect("远端已挂起或移除键鼠") }
  }
}
