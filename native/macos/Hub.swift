import AppKit
import CoreBluetooth
import SwiftUI
import UniformTypeIdentifiers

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
        CBAdvertisementDataLocalNameKey: "UniControlHub",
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
  let id: String, row: Int32, edge: Int32, state: String, enabled: Bool, ready: Bool
  init(_ i: Int32) {
    id = String(cString: hub_id(i))
    row = i
    edge = hub_edge(i)
    state = String(cString: hub_status(i))
    enabled = hub_enabled(i) != 0
    ready = hub_ready(i) != 0
  }
}
final class Model: ObservableObject {
  @Published var devices: [Device] = []
  @Published var live = false
  @Published var log = ""
  @Published var radio = ""
  private var timer: Timer?
  private var ticks = 0
  init() {
    let dir = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
      .appendingPathComponent("UniControlHubNative")
    hub_init(Bundle.main.resourcePath!, dir.path)
    hub_clipboard(readPasteboard)
    timer = Timer(timeInterval: 0.008, repeats: true) { [weak self] _ in self?.tick() }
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
    if ticks % 20 != 0 { return }
    let rows = (0..<hub_count()).map(Device.init)
    if rows != devices { devices = rows }
    if live != (hub_running() != 0) { live.toggle() }
    let current = String(cString: hub_log())
    if log != current { log = current }
    if radio != Radio.shared.status { radio = Radio.shared.status }
  }
}
struct Detail: View {
  let device: Device
  @State private var width = ""
  @State private var height = ""
  @State private var text = ""
  @State private var feedback = ""
  @State private var speed = 1.0
  @Environment(\.dismiss) var dismiss
  func valid() -> Bool { String(cString: hub_id(device.row)) == device.id }
  var body: some View {
    VStack(alignment: .leading, spacing: 16) {
      Text(device.id).font(.title2.bold())
      HStack {
        Text("虚拟尺寸")
        TextField("宽", text: $width)
        Text("×")
        TextField("高", text: $height)
      }
      HStack {
        Text("速度 \(speed,specifier:"%.2f")×")
        Slider(value: $speed, in: 0.25...3, step: 0.25)
      }
      if device.id.hasPrefix("ADB ") {
        Text("发送到 Android · 将覆盖设备剪贴板")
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
            hub_adjust(device.row, w, h, speed) == 1
          {
            dismiss()
          } else {
            feedback = "请检查设备及尺寸（1–32767）"
          }
        }.keyboardShortcut(.defaultAction)
      }
    }.padding(24).frame(width: 460).onAppear {
      width = String(hub_width(device.row))
      height = String(hub_height(device.row))
      speed = hub_speed(device.row)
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
  func edge(_ index: Int32) -> some View {
    let d = model.devices.first { $0.edge == index }
    return VStack(spacing: 6) {
      Image(systemName: d == nil ? "plus" : "iphone").font(.title2)
      Text(d?.id ?? labels[Int(index)] + "侧空位").lineLimit(1).truncationMode(.middle)
      Text(d?.state ?? "拖入设备").font(.caption).foregroundStyle(.secondary)
    }.frame(width: 174, height: 95).background(
      (d == nil ? Color.secondary : Color.teal).opacity(0.09),
      in: RoundedRectangle(cornerRadius: 12)
    )
    .onDrag { NSItemProvider(object: (d?.id ?? "") as NSString) }
    .onDrop(of: [UTType.text], isTargeted: nil) { providers in
      _ = providers.first?.loadObject(ofClass: NSString.self) { value, _ in
        guard let key = value as? String else { return }
        DispatchQueue.main.async {
          if let row = model.devices.first(where: { $0.id == key }) { hub_place(row.row, index) }
        }
      }
      return true
    }
  }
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
              VStack {
                edge(2)
                HStack {
                  edge(0)
                  VStack {
                    Image(systemName: "desktopcomputer").font(.largeTitle)
                    Text("这台 Mac").bold()
                  }.frame(width: 174, height: 95).background(
                    Color.teal, in: RoundedRectangle(cornerRadius: 12)
                  ).foregroundStyle(.white)
                  edge(1)
                }
                edge(3)
              }.frame(maxWidth: .infinity)
              Text("⌃⌥ Home  返回本机      ⌃⌥ 1 / 2 / 3 / 4  左 / 右 / 上 / 下").font(.callout)
            }
            if model.devices.isEmpty { Text("启动服务后连接 Android，或前往连接设置开启蓝牙。") }
            ForEach(model.devices) { device in
              Divider()
              HStack {
                VStack(alignment: .leading) {
                  Text(device.id).lineLimit(1)
                  Text(device.state).foregroundStyle(.secondary)
                }
                Spacer()
                Menu(labels[Int(device.edge)]) {
                  ForEach(0..<4, id: \.self) { i in
                    Button(labels[i]) { hub_place(device.row, Int32(i)) }
                  }
                }
                .frame(width: 70)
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
    WindowGroup("UniControlHub") { Dashboard(model: model) }.commands {
      CommandGroup(replacing: .newItem) {}
    }
  }
}
