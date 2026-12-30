import Foundation
import IOBluetooth
import CryptoKit

struct PadScreen: Equatable {
  let width, height, dpi: Int32
  var label: String { "\(width) × \(height) · \(dpi) dpi" }
  init?(_ data: Data) {
    guard data.count == 7, data[0] == 2 else { return nil }
    func number(_ i: Int) -> Int32 { Int32(data[i]) * 256 + Int32(data[i+1]) }
    width = number(1)
    height = number(3)
    dpi = number(5)
    guard (1...32767).contains(width), (1...32767).contains(height),
          (80...1280).contains(dpi) else { return nil }
  }
}

struct PadInfo: Equatable {
  let session: Data
  let rotation: Int
  let battery: Int?
  init?(_ header: Data) {
    guard header.count == 25, header[0] == 3, header[7] < 4,
          header[8] <= 100 || header[8] == 255 else { return nil }
    rotation = Int(header[7]) * 90
    battery = header[8] == 255 ? nil : Int(header[8])
    session = Data(header.suffix(16))
  }
  var label: String {
    "\(rotation)° · " + (battery.map { "电量 \($0)%" } ?? "电量未知")
  }
}

struct PadSession: Equatable {
  let address: String
  let signer, id: Data
  init?(_ address: String?, _ signer: Data?, _ id: Data?) {
    guard let address, let signer, let id, id.count == 16 else { return nil }
    self.address = address
    self.signer = signer
    self.id = id
  }
}

struct ProofFrame {
  private(set) var info: PadInfo?
  private(set) var screen: PadScreen?
  private var bytes = Data()
  mutating func consume(_ part: Data, challenge: Data) throws -> Data? {
    guard challenge.count == 32, bytes.count + part.count <= 200 else { throw CocoaError(.fileReadCorruptFile) }
    bytes += part
    guard let size = bytes.first else { return nil }
    let offset = size == 3 ? 25 : (size == 2 ? 7 : 0)
    guard bytes.count > offset else { return nil }
    let header = bytes.prefix(offset)
    let bytes = Data(self.bytes.dropFirst(offset))
    let n = Int(bytes[0])
    guard n == 91 else { throw CocoaError(.fileReadCorruptFile) }
    guard bytes.count > n+1 else { return nil }
    let end = n+2+Int(bytes[n+1])
    guard bytes.count <= end else { throw CocoaError(.fileReadCorruptFile) }
    guard bytes.count == end else { return nil }
    let pub = bytes.subdata(in: 1..<(1+n))
    let key = try P256.Signing.PublicKey(derRepresentation: pub)
    let sig = try P256.Signing.ECDSASignature(derRepresentation: bytes.suffix(from: n+2))
    guard key.isValidSignature(sig, for: Data("PtrRelay/1 BR-EDR AES128 SC".utf8) + challenge + header)
      else { throw CocoaError(.fileReadCorruptFile) }
    if size == 3 {
      guard let metadata = PadInfo(header) else { throw CocoaError(.fileReadCorruptFile) }
      info = metadata
      screen = PadScreen(Data([2]) + header[1..<7])
    } else { screen = PadScreen(header) }
    if offset != 0 && screen == nil { throw CocoaError(.fileReadCorruptFile) }
    return pub
  }
}

// One short-lived, signed lease per authenticated Classic channel.
// A fingerprint must be confirmed locally before the first input report.
final class PadProof: NSObject, IOBluetoothRFCOMMChannelDelegate {
  private var generation = UUID()
  private var retried = false
  private var querying: IOBluetoothDevice?
  private var opening = false
  private let uuid = IOBluetoothSDPUUID(data: withUnsafeBytes(of: UUID(uuidString:
    "8c50a481-7c38-4dca-b98d-9edb28b37dec")!.uuid) { Data($0) })
  private(set) var message = ""
  private var channel: IOBluetoothRFCOMMChannel?
  private var challenge: NSData?
  private var frame = ProofFrame()
  private var next = 0.0, expires = 0.0
  private(set) var screen: PadScreen?
  private(set) var info: PadInfo?
  private(set) var signer: Data?
  private var clock: Double { ProcessInfo.processInfo.systemUptime }
  private(set) var address: String?
  private(set) var confirmed = false
  var code: String? {
    guard let signer else { return nil }
    return SHA256.hash(data: signer).prefix(6).map { String(format: "%02X", $0) }.joined()
  }
  var identity: PadSession? { PadSession(address, signer, info?.session) }
  func confirm(_ expected: String) {
    if expected == code && clock < expires { confirmed = true }
  }
  func valid(_ peer: String?) -> Bool {
    confirmed && address != nil && address == peer && clock < expires && channel != nil
  }
  func request(_ peer: IOBluetoothDevice, retry: Bool = false) {
    guard peer.isPaired(), querying == nil, channel == nil else { return }
    clear()
    address = peer.addressString
    querying = peer
    retried = retry
    expires = clock + (retry ? 20 : 12)
    message = "正在查找 Pad 验证服务…"
    let request = generation
    // A stale ACL can preserve the previous RFCOMM port across SDP
    // queries. Only refresh the specific peer explicitly selected by the user.
    DispatchQueue.global().async {
      let refresh = !retry && peer.isConnected()
      let ok = !refresh || peer.closeConnection() == 0
      DispatchQueue.main.asyncAfter(deadline: .now() + (refresh ? 2.5 : 0)) {
        guard request == self.generation else { return }
        guard ok else { self.fail(); return }
        self.discover(peer, request)
      }
    }
  }
  private func discover(_ peer: IOBluetoothDevice, _ request: UUID) {
    DispatchQueue.global().async {
      let result = peer.isConnected() ? 0 : peer.openConnection(nil, withPageTimeout: 0x2000, authenticationRequired: true)
      DispatchQueue.main.async {
        guard request == self.generation, self.querying === peer else { return }
        if result != 0 || peer.performSDPQuery(self) != 0 { self.fail() }
      }
    }
  }
  @objc func sdpQueryComplete(_ peer: IOBluetoothDevice, status: IOReturn) {
    guard querying != nil, peer.addressString == address else { return }
    querying = nil
    var port: UInt8 = 0
    guard status == 0, let record = peer.getServiceRecord(for: uuid),
          record.getRFCOMMChannelID(&port) == 0, port > 0 else { fail(); return }
    opening = true
    message = "正在连接 Pad 验证通道…"
    if peer.openRFCOMMChannelAsync(&channel, withChannelID: port, delegate: self) != 0 { fail() }
  }
  func rfcommChannelOpenComplete(_ c: IOBluetoothRFCOMMChannel!, status: IOReturn) {
    guard let c, c === channel else { return }
    guard status == 0, c.getDevice()?.addressString == address else { fail(); return }
    opening = false
    message = "正在核对 Pad 签名…"
    next = 0
    tick()
  }
  private func fail() {
    clear()
    message = "验证失败，请在 Pad 连接此 Mac 后重试"
  }
  func clear() {
    message = ""
    generation = UUID()
    querying = nil
    opening = false
    let old = channel
    channel = nil
    confirmed = false
    signer = nil
    info = nil
    screen = nil
    address = nil
    challenge = nil
    _ = old?.setDelegate(nil)
    _ = old?.close()
  }
  func tick() {
    if address != nil && clock >= expires {
      // Retry discovery once only. An expired signed session must never
      // reconnect or renew itself without a new user confirmation.
      if !retried, let peer = querying, peer.isPaired() {
        clear()
        request(peer, retry: true)
      } else { fail() }
      return
    }
    guard let c = channel, !opening else { return }
    guard clock < expires, c.getDevice()?.isPaired() == true else { clear(); return }
    guard challenge == nil, clock >= next else { return }
    let data = (withUnsafeBytes(of: UUID().uuid) { Data($0) } +
                withUnsafeBytes(of: UUID().uuid) { Data($0) }) as NSData
    challenge = data
    frame = ProofFrame()
    if c.writeAsync(UnsafeMutableRawPointer(mutating: data.bytes), length: 32, refcon: nil) != 0 { clear() }
  }
  func rfcommChannelData(_ c: IOBluetoothRFCOMMChannel!, data ptr: UnsafeMutableRawPointer!, length: Int) {
    guard let c, c === channel else { return }
    guard let challenge, let ptr, (1...200).contains(length) else { clear(); return }
    do {
      guard let key = try frame.consume(Data(bytes: ptr, count: length), challenge: challenge as Data) else { return }
      guard clock < expires, signer == nil || signer == key else { clear(); return }
      guard signer == nil || info?.session == frame.info?.session else { clear(); return }
      info = frame.info
      message = "已取得 Pad 签名"
      screen = frame.screen
      signer = key
      expires = clock + 2.5
      next = clock + 0.65
      self.challenge = nil
    } catch { clear() }
  }
  func rfcommChannelClosed(_ c: IOBluetoothRFCOMMChannel!) {
    if c != nil && c === channel { fail() }
  }
}
