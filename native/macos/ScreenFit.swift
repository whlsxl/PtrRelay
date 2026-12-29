import CoreGraphics
import Foundation

struct ScreenFit {
  let scale: CGFloat
  let origin: CGPoint

  init(bounds: CGRect, canvas: CGSize, margin: CGFloat = 18) {
    let k = min(max(1, canvas.width - margin * 2) / max(1, bounds.width),
                max(1, canvas.height - margin * 2) / max(1, bounds.height))
    scale = k
    origin = CGPoint(x: canvas.width / 2 - bounds.midX * k,
                     y: canvas.height / 2 - bounds.midY * k)
  }
}
