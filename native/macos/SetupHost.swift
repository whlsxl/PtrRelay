import Foundation
import Combine
import SystemConfiguration
import Network
import CryptoKit

// A single temporary session. Never binds an input route or remembers a peer.
final class SetupHost: ObservableObject {
  @Published private(set) var message = "同一局域网 · 仅同步屏幕信息"
  @Published private(set) var running = false
  private let storage: UserDefaults
  @Published private(set) var preview: PadScreen?
  private static let saved = "lastPadScreen"
  init(storage: UserDefaults = .standard) {
    self.storage = storage
    preview = storage.data(forKey: Self.saved).flatMap(PadScreen.init)
  }
  func forget() {
    storage.removeObject(forKey: Self.saved)
    preview = nil
  }
  private var listener: NWListener?
  private var peer: NWConnection?
  private var timeout: DispatchWorkItem?

  func stop(_ result: String = "已停止同步") {
    timeout?.cancel()
    timeout = nil
    peer?.cancel()
    peer = nil
    listener?.cancel()
    listener = nil
    running = false
    message = result
  }
  deinit { listener?.cancel(); peer?.cancel() }

  #if SETUP_TEST
  var testPort: NWEndpoint.Port? { listener?.port }
  #endif
  static var systemName: String {
    (SCDynamicStoreCopyComputerName(nil, nil) as String?) ?? "PtrRelay"
  }

  static func serviceName(_ override: String) -> String {
    let trimmed = override.trimmingCharacters(in: .whitespacesAndNewlines)
    var name = ""
    for ch in trimmed.isEmpty ? systemName : trimmed {
      if ch.unicodeScalars.contains(where: { CharacterSet.controlCharacters.contains($0) }) { continue }
      if name.utf8.count + ch.utf8.count > 63 { break }
      name.append(ch)
    }
    return name.isEmpty ? "PtrRelay" : name
  }

  func start(name override: String = "") {
    guard !running else { return }
    do {
      let params = NWParameters.tcp
      params.acceptLocalOnly = true
      #if SETUP_TEST
      params.requiredInterfaceType = .loopback
      #endif
      params.prohibitedInterfaceTypes = [.cellular]
      let server = try NWListener(using: params)
      listener = server
      #if !SETUP_TEST
      let name = Self.serviceName(override)
      server.service = .init(name: name, type: "_ptrrelay._tcp", domain: "local.")
      server.serviceRegistrationUpdateHandler = { [weak self, weak server] change in
        guard let self, let server, self.listener === server else { return }
        switch change {
        case .add(let endpoint):
          if case .service(let actual, _, _, _) = endpoint {
            self.message = actual + " · 等待 Pad 选择（90 秒）"
          }
        case .remove: self.stop("广播已停止，请检查本地网络权限")
        @unknown default: break
        }
      }
      DispatchQueue.main.asyncAfter(deadline: .now() + 6) { [weak self, weak server] in
        guard let self, let server, self.listener === server, self.message == "正在发布…" else { return }
        self.message = "尚未广播，请检查系统设置中的本地网络权限"
      }
      #endif
      running = true
      message = "正在发布…"
      server.stateUpdateHandler = { [weak self, weak server] state in
        guard let self, let server, self.listener === server else { return }
        switch state {
        case .ready: break
        case .failed, .waiting: self.stop("发布失败，请检查本地网络权限")
        default: break
        }
      }
      server.newConnectionHandler = { [weak self, weak server] connection in
        guard let self, let server, self.listener === server, self.peer == nil else {
          connection.cancel()
          return
        }
        self.peer = connection
        self.listener = nil
        server.cancel()
        connection.start(queue: .main)
        self.handshake(connection)
      }
      server.start(queue: .main)
      let timer = DispatchWorkItem { [weak self] in self?.stop("同步超时，请重新发布") }
      timeout = timer
      DispatchQueue.main.asyncAfter(deadline: .now() + 90, execute: timer)
    } catch { stop("无法发布主机") }
  }

  private func read(_ c: NWConnection, _ length: Int, _ body: @escaping (Data) throws -> Void) {
    c.receive(minimumIncompleteLength: length, maximumLength: length) { [weak self] data, _, _, error in
      guard let self, self.peer === c else { return }
      guard error == nil, let data, data.count == length else { self.stop("同步已中断"); return }
      do { try body(data) } catch { self.stop("屏幕信息验证失败") }
    }
  }

  private func handshake(_ c: NWConnection) {
    let key = P256.KeyAgreement.PrivateKey()
    let host = key.publicKey.x963Representation
    c.send(content: host, completion: .idempotent)
    read(c, 65) { [weak self] pad in
      guard let self else { return }
      let remote = try P256.KeyAgreement.PublicKey(x963Representation: pad)
      let secret = try key.sharedSecretFromKeyAgreement(with: remote)
      let material = secret.withUnsafeBytes { Data($0) } + host + pad
      let code = SHA256.hash(data: Data("PtrRelay-code-1".utf8) + material)
        .prefix(6).map { String(format: "%02X", $0) }.joined()
      self.message = "请在 Pad 核对验证码  " + code
      let aes = SymmetricKey(data: SHA256.hash(data: Data("PtrRelay-info-1".utf8) + material))
      self.read(c, 35) { [weak self] bytes in
        let plain = try AES.GCM.open(AES.GCM.SealedBox(combined: bytes), using: aes)
        guard let screen = PadScreen(plain) else { throw CocoaError(.fileReadCorruptFile) }
        c.send(content: Data([1]), completion: .contentProcessed { [weak self] error in
          guard let self, self.peer === c else { return }
          guard error == nil else { self.stop("同步确认失败，请重新发布"); return }
          self.storage.set(plain, forKey: Self.saved)
          self.preview = screen
          self.stop("Pad · " + screen.label + " · 已同步尺寸")
        })
      }
    }
  }
}
