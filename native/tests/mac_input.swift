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
    for _ in 0...128 { q.append(release) }
    precondition(q.pending.map { $0.bytes.count } == [8,4,2,8])
    q.discard(0)
    precondition(q.pending.map { $0.index } == [1,2])
    print("Screen fit and HID backpressure passed")
  }
}
