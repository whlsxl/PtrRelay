import Foundation

// One queue per central. A rejected notification stays at the head until
// CoreBluetooth signals capacity. Never combine motion across a button change.
struct ReportQueue {
  struct Report {
    let index: Int
    var bytes: Data
  }
  private(set) var pending: [Report] = []

  static func neutral(_ index: Int) -> Data {
    Data(count: [8, 4, 2][index])
  }

  mutating func discard(_ index: Int) {
    pending.removeAll { $0.index == index }
  }

  mutating func append(_ report: Report) {
    if report.index == 1, report.bytes.count == 4, report.bytes[3] == 0,
       var last = pending.last, last.index == 1, last.bytes.count == 4,
       last.bytes[0] == report.bytes[0], last.bytes[3] == 0 {
      for axis in 1...2 {
        let total = Int(Int8(bitPattern: last.bytes[axis])) + Int(Int8(bitPattern: report.bytes[axis]))
        if Int(Int8(bitPattern: last.bytes[axis])) * Int(Int8(bitPattern: report.bytes[axis])) < 0 {
          enqueue(report)
          return
        }
        guard abs(total) <= 127 else { enqueue(report); return }
        last.bytes[axis] = UInt8(bitPattern: Int8(total))
      }
      pending[pending.count - 1] = last
      return
    }
    enqueue(report)
  }

  private mutating func enqueue(_ report: Report) {
    if pending.count >= 128 {
      // Under sustained overload discard stale input and release all held keys.
      pending = (0...2).map {
        Report(index: $0, bytes: Self.neutral($0))
      }
    }
    pending.append(report)
  }

  mutating func take() -> Report? { pending.isEmpty ? nil : pending.removeFirst() }

  mutating func drain(_ transmit: (Report) -> Bool) {
    while let next = pending.first, transmit(next) { pending.removeFirst() }
  }
}
