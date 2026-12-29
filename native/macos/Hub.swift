import AppKit
import CoreBluetooth
import SwiftUI


private var pasteBuffer: UnsafeMutablePointer<CChar>?
private func readPasteboard() -> UnsafePointer<CChar>? {
  free(pasteBuffer)
  pasteBuffer = strdup(NSPasteboard.general.string(forType: .string) ?? "")
  return UnsafePointer(pasteBuffer)
}

final class Radio: NSObject, CBPeripheralManagerDelegate {
  static let shared = Radio()
  var manager: CBPeripheralManager?
  var reports = [CBMutableCharacteristic]()
  var clients = [UUID: CBCentral]()
  var active = false
  var status = "蓝牙已关闭"
  func enable(_ on: Bool) {
    active = on
    if !on {
      manager?.stopAdvertising()
      manager?.removeAllServices()
      for id in clients.keys { hub_ble(id.uuidString, 0, nil) }
      clients.removeAll()
      status = "蓝牙已关闭"
    } else if let manager {
      peripheralManagerDidUpdateState(manager)
    } else {
      manager = CBPeripheralManager(delegate: self, queue: .main)
    }
  }
  func peripheralManagerDidUpdateState(_ peripheral: CBPeripheralManager) {
    guard active else { return }
    guard peripheral.state == .poweredOn else {
      status = "请开启蓝牙并允许访问"
      for id in clients.keys { hub_ble(id.uuidString, 0, nil) }
      clients.removeAll()
      return
    }
    let hid = CBMutableService(type: CBUUID(string: "1812"), primary: true)
    var size: Int32 = 0
    let data = Data(bytes: hub_descriptor(&size)!, count: Int(size))
    func fixed(_ id: String, _ value: Data) -> CBMutableCharacteristic {
      CBMutableCharacteristic(
        type: CBUUID(string: id), properties: .read, value: value, permissions: .readable)
    }
    reports = (1...3).map { id in
      let report = CBMutableCharacteristic(
        type: CBUUID(string: "2A4D"), properties: [.read, .notifyEncryptionRequired], value: nil,
        permissions: .readEncryptionRequired)
      report.descriptors = [
        CBMutableDescriptor(type: CBUUID(string: "2908"), value: Data([UInt8(id), 1]))
      ]
      return report
    }
    let control = CBMutableCharacteristic(
      type: CBUUID(string: "2A4C"), properties: .writeWithoutResponse, value: nil,
      permissions: .writeEncryptionRequired)
    hid.characteristics =
      [fixed("2A4A", Data([17, 1, 0, 3])), fixed("2A4B", data), control] + reports
    peripheral.add(hid)
  }
  func peripheralManager(
    _ peripheral: CBPeripheralManager, didAdd service: CBService, error: Error?
  ) {
    if let error {
      status = error.localizedDescription
      return
    }
    if active {
      peripheral.startAdvertising([
        CBAdvertisementDataLocalNameKey: "PtrRelay",
        CBAdvertisementDataServiceUUIDsKey: [service.uuid],
      ])
    }
  }
  func peripheralManagerDidStartAdvertising(_ peripheral: CBPeripheralManager, error: Error?) {
    status = error?.localizedDescription ?? "正在广播 · 在 iOS 蓝牙设置中配对并启用辅助触控"
  }
  func peripheralManager(_ peripheral: CBPeripheralManager, didReceiveRead request: CBATTRequest) {
    request.value = Data()
    peripheral.respond(to: request, withResult: .success)
  }
  func peripheralManager(
    _ peripheral: CBPeripheralManager, central: CBCentral,
    didSubscribeTo characteristic: CBCharacteristic
  ) {
    clients[central.identifier] = central
    hub_ble(central.identifier.uuidString, 1) { name, bytes, n in
      guard let name, let bytes, n > 1,
        let key = UUID(uuidString: String(String(cString: name).dropFirst(4)))
      else { return }
      let radio = Radio.shared
      let index = Int(bytes[0]) - 1
      guard let client = radio.clients[key], radio.reports.indices.contains(index) else { return }
      _ = radio.manager?.updateValue(
        Data(bytes: bytes + 1, count: Int(n - 1)), for: radio.reports[index],
        onSubscribedCentrals: [client])
    }
  }
  func peripheralManager(
    _ peripheral: CBPeripheralManager, central: CBCentral,
    didUnsubscribeFrom characteristic: CBCharacteristic
  ) {
    if reports.contains(where: { $0.subscribedCentrals?.contains(central) == true }) { return }
    clients.removeValue(forKey: central.identifier)
    hub_ble(central.identifier.uuidString, 0, nil)
  }
}
func pref(_ key: String) -> String { String(cString: hub_get(key)) }
struct Device: Identifiable, Equatable {
  let id: String, name: String, row: Int32, edge: Int32, state: String, enabled: Bool, ready: Bool, online: Bool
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
    state = String(cString: hub_status(i))
      + (hub_aligned(i) == 1 ? " · 入屏已校准" : "")
      + (hub_sync_row() == i ? " · 剪贴板同步中" : "")
      + (hub_literal_enabled(i) == 1 ? " · 英文直输" : "")
    enabled = hub_enabled(i) != 0
    online = hub_online(i) != 0
    ready = hub_ready(i) != 0
  }
}
final class Model: ObservableObject {
  @Published var devices: [Device] = []
  @Published var layoutValid = true
  @Published var primary = CGSize(width: 1440, height: 900)
  func updateScreen() {
    guard let frame = NSScreen.screens.first?.frame else { return }
    primary = frame.size
    hub_display(Int32(frame.width), Int32(frame.height))
  }
  @Published var live = false
  @Published var log = ""
  @Published var radio = ""
  private var timer: Timer?
  private var ticks = 0
  private var inputActivity: NSObjectProtocol?
  init() {
    let dir = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
      .appendingPathComponent("PtrRelay")
    hub_init(Bundle.main.resourcePath!, dir.path)
    updateScreen()
    NotificationCenter.default.addObserver(
      forName: NSApplication.didChangeScreenParametersNotification, object: nil, queue: .main
    ) { [weak self] _ in self?.updateScreen() }
    if CommandLine.arguments.contains("--start"), AXIsProcessTrusted() { hub_start(1) }
    hub_clipboard(readPasteboard)
    hub_clip_receive { ClipboardRelay.shared.receive($0) }
    timer = Timer(timeInterval: 0.004, repeats: true) { [weak self] _ in self?.tick() }
    RunLoop.main.add(timer!, forMode: .common)
    NotificationCenter.default.addObserver(
      forName: NSApplication.willTerminateNotification, object: nil, queue: .main
    ) { _ in
      Radio.shared.enable(false)
      hub_shutdown()
    }
  }
  func tick() {
    hub_tick()
    ticks += 1
    if ticks % 40 != 0 { return }
    ClipboardRelay.shared.poll()
    let rows = (0..<hub_count()).map(Device.init)
    if layoutValid != (hub_layout_valid() != 0) { layoutValid.toggle() }
    if rows != devices { devices = rows }
    if live != (hub_running() != 0) { live.toggle() }
    if live && rows.contains(where: { $0.ready }) {
      if inputActivity == nil {
        inputActivity = ProcessInfo.processInfo.beginActivity(
          options: [.userInitiatedAllowingIdleSystemSleep, .latencyCritical], reason: "PtrRelay 键鼠转发")
      }
    } else if let token = inputActivity {
      ProcessInfo.processInfo.endActivity(token)
      inputActivity = nil
    }
    let current = String(cString: hub_log())
    if log != current { log = current }
    if radio != Radio.shared.status { radio = Radio.shared.status }
  }
}
struct Detail: View {
  let device: Device
  @State private var width = ""
  @State private var height = ""
  @State private var hostMM = ""
  @State private var deviceMM = ""
  @State private var text = ""
  @State private var feedback = ""
  @State private var sync = false
  @State private var literal = false
  @State private var speed = 1.0
  @Environment(\.dismiss) var dismiss
  func valid() -> Bool { String(cString: hub_id(device.row)) == device.id }
  var body: some View {
    VStack(alignment: .leading, spacing: 16) {
      Text(device.name).font(.title2.bold())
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
      if device.id.hasPrefix("ADB ") {
        Toggle("双向同步纯文本剪贴板", isOn: Binding(get: { sync }, set: { on in
          if valid() && ClipboardRelay.shared.enable(device.row, on) { sync = on }
          else { feedback = "请先连接 Android 设备" }
        }))
        Toggle("英文直输 · 避免平板中文输入法改写字母", isOn: Binding(get: { literal }, set: { on in
          if valid() && hub_literal(device.row, on ? 1 : 0) == 1 { literal = on }
          else { feedback = "请先连接 Android 设备" }
        }))
        Text("开关即时生效，断开后关闭。直输和发送会覆盖平板剪贴板，请勿用于密码。")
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
      sync = hub_sync_row() == device.row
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
  @ObservedObject var model: Model
  @State private var snapshot: [Device]?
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
        Text("拖动已连接的屏幕，松手后吸附到相邻屏幕。").foregroundStyle(.secondary)
        Spacer()
        Button("还原排列") { hub_reset_layout(); message = "" }
      }
      if !model.layoutValid {
        Text("屏幕尺寸或位置冲突，边缘切换已暂停。请还原排列或调整逻辑尺寸。").foregroundColor(.orange)
      }
      GeometryReader { proxy in
        let spanX = max(screen.width * 1.35, screen.width/2 - extent.minX, extent.maxX - screen.width/2)
        let spanY = max(screen.height * 1.22, screen.height/2 - extent.minY, extent.maxY - screen.height/2)
        let k = min(proxy.size.width / (2.1 * spanX), proxy.size.height / (2.1 * spanY))
        let ox = (proxy.size.width - screen.width*k) / 2
        let oy = (proxy.size.height - screen.height*k) / 2
        ZStack(alignment: .topLeading) {
          RoundedRectangle(cornerRadius: 14).fill(Color.secondary.opacity(0.08))
          VStack(spacing: 5) {
            Text("这台 Mac").bold()
            Text("\(Int(screen.width)) × \(Int(screen.height))").font(.caption)
          }.foregroundStyle(.white)
            .frame(width: screen.width * k, height: screen.height * k)
            .background(Color.accentColor, in: RoundedRectangle(cornerRadius: 8))
            .clipped().position(x: ox + screen.width*k/2, y: oy + screen.height*k/2)
          ForEach(devices) { d in
            let r = rect(d)
            VStack(spacing: 4) {
              Text(d.name).font(.headline).lineLimit(1).minimumScaleFactor(0.65)
              Text("#\(d.edge + 1) · \(Int(d.width)) × \(Int(d.height))").font(.caption).lineLimit(1)
            }.padding(.horizontal, 5).foregroundStyle(.white)
              .frame(width: d.width*k, height: d.height*k)
              .background(Color.indigo, in: RoundedRectangle(cornerRadius: 6))
              .clipped()
              .contentShape(Rectangle())
              .position(x: ox + r.midX*k, y: oy + r.midY*k)
              .offset(dragging == d.id ? delta : .zero)
              .zIndex(dragging == d.id ? 2 : 1)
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
          }
        }.coordinateSpace(name: "screens")
          .animation(.easeOut(duration: 0.16), value: extent)
      }.frame(height: 300)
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
  @State private var advertising = false
  @State private var host = pref("host")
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
      ScrollView {
        VStack(alignment: .leading, spacing: 18) {
          HStack {
            Text(["设备布局", "连接设置", "诊断日志"][selection ?? 0]).font(.title.bold())
            Spacer()
            Button("刷新") { hub_refresh() }
            Button(model.live ? "停止服务" : "启动服务") {
              if model.live {
                Radio.shared.enable(false)
                advertising = false
                hub_start(0)
              } else if !AXIsProcessTrusted() && pref("host").isEmpty {
                _ = AXIsProcessTrustedWithOptions(
                  ["AXTrustedCheckOptionPrompt": true] as CFDictionary)
                status = "请在系统设置的辅助功能中授权，再启动服务。"
              } else {
                status = ""
                hub_start(1)
              }
            }.buttonStyle(.borderedProminent)
          }
          if !status.isEmpty { Text(status) }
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
            if host.isEmpty {
              Arrangement(model: model)
              Text("⌃⌥ Home  返回本机      ⌃⌥ 1–4  按设备编号切换").font(.callout)
            }
            if model.devices.isEmpty { Text("启动服务后连接 Android，或前往连接设置开启蓝牙。") }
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
                Button("详情") { detail = device }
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
    }.frame(minWidth: 850, minHeight: 610).tint(.teal).sheet(item: $detail) { Detail(device: $0) }
  }
  @State private var autoStart = pref("autostart") == "1"
  @State private var detect = pref("autoUSB") == "1"
  @State private var invert = pref("invert") == "1"
  var settings: some View {
    VStack(alignment: .leading, spacing: 14) {
      Toggle("广播蓝牙键鼠", isOn: $advertising).disabled(!model.live).onChange(of: advertising) {
        Radio.shared.enable($0)
      }
      Text(model.radio)
      Divider()
      Picker("Android", selection: $mode) {
        Text("UHID · 需要 ADB").tag("UHID")
        Text("AOA · 仅 USB").tag("AOA")
      }.pickerStyle(.segmented)
      Text("外部服务地址留空使用内置服务。修改连接参数前请先停止服务。")
      Group {
        TextField("外部服务器 IPv4", text: $host)
        TextField("服务器端口", text: $port)
        TextField("客户端名", text: $name)
        TextField("UHID 端口", text: $uhid)
        TextField("锁鼠快捷键", text: $lock)
      }
      Toggle("启动时开启服务", isOn: $autoStart)
      Toggle("自动检测 USB", isOn: $detect)
      Toggle("反向滚动", isOn: $invert)
      Button("保存设置") {
        guard let p = UInt16(port), let u = UInt16(uhid), p > 0, u > 0 else {
          status = "端口范围为 1–65535"
          return
        }
        for (k, v) in [
          "mode": mode, "host": host, "port": port, "name": name, "uhid": uhid, "lock": lock,
          "autostart": autoStart ? "1" : "0", "autoUSB": detect ? "1" : "0",
          "invert": invert ? "1" : "0",
        ] { hub_set(k, v) }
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
