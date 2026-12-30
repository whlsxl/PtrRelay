import Foundation
import CryptoKit

@main struct ProofChecks {
  static func main() throws {
    let signer = P256.Signing.PrivateKey()
    let pub = signer.publicKey.derRepresentation
    let challenge = Data(repeating: 5, count: 32)
    let message = Data("PtrRelay/1 BR-EDR AES128 SC".utf8) + challenge
    let signature = try signer.signature(for: message).derRepresentation
    let wire = Data([UInt8(pub.count)]) + pub + Data([UInt8(signature.count)]) + signature
    for i in 1..<wire.count {
      var frame = ProofFrame()
      let prefix = try frame.consume(wire.prefix(i), challenge: challenge)
      let parsed = try frame.consume(wire.suffix(from: i), challenge: challenge)
      precondition(prefix == nil && parsed == pub)
    }
    func reject(_ data: Data, _ nonce: Data) {
      var frame = ProofFrame()
      do {
        _ = try frame.consume(data, challenge: nonce)
        fatalError("invalid frame accepted")
      } catch {}
    }
    reject(wire, Data(repeating: 6, count: 32))
    reject(wire + Data([0]), challenge)
    var corrupt = wire
    corrupt[wire.count-1] ^= 1
    reject(corrupt, challenge)
    reject(Data(repeating: 1, count: 201), challenge)
    let screen = Data([2, 8, 0, 6, 0, 1, 64])
    let signed = try signer.signature(for: message + screen).derRepresentation
    var v2 = screen + Data([91]) + pub + Data([UInt8(signed.count)]) + signed
    var parser = ProofFrame()
    for byte in v2 { _ = try parser.consume(Data([byte]), challenge: challenge) }
    precondition(parser.screen?.width == 2048 && parser.screen?.dpi == 320)
    v2[1] ^= 1
    reject(v2, challenge)
    let link = PadProof()
    link.confirm("untrusted")
    precondition(!link.valid("peer") && !link.valid(nil))
    print("PASS: split frames, stale challenge, corrupt signature, size and missing approval")
  }
}
