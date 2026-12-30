import AppKit
import IOBluetooth
import SwiftUI


private var pasteBuffer: UnsafeMutablePointer<CChar>?
private func readPasteboard() -> UnsafePointer<CChar>? {
  free(pasteBuffer)
  pasteBuffer = strdup(NSPasteboard.general.string(forType: .string) ?? "")
  return UnsafePointer(pasteBuffer)
}

func pref(_ key: String) -> String { String(cString: hub_get(key)) }
struct Device: Identifiable, Equatable {
  let id: String, name: String, row: Int32, edge: Int32, state: String, enabled: Bool, ready: Bool, online: Bool
  let channel: String
  let syncing: Bool, uhid: Bool
  let side: Int32, x: CGFloat, y: CGFloat, width: CGFloat, height: CGFloat
  init(_ i: Int32) {
    side = hub_side(i)
    let screen = hub_rect(i)
    x = CGFloat(screen.x)
    y = CGFloat(screen.y)
    width = CGFloat(screen.width)
    height = CGFloat(screen.height)
    id = String(cString: hub_id(i))
    name = String(cString: hub_name(i))
    row = i
    edge = hub_edge(i)
    uhid = hub_uhid(i) == 1
    channel = String(cString: hub_channel(i))
    syncing = hub_sync_row() == i
    state = String(cString: hub_status(i))
      + (hub_aligned(i) == 1 ? " · 入屏已校准" : "")
      + (syncing ? " · 剪贴板同步中" : "")
      + (hub_literal_enabled(i) == 1 ? " · 英文直输" : "")
    enabled = hub_enabled(i) != 0
    online = hub_online(i) != 0
    ready = hub_ready(i) != 0
  }
}
final class Model: ObservableObject {
  @Published var devices: [Device] = []
  func syncBinding(_ device: Device) -> Binding<Bool> {
    Binding(get: {
      self.devices.contains { $0.id == device.id && $0.syncing }
    }, set: { on in
      guard String(cString: hub_id(device.row)) == device.id,
        !on || hub_ready(device.row) != 0,
        ClipboardRelay.shared.enable(device.row, on) else { return }
      self.devices = (0..<hub_count()).map(Device.init)
    })
  }
  @Published var layoutValid = true
  @Published var primary = CGSize(width: 1440, height: 900)
  func updateScreen() {
    if input.active || inputPaused { stop("显示器配置改变，已停止接管") }
    guard let frame = NSScreen.screens.first?.frame else { return }
    primary = frame.size
    hub_display(Int32(frame.width), Int32(frame.height))
  }
  @Published var live = false
  @Published var routeStatus = ""
  @Published var engineStatus = ""
  private let input = NativeInput()
  @Published private(set) var inputPaused = false

  // SwiftUI may spend longer than the input lease presenting a sheet.
  // Remove the tap before presentation, keeping the transport alive.
  func prepareForDetail() {
    guard input.active else { return }
    guard input.pauseForDetail() else { stop(input.fault); return }
    showRemote(false)
    inputPaused = true
    engineStatus = "跨屏已暂停，键鼠留在本机。关闭详情后可点「恢复跨屏」。"
  }

  func resumeInput() {
    guard inputPaused, live, hub_running() != 0, pref("host").isEmpty else { return }
    if let trialEnd, trialEnd <= ProcessInfo.processInfo.systemUptime {
      stop("限时测试结束，键鼠已归还本机")
      return
    }
    guard input.start() else { stop(input.fault); return }
    inputPaused = false
    engineStatus = input.label
  }
  private var indicator: NSStatusItem?
  private func showRemote(_ remote: Bool) {
    if remote && indicator == nil {
      let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
      item.button?.title = "跨屏中 · ⌃⌥ Esc 停止"
      indicator = item
    } else if !remote, let item = indicator {
      NSStatusBar.system.removeStatusItem(item)
      indicator = nil
    }
  }
  @Published private(set) var secondsLeft = 0
  private var trialEnd: Double?
  private var crossed = false
  private let originalADB = ProcessInfo.processInfo.environment["ADB_SERVER_SOCKET"]
  func configureADB() {
    if let port = UInt16(pref("adbServerPort")), port > 0 {
      setenv("ADB_SERVER_SOCKET", "tcp:localhost:" + String(port), 1)
    } else if let originalADB { setenv("ADB_SERVER_SOCKET", originalADB, 1) }
    else { unsetenv("ADB_SERVER_SOCKET") }
  }
  func start(trial: Bool = false) {
    guard !live, hub_running() == 0 else { return }
    if trial && !pref("host").isEmpty { return }
    if pref("host").isEmpty && !input.start() {
      engineStatus = input.fault
      return
    }
    engineStatus = input.label
    hub_start(1)
    if trial && hub_running() != 0 {
      trialEnd = ProcessInfo.processInfo.systemUptime + 20
      secondsLeft = 20
    }
    if ["Bluetooth", "BluetoothADB"].contains(pref("mode")) && hub_running() != 0 { Radio.shared.enable(true) }
  }
  func stop(_ reason: String = "", keepPad: Bool = false) {
    let preserve = keepPad && reason.isEmpty && trialEnd == nil && input.fault.isEmpty &&
      (input.active || inputPaused) && hub_running() != 0
    inputPaused = false
    AutoRoutes.shared.reset()
    input.stop(reason)
    trialEnd = nil
    crossed = false
    secondsLeft = 0
    showRemote(false)
    hub_start(0)
    Radio.shared.stopService(keepPad: preserve)
    engineStatus = reason
    live = false
  }
  @Published var log = ""
  private var timer: Timer?
  private var nextRefresh: TimeInterval = 0
  private var inputActivity: NSObjectProtocol?
  init() {
    let dir = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
      .appendingPathComponent("PtrRelay")
    hub_init(Bundle.main.resourcePath!, dir.path)
    input.restoringPad = { Radio.shared.recovering }
    configureADB()
    if pref("mode") == "UHID" && pref("autoMigrated") != "1" && pref("host").isEmpty &&
        ProcessInfo.processInfo.environment["PTRRELAY_SERIAL"] == nil {
      hub_set("mode", "Auto")
      hub_set("autoMigrated", "1")
    }
    updateScreen()
    NotificationCenter.default.addObserver(
      forName: NSApplication.didChangeScreenParametersNotification, object: nil, queue: .main
    ) { [weak self] _ in self?.updateScreen() }
    let workspace = NSWorkspace.shared.notificationCenter
    for event in [NSWorkspace.willSleepNotification, NSWorkspace.screensDidSleepNotification,
                  NSWorkspace.sessionDidResignActiveNotification] {
      workspace.addObserver(forName: event, object: nil, queue: .main) { [weak self] _ in
        if self?.input.active == true || self?.inputPaused == true { self?.stop("系统休眠或切换用户，已停止接管") }
        else { Radio.shared.enable(false) }
      }
    }
    if !CommandLine.arguments.contains("--stopped") &&
        (CommandLine.arguments.contains("--start") || pref("autostart") == "1") {
      DispatchQueue.main.async { [weak self] in self?.start() }
    }
    hub_clipboard(readPasteboard)
    hub_clip_receive { ClipboardRelay.shared.receive($0) }
    scheduleInput(active: false)
    NotificationCenter.default.addObserver(
      forName: NSApplication.willTerminateNotification, object: nil, queue: .main
    ) { [weak self] _ in
      self?.input.stop()
      hub_shutdown()
      Radio.shared.enable(false)
    }
  }
  private func scheduleInput(active: Bool) {
    timer?.invalidate()
    let poll = Timer(timeInterval: active ? 0.002 : 0.008, repeats: true) { [weak self] _ in
      self?.tick()
    }
    timer = poll
    RunLoop.main.add(poll, forMode: .common)
  }
  func tick() {
    if !input.poll() { stop(input.fault); return }
    hub_tick()
    if (input.active || inputPaused) && hub_running() == 0 { stop(); return }
    let time = ProcessInfo.processInfo.systemUptime
    if let end = trialEnd {
      let remote = hub_active() >= 0
      if remote && !crossed {
        crossed = true
        trialEnd = min(end, time + 4)
      }
      let remaining = Int(ceil((trialEnd ?? end) - time))
      if remaining <= 0 || (crossed && !remote) {
        stop("限时测试结束，键鼠已归还本机")
        return
      }
      if secondsLeft != remaining { secondsLeft = remaining }
    }
    guard time >= nextRefresh else { return }
    nextRefresh = time + 0.16
    showRemote(input.active && hub_active() >= 0)
    if input.active && engineStatus != input.label { engineStatus = input.label }
    ClipboardRelay.shared.poll()
    let rows = (0..<hub_count()).map(Device.init)
    if layoutValid != (hub_layout_valid() != 0) { layoutValid.toggle() }
    if rows != devices { devices = rows }
    if live != (hub_running() != 0) { live.toggle() }
    if live && rows.contains(where: { $0.ready }) {
      if inputActivity == nil {
        scheduleInput(active: true)
        inputActivity = ProcessInfo.processInfo.beginActivity(
          options: [.userInitiatedAllowingIdleSystemSleep, .latencyCritical], reason: "PtrRelay 键鼠转发")
      }
    } else if let token = inputActivity {
      ProcessInfo.processInfo.endActivity(token)
      inputActivity = nil
      scheduleInput(active: false)
    }
    let current = String(cString: hub_log())
    if log != current { log = current }
    AutoRoutes.shared.tick()
    if routeStatus != AutoRoutes.shared.message { routeStatus = AutoRoutes.shared.message }
    Radio.shared.update()
  }
}
struct Detail: View {
  @ObservedObject var model: Model
  let device: Device
  @State private var width = ""
  @State private var height = ""
  @State private var hostMM = ""
  @State private var deviceMM = ""
  @State private var text = ""
  @State private var feedback = ""
  @State private var literal = false
  @State private var speed = 1.0
  @Environment(\.dismiss) var dismiss
  func valid() -> Bool { String(cString: hub_id(device.row)) == device.id }
  var body: some View {
    VStack(alignment: .leading, spacing: 16) {
      Text(device.name).font(.title2.bold())
      if model.inputPaused {
        Text("键鼠已归还 Mac。关闭详情后，点「恢复跨屏」继续。").font(.caption)
      }
      HStack {
        Text("逻辑尺寸")
        TextField("宽", text: $width)
        Text("×")
        TextField("高", text: $height)
      }
      HStack {
        Text("速度 \(speed,specifier:"%.2f")×")
        Slider(value: $speed, in: 0.25...3, step: 0.25)
      }
      HStack {
        Text("可视区长边 (mm)")
        Text("主屏")
        TextField("0", text: $hostMM)
        Text("设备")
        TextField("0", text: $deviceMM)
      }
      Text("量取屏幕长边，不含边框。0 使用逻辑尺寸，主屏参数全局生效。")
        .font(.caption).foregroundStyle(.secondary)
      if device.uhid {
        Toggle("双向同步纯文本剪贴板", isOn: model.syncBinding(device))
          .disabled(!model.devices.contains { $0.id == device.id && $0.ready && $0.row == device.row })
        Text("仅同步开启后新复制的文本。断线后需重新开启。Android 13 及以上支持 ⌘A 和 ⌘C。")
          .font(.caption).foregroundStyle(.secondary)
        Toggle("英文直输 · 避免平板中文输入法改写字母", isOn: Binding(get: { literal }, set: { on in
          if valid() && hub_literal(device.row, on ? 1 : 0) == 1 { literal = on }
          else { feedback = "请先连接 Android 设备" }
        }))
        Text("直输和发送会覆盖平板剪贴板，请勿用于密码。")
          .font(.caption).foregroundStyle(.secondary)
        Text("在 Mac 上用中文输入法完成选词，再发送到 Android")
        TextEditor(text: $text).frame(height: 100).border(Color.secondary.opacity(0.3))
        HStack {
          Text("\(text.utf8.count) / 65536 字节")
          Spacer()
          Button("发送文字") {
            feedback = valid() && hub_send(device.row, text) != 0 ? "已提交，结果见设备状态" : "发送失败，请检查连接"
          }.disabled(text.isEmpty || text.utf8.count > 65536)
        }
      } else {
        Text("硬件键盘模式只支持可映射字符。中文请使用 Android UHID。")
      }
      Text(feedback).foregroundColor(.secondary)
      HStack {
        Button("关闭") { dismiss() }
        Spacer()
        Button("应用") {
          if valid(), let w = Int32(width), let h = Int32(height),
            let host = Int32(hostMM), let client = Int32(deviceMM),
            (1...32767).contains(w), (1...32767).contains(h),
            hub_calibrate(device.row, host, client) == 1,
            hub_adjust(device.row, w, h, speed) == 1
          {
            dismiss()
          } else {
            feedback = "逻辑尺寸 1–32767，校准填两项 20–5000 mm 或均填 0"
          }
        }.keyboardShortcut(.defaultAction)
      }
    }.padding(24).frame(width: 460).onAppear {
      literal = hub_literal_enabled(device.row) == 1
      width = String(hub_width(device.row))
      height = String(hub_height(device.row))
      speed = hub_speed(device.row)
      hostMM = String(hub_mm(-1))
      deviceMM = String(hub_mm(device.row))
    }
  }
}
struct Arrangement: View {
  let canvasHeight: CGFloat
  @ObservedObject var model: Model
  @State private var snapshot: [Device]?
  @GestureState(resetTransaction: Transaction(animation: .easeOut(duration: 0.18))) private var pan = CGSize.zero
  @State private var dragging = ""
  @State private var delta = CGSize.zero
  @State private var message = ""

  private func rect(_ d: Device) -> CGRect {
    CGRect(x: d.x, y: d.y, width: d.width, height: d.height)
  }

  private func drop(_ d: Device, _ point: CGPoint) {
    defer { dragging = ""; delta = .zero; snapshot = nil }
    guard String(cString: hub_id(d.row)) == d.id else { return }
    guard hypot(delta.width, delta.height) >= 3 else { return }
    if hub_drop(d.row, point.x, point.y) == 1 {
      // Publish the snapped geometry before discarding the drag preview.
      model.devices = (0..<hub_count()).map(Device.init)
      message = "排列已保存。"
    } else {
      message = "位置重叠或接缝太短，请换个位置。"
    }
  }

  var body: some View {
    let screen = model.primary
    let devices = snapshot ?? model.devices.filter { $0.online && $0.enabled }
    let extent = devices.reduce(CGRect(origin: .zero, size: screen)) { $0.union(rect($1)) }
    VStack(alignment: .leading, spacing: 10) {
      HStack {
        Text("拖动本机平移全图，拖动其他屏幕调整排列。松手自动适配。").foregroundStyle(.secondary)
        Spacer()
        Button("还原排列") { hub_reset_layout(); message = "" }
      }
      if !model.layoutValid {
        Text("屏幕尺寸或位置冲突，边缘切换已暂停。请还原排列或调整逻辑尺寸。").foregroundColor(.orange)
      }
      GeometryReader { proxy in
        let fit = ScreenFit(bounds: extent, canvas: proxy.size)
        let k = fit.scale
        let ox = fit.origin.x + pan.width
        let oy = fit.origin.y + pan.height
        ZStack(alignment: .topLeading) {
          RoundedRectangle(cornerRadius: 14).fill(Color.secondary.opacity(0.08))
          VStack(spacing: 5) {
            Text("这台 Mac").bold()
            Text("\(Int(screen.width)) × \(Int(screen.height))").font(.caption)
          }.foregroundStyle(.white)
            .frame(width: screen.width * k, height: screen.height * k)
            .background(Color.accentColor, in: RoundedRectangle(cornerRadius: 8))
            .clipped()
            .contentShape(Rectangle())
            .gesture(DragGesture(minimumDistance: 3, coordinateSpace: .named("screens"))
              .updating($pan) { value, state, _ in state = value.translation })
            .position(x: ox + screen.width*k/2, y: oy + screen.height*k/2)
          ForEach(devices) { d in
            let r = rect(d)
            VStack(spacing: 4) {
              if !d.channel.isEmpty { Text(d.channel).font(.caption2) }
              Text(d.name).font(.headline).lineLimit(1).minimumScaleFactor(0.65)
              Text("#\(d.edge + 1) · \(Int(d.width)) × \(Int(d.height))").font(.caption).lineLimit(1)
            }.padding(.horizontal, 5).foregroundStyle(.white)
              .frame(width: d.width*k, height: d.height*k)
              .background(Color.indigo, in: RoundedRectangle(cornerRadius: 6))
              .clipped()
              .contentShape(Rectangle())
              .help("\(d.id) · \(Int(d.width)) × \(Int(d.height))")
              .gesture(DragGesture(coordinateSpace: .named("screens"))
                .onChanged { v in
                  if snapshot == nil { snapshot = devices }
                  dragging = d.id
                  delta = v.translation
                }
                .onEnded { v in
                  drop(d, CGPoint(x: r.midX + v.translation.width/k, y: r.midY + v.translation.height/k))
                })
              .position(x: ox + r.midX*k, y: oy + r.midY*k)
              .offset(dragging == d.id ? delta : .zero)
              .zIndex(dragging == d.id ? 2 : 1)
          }
        }.clipped().coordinateSpace(name: "screens")
          .animation(.easeOut(duration: 0.16), value: extent)
      }.frame(height: canvasHeight)
      Text(message.isEmpty ? "按逻辑尺寸排列 · 相对鼠标模式下落点为近似值" : message)
        .font(.caption).foregroundStyle(.secondary)
    }
  }
}

struct Dashboard: View {
  @ObservedObject var model: Model
  @State private var selection: Int? = 0
  @State private var detail: Device?
  @State private var mode = pref("mode")
  @AppStorage("discoveryName") private var discoveryName = ""
  @StateObject private var setup = SetupHost()
  @ObservedObject private var radio = Radio.shared
  @State private var host = pref("host")
  @State private var adbServerPort = pref("adbServerPort")
  @State private var port = pref("port")
  @State private var name = pref("name")
  @State private var uhid = pref("uhid")
  @State private var lock = pref("lock")
  @State private var status = ""
  let labels = ["左", "右", "上", "下"]
  var body: some View {
    NavigationView {
      List(selection: $selection) {
        Label("设备布局", systemImage: "display.2").tag(0)
        Label("连接设置", systemImage: "slider.horizontal.3").tag(1)
        Label("诊断日志", systemImage: "list.bullet.rectangle").tag(2)
      }.frame(minWidth: 165)
      GeometryReader { panel in
        ScrollView {
          VStack(alignment: .leading, spacing: 18) {
            HStack {
              Text(["设备布局", "连接设置", "诊断日志"][selection ?? 0]).font(.title.bold())
              Spacer()
              if model.secondsLeft > 0 {
                Text("限时测试 · \(model.secondsLeft) 秒").monospacedDigit()
              } else if !model.live && pref("host").isEmpty {
                Button("限时测试 20 秒") { model.start(trial: true) }
                  .help("进入远端最多 4 秒，回到本机立即结束。Control + Option + Esc 紧急停止。")
              }
              if model.inputPaused {
                Button("恢复跨屏") { model.resumeInput() }
                  .disabled(detail != nil || !model.devices.contains { $0.ready })
              }
              Button("刷新") { hub_refresh() }
              Button(model.live ? "停止服务" : "启动服务") {
                if model.live {
                  model.stop(keepPad: true)
                } else if !AXIsProcessTrusted() && pref("host").isEmpty {
                  _ = AXIsProcessTrustedWithOptions(
                    [kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String: true] as CFDictionary)
                  status = "请在系统设置中允许控制设备。若列表缺少 PtrRelay，点击「在访达中显示」添加当前应用。"
                } else {
                  status = ""
                  model.start()
                }
              }.buttonStyle(.borderedProminent)
            }
            if radio.standbySeconds > 0 {
              HStack {
                Text("键鼠已归还 Mac · 还可直接启动 \(radio.standbySeconds) 秒").monospacedDigit()
                Button("断开蓝牙") { radio.disconnect() }
              }
            }
            if !status.isEmpty { Text(status) }
            if !model.routeStatus.isEmpty { Text(model.routeStatus) }
            if !model.engineStatus.isEmpty {
              Text(model.engineStatus).font(.headline).foregroundColor(model.live ? .teal : .orange)
            }
            if selection == 1 {
              settings
            } else if selection == 2 {
              HStack {
                Button("复制日志") {
                  NSPasteboard.general.clearContents()
                  NSPasteboard.general.setString(model.log, forType: .string)
                }
                Button("清空") { hub_clear() }
              }
              Text(model.log).font(.body.monospaced()).textSelection(.enabled)
            } else {
              Text(model.log.components(separatedBy: "\n").first ?? "").foregroundStyle(.secondary)
              if !model.devices.contains(where: { $0.ready }) {
                HStack {
                  VStack(alignment: .leading, spacing: 3) {
                    if let screen = setup.preview {
                      Text("最近同步的 Pad · " + screen.label + " · 键鼠未连接").bold()
                    }
                    Text(pref("mode") == "Bluetooth"
                      ? "仅蓝牙模式正在等待 HID 连接。使用 USB 或无线调试时，请在连接设置中选自动并保存。"
                      : "同步尺寸后仍需连接键鼠。自动模式需要主机已获 USB 或无线调试授权。")
                      .font(.caption)
                  }
                  Spacer()
                  if setup.preview != nil { Button("清除预览") { setup.forget() } }
                  Button("连接设置") { selection = 1 }
                }
              }
              if host.isEmpty {
                Arrangement(canvasHeight: max(300, panel.size.height - 310), model: model)
                Text("⌃⌥ Esc 紧急停止 · ⌃⌥ Home 返回本机 · ⌃⌥ 1–4 切换设备 · ⌃⌥ K 切换远端大写锁定").font(.callout)
              }
              ForEach(model.devices) { device in
                Divider()
                HStack {
                  VStack(alignment: .leading) {
                    Text(device.name).lineLimit(1)
                    Text(device.state).foregroundStyle(.secondary)
                  }
                  Spacer()
                  if host.isEmpty {
                    Menu("#\(device.edge + 1) · \(labels[Int(device.side)])侧") {
                      ForEach(0..<4, id: \.self) { side in
                        Button(labels[side] + "侧居中") {
                          guard String(cString: hub_id(device.row)) == device.id else { return }
                          status = hub_center(device.row, Int32(side)) == 1 ? "" : "位置冲突，请换个位置。"
                        }
                      }
                    }.frame(width: 102).disabled(!device.online || !device.enabled)
                  }
                  if device.uhid {
                    Toggle("双向剪贴板", isOn: model.syncBinding(device))
                      .toggleStyle(.switch).disabled(!device.ready)
                      .help("仅同步开启后复制的纯文本，断线后自动关闭。不要复制密码。")
                  }
                  Button("详情") {
                    model.prepareForDetail()
                    detail = device
                  }
                  if !device.ready && device.enabled { Button("重试") { hub_enable(device.row, 1) } }
                  Toggle(
                    "启用",
                    isOn: Binding(
                      get: { device.enabled }, set: { hub_enable(device.row, $0 ? 1 : 0) })
                  ).toggleStyle(.switch)
                }
              }
            }
          }.padding(28)
        }
      }
    }
    .frame(minWidth: 850, minHeight: 610).tint(.teal).sheet(item: $detail) { Detail(model: model, device: $0) }
  }
  @State private var autoStart = pref("autostart") == "1"
  @State private var detect = pref("autoUSB") == "1"
  @State private var sticky = pref("sticky") == "1"
  @State private var invert = pref("invert") == "1"
  var settings: some View {
    VStack(alignment: .leading, spacing: 14) {
      GroupBox {
        VStack(alignment: .leading, spacing: 8) {
          HStack {
            Text("局域网主机名")
            TextField(SetupHost.systemName, text: $discoveryName)
            Button("使用系统名称") { discoveryName = "" }
          }.disabled(setup.running)
          HStack {
            Button(setup.running ? "停止发布" : "同步 Pad 信息") {
              if setup.running { setup.stop() } else { setup.start(name: discoveryName) }
            }
            Text(setup.message).monospacedDigit()
          }
          Text("在 Pad 选择主机并核对验证码。授权 ADB 后选自动（USB 优先、Wi-Fi 回退），仅配对蓝牙时选仅蓝牙。保存设置后再启动。").font(.caption)
        }.frame(maxWidth: .infinity, alignment: .leading)
      }
      GroupBox {
        VStack(alignment: .leading, spacing: 10) {
          Toggle("蓝牙键鼠", isOn: Binding(get: { radio.active }, set: { radio.enable($0) }))
            .toggleStyle(.switch)
          Text(radio.status).font(.callout)
          if let display = radio.display { Text((radio.fingerprint == nil ? "蓝牙 HID · " : "待确认 Pad · ") + display.label) }
          if !radio.details.isEmpty { Text(radio.details).font(.caption) }
          if radio.canAuthorizeRetry {
            Toggle("本次会话自动重连（90 秒）", isOn: Binding(
              get: { radio.retryAllowed }, set: { radio.setRetryAllowed($0) }))
            Text(radio.retryAllowed ? "已允许重连。普通停服保留连接 90 秒，再次启动后请重新移入。" : "已关闭自动重连。开启后可测试断线恢复。")
              .font(.caption)
          }
          if radio.canProbe || radio.canAuthorizeRetry {
            HStack {
              Button("测试 Pad 指针（仅移动）") { radio.probePointer() }.disabled(!radio.canProbe)
              Button("测试断线重连") { radio.testRecovery() }.disabled(!radio.canRetryTest)
            }
            if !radio.canProbe { Text("请停止全局接管后再测试。").font(.caption) }
            else if !radio.canAuthorizeRetry { Text("当前 Pad 未提供会话标识，请更新伴侣应用。").font(.caption) }
          }
          if let code = radio.fingerprint {
            Text("Pad 验证指纹  " + code).monospaced()
            HStack {
              Button("一致，仅允许这次连接") { radio.confirmPad(code) }
              if !radio.details.isEmpty {
                Button("一致，允许本次会话自动重连（90 秒）") { radio.confirmPad(code, reconnect: true) }
              }
            }
          }
          if let caps = radio.capsLED {
            Text(caps ? "远端大写锁定已开启" : "远端大写锁定已关闭").font(.caption)
          }
          if radio.available {
            HStack {
              if radio.pending {
                Button("允许此设备") { radio.approve() }.buttonStyle(.borderedProminent)
              }
              if radio.recovering {
                Button("取消重连") { radio.disconnect() }
              } else if radio.connected {
                Button("断开蓝牙") { radio.disconnect() }
              } else {
                Button("配对新设备") { radio.pair() }
                Menu("连接已配对设备") {
                  let devices = radio.paired
                  if devices.isEmpty { Text("尚未发现已配对的手机或平板") }
                  ForEach(devices, id: \.addressString) { device in
                    if mode == "Bluetooth" {
                      Button("用 Pad 验证 · " + (device.name ?? "平板") + (device.isConnected() ? "（将重连该设备）" : "")) { radio.verifyPad(device) }
                    }
                    Button(device.name ?? "蓝牙设备") { radio.connect(device) }
                    if device.isConnected() {
                      Button("重连 " + (device.name ?? "蓝牙设备") + "（会中断该设备的其他蓝牙连接）") {
                        radio.connect(device, reconnect: true)
                      }
                    }
                  }
                }.fixedSize()
              }
            }
          }
          Text("在平板或手机的蓝牙设置中选择这台 Mac，核对配对码。iPhone 指针需开启辅助触控。HID 传键鼠，Pad 验证通道同步尺寸、旋转和电量。")
            .font(.caption).foregroundStyle(.secondary)
          if mode == "Auto" {
            Text("USB 优先，断开后转 Wi-Fi。可选已配对平板作为蓝牙备用，必须能验证加密。切换后请重新移入。").font(.caption)
          } else if mode == "Bluetooth" {
            Text("Android 17 可在 PtrRelay 点「连接已配对 Mac」。在已配对设备菜单选「用 Pad 验证」，核对指纹后允许连接。只用蓝牙，无需 ADB。").font(.caption)
          } else if mode == "BluetoothADB" {
            Text("仅用已授权的 ADB 定期验证 Android 蓝牙加密状态。请只连接一台平板，验证失败将断开。").font(.caption)
          } else if radio.active && mode != "Bluetooth" {
            Text("同一台设备请暂停 ADB 键鼠，或停止服务后选择仅蓝牙并保存。").font(.caption)
          }
        }.frame(maxWidth: .infinity, alignment: .leading).padding(6)
      }
      HStack {
        Text(AXIsProcessTrusted() ? "Mac 已允许控制设备" : "Mac 尚未允许控制设备")
        Button("请求控制权限") {
          _ = AXIsProcessTrustedWithOptions([kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String: true] as CFDictionary)
        }
        Button("在访达中显示") { NSWorkspace.shared.activateFileViewerSelecting([Bundle.main.bundleURL]) }
      }
      if !AXIsProcessTrusted() {
        Text("打开系统设置 → 隐私与安全性 → Device Control and Data Access。若未列出 PtrRelay，可从访达添加当前应用。")
          .font(.caption).foregroundStyle(.secondary)
      }
      Picker("连接方式", selection: $mode) {
        Text("自动 · UHID").tag("Auto")
        Text("独立 ADB").tag("UHID")
        Text("AOA · USB").tag("AOA")
        Text("仅蓝牙").tag("Bluetooth")
        Text("蓝牙 + ADB 验证").tag("BluetoothADB")
      }.pickerStyle(.segmented).disabled(model.live)
      Text("地址留空使用 Mac 原生输入。修改连接参数前请先停止服务。")
      Group {
        TextField("外部服务器 IPv4", text: $host)
        TextField("服务器端口", text: $port)
        TextField("客户端名", text: $name)
        TextField("UHID 端口", text: $uhid)
        HStack {
          Text("本机 ADB 服务端口")
          TextField("默认 5037", text: $adbServerPort)
        }
        TextField("锁鼠快捷键（如 Control+Alt+L）", text: $lock)
      }
      Toggle("启动时开启服务", isOn: $autoStart)
      Toggle("自动检测 USB", isOn: $detect)
      Toggle("边缘粘滞 · 推至边缘并停留 0.5 秒后跨屏", isOn: $sticky)
      Toggle("反向滚动", isOn: $invert)
      Button("保存设置") {
        guard let p = UInt16(port), let u = UInt16(uhid), p > 0, u > 0,
              adbServerPort.isEmpty || (UInt16(adbServerPort) ?? 0) > 0 else {
          status = "端口范围为 1–65535"
          return
        }
        if pref("mode") != mode { radio.disconnect() }
        for (k, v) in [
          "mode": mode, "host": host, "port": port, "name": name, "uhid": uhid, "lock": lock,
          "autostart": autoStart ? "1" : "0", "autoUSB": detect ? "1" : "0",
          "adbServerPort": adbServerPort,
          "sticky": sticky ? "1" : "0",
          "invert": invert ? "1" : "0",
        ] { hub_set(k, v) }
        model.configureADB()
        status = "设置已保存"
      }.disabled(model.live)
    }
  }
}
@main struct NativeApp: App {
  private let model = Model()
  var body: some Scene {
    WindowGroup("PtrRelay") { Dashboard(model: model) }.commands {
      CommandGroup(replacing: .newItem) {}
    }
  }
}
