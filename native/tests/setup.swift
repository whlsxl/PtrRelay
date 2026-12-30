import Foundation
import Network
import CryptoKit

@main struct SetupTest {
  static func main() throws {
    precondition(SetupHost.serviceName("  Desk One  ") == "Desk One")
    precondition(SetupHost.serviceName(String(repeating: "桌", count: 30)).utf8.count == 63)
    precondition(SetupHost.serviceName("") == SetupHost.serviceName(SetupHost.systemName))
    let suite = UUID().uuidString
    let storage = UserDefaults(suiteName: suite)!
    defer { storage.removePersistentDomain(forName: suite) }
    let host = SetupHost(storage: storage)
    func wait(_ condition: () -> Bool, line: Int = #line) {
      let end = Date().addingTimeInterval(5)
      while !condition() {
        if Date() >= end { print("timeout",line,host.message); exit(1) }
        RunLoop.main.run(until: Date().addingTimeInterval(0.01))
      }
    }
    for valid in [false, true] {
      host.start()
      wait { (host.testPort?.rawValue ?? 0) > 0 }
      let params = NWParameters.tcp; params.requiredInterfaceType = .loopback
      let pad = NWConnection(host: "127.0.0.1", port: host.testPort!, using: params)
      defer { pad.cancel() }
      pad.start(queue: .main)
      var received: Data?
      pad.receive(minimumIncompleteLength: 65, maximumLength: 65) { data, _, _, _ in received = data }
      wait { received != nil }
      let raw = received!
      let key = P256.KeyAgreement.PrivateKey()
      let pub = key.publicKey.x963Representation
      let secret = try key.sharedSecretFromKeyAgreement(with: P256.KeyAgreement.PublicKey(x963Representation: raw))
      let material = secret.withUnsafeBytes { Data($0) } + raw + pub
      let aes = SymmetricKey(data: SHA256.hash(data: Data("PtrRelay-info-1".utf8) + material))
      let code = SHA256.hash(data: Data("PtrRelay-code-1".utf8) + material)
        .prefix(6).map { String(format: "%02X", $0) }.joined()
      pad.send(content: pub, completion: .idempotent)
      wait { host.message.contains(code) }
      var packet = try AES.GCM.seal(Data([2,8,0,6,0,1,64]), using: aes).combined!
      if !valid { packet[12] ^= 1 }
      pad.send(content: packet, completion: .idempotent)
      wait { !host.running }
      let restored = SetupHost(storage: storage)
      precondition((restored.preview?.width == 2048) == valid)
      restored.forget()
      precondition(SetupHost(storage: storage).preview == nil)
      precondition(host.message.contains(valid ? "2048 × 1536" : "验证失败"))
    }
    print("PASS: loopback verification code, authenticated dimensions, rejection and cleanup")
  }
}
