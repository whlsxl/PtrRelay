import Foundation
import IOBluetooth

enum HIDService {
  static func attributes(_ descriptor: Data) -> [String: Any] {
    func uuid(_ value: UInt16) -> Data {
      Data([UInt8(value >> 8), UInt8(value & 255)])
    }
    func uint(_ value: Int, _ size: Int = 2) -> [String: Int] {
      ["DataElementType": 1, "DataElementSize": size, "DataElementValue": value]
    }
    func flag(_ value: Bool) -> [String: Any] {
      ["DataElementType": 5, "DataElementSize": 1, "DataElementValue": value]
    }
    func transport(_ psm: Int) -> [[Any]] { [[uuid(0x0100), uint(psm)], [uuid(0x0011)]] }
    // HIDP uses two L2CAP channels and includes the report ID on the wire.
    let hid = uuid(0x1124)
    let report: [String: Any] = ["DataElementType": 4, "DataElementSize": descriptor.count,
                                  "DataElementValue": descriptor]
    return [
      "0001": [hid], "0004": transport(17), "0005": [uuid(0x1002)],
      "0006": [uint(0x656e), uint(106), uint(0x0100)],
      "0009": [[hid, uint(0x0101)] as [Any]], "000D": [transport(19)],
      "0100": "PtrRelay", "0101": "Keyboard and Mouse", "0102": "PtrRelay",
      "0200": uint(0x0100), "0201": uint(0x0111),
      "0202": uint(0xc0, 1), "0203": uint(0, 1),
      "0204": flag(true), "0205": flag(false),
      "0206": [[uint(0x22, 1), report] as [Any]], "0207": [[uint(0x0409), uint(0x0100)]],
      "0208": flag(false), "0209": flag(false), "020A": flag(false),
      "020B": uint(0x0101), "020C": uint(0x0c80),
      "020D": flag(true), "020E": flag(false),
    ]
  }
}
