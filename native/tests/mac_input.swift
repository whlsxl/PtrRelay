import CoreGraphics
import Foundation

@main struct MacInputTest {
  static func main() {
    for canvas in [CGSize(width: 700, height: 300), CGSize(width: 870, height: 720)] {
      for bounds in [CGRect(x: -1600, y: -500, width: 3300, height: 1600),
                     CGRect(x: 0, y: -1200, width: 1700, height: 2300)] {
        let fit = ScreenFit(bounds: bounds, canvas: canvas)
        let left = fit.origin.x + bounds.minX * fit.scale
        let top = fit.origin.y + bounds.minY * fit.scale
        precondition(abs(min(left, top) - 18) < 0.001)
        precondition(abs(canvas.width - 2 * left - bounds.width * fit.scale) < 0.001)
        precondition(abs(canvas.height - 2 * top - bounds.height * fit.scale) < 0.001)
      }
    }
    let pad = "02:00:00:00:00:01", mac = "02-00-00-00-00-02"
    let record = """
    shim::record 001 xx:xx:xx:xx:00:02 DUAL SecureConn:T name:"Demo" sec_prop:bond_type:BOND_TYPE_PERSISTENT,bredr_authenticated:T,bredr_encrypted:T,le_encrypted:F
    """
    let sample = """
    \(pad)
    XX:XX:XX:XX:00:02(Public ) [ACL BR/EDR:Y LE:N] [ Encryption status(BR/EDR): EncryptionStatus{keySize=16, algorithm=2] LE: N/A] Demo
    \(record)
    """
    func verified(_ output: String) -> Bool {
      AndroidLink.matches(output, pad: pad, mac: mac, name: "Demo")
    }
    precondition(verified(sample))
    precondition(!verified(sample + "\\n" + record))
    for field in [pad, "00:02", "Demo", "SecureConn:T", "bredr_authenticated:T",
                  "bredr_encrypted:T", "ACL BR/EDR:Y", "keySize=16", "BOND_TYPE_PERSISTENT"] {
      precondition(!verified(sample.replacingOccurrences(of: field, with: "missing")))
    }
    var hid = HIDControl()
    precondition(hid.receive([0x60]) == [0xa0,1])
    precondition(hid.receive([0x71]) == [0] && hid.receive([0x70]) == [3])
    precondition(hid.receive([0x41,1]) == [0xa1,1] + Array(repeating: 0, count: 8))
    hid.inputs[1] = Data([1,2,3,0])
    precondition(hid.receive([0x49,2,3,0]) == [0xa1,2,1,2])
    precondition(hid.receive([0x41,4]) == [2])
    precondition(hid.receive([0x49,1]) == [4])
    precondition(hid.receive([0x52,1,3]) == [0] && hid.receive([0x42,1]) == [0xa2,1,3])
    precondition(hid.receive([0xa2,1,2]) == nil && hid.leds == 2)
    precondition(hid.receive([0x13]) == nil && hid.suspended)
    precondition(hid.receive([0x14]) == nil && !hid.suspended)
    precondition(hid.receive([0x15]) == nil && hid.unplugged)
    var q = ReportQueue()
    let motion = ReportQueue.Report(index: 1, bytes: Data([0, 4, 255, 0]))
    let release = ReportQueue.Report(index: 0, bytes: Data(count: 8))
    q.append(motion)
    q.drain { _ in false }
    q.append(motion)
    q.append(.init(index: 0, bytes: Data([0,0,44,0,0,0,0,0])))
    q.append(release)
    q.append(motion)
    precondition(q.pending.first?.bytes == Data([0,8,254,0]))
    var order = [Int]()
    q.drain { order.append($0.index); return true }
    precondition(order == [1,0,0,1] && q.pending.isEmpty)
    q.append(motion)
    q.append(.init(index: 1, bytes: Data([0,252,1,0])))
    precondition(q.pending.count == 2)
    q.discard(1)
    for _ in 0...128 { q.append(release) }
    precondition(q.pending.map { $0.bytes.count } == [8,4,2,8])
    q.discard(0)
    precondition(q.pending.map { $0.index } == [1,2])
    print("Screen fit and HID backpressure passed")
  }
}
