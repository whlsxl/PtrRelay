import Foundation

// Bluetooth HIDP, report protocol. This descriptor has no boot interface.
struct HIDControl {
  var leds: UInt8 = 0
  var suspended = false
  var unplugged = false
  var inputs = (0...2).map(ReportQueue.neutral)

  mutating func receive(_ packet: [UInt8]) -> [UInt8]? {
    guard let header = packet.first else { return [4] }
    switch header {
    case 0x13: suspended = true; return nil
    case 0x14: suspended = false; return nil
    case 0x15: unplugged = true; return nil
    case 0x41, 0x49, 0x42, 0x4a:
      let sized = header & 8 != 0
      guard packet.count == (sized ? 4 : 2) else { return [4] }
      let id = packet[1]
      let input = header & 3 == 1
      guard input ? (1...3).contains(id) : id == 1 else { return [2] }
      let bytes = input ? Array(inputs[Int(id) - 1]) : [leds]
      let size = sized ? Int(packet[2]) + 256 * Int(packet[3]) : bytes.count + 1
      guard size > 0 else { return [4] }
      return [input ? 0xa1 : 0xa2, id] + bytes.prefix(size - 1)
    case 0x52, 0xa2:
      guard packet.count == 3 && packet[1] == 1 else { return header == 0x52 ? [4] : nil }
      leds = packet[2] & 31
      return header == 0x52 ? [0] : nil
    case 0x60: return [0xa0, 1]
    case 0x71: return [0]
    case 0x70: return [3]
    case 0x10: return nil
    default: return header >= 0xa0 ? nil : [3]
    }
  }
}
