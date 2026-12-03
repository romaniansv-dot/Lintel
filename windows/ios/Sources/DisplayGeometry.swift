import Foundation
import CoreGraphics

// Keep hit testing in exactly the same fit/cover geometry as the Metal quad.
enum DisplayGeometry {
    static func imageRect(in bounds: CGRect, image: CGSize, fill: Bool) -> CGRect {
        guard bounds.width > 0, bounds.height > 0, image.width > 0, image.height > 0,
              bounds.width.isFinite, bounds.height.isFinite,
              image.width.isFinite, image.height.isFinite else { return bounds }
        let sx = bounds.width / image.width, sy = bounds.height / image.height
        let scale = fill ? max(sx, sy) : min(sx, sy)
        let w = image.width * scale, h = image.height * scale
        return CGRect(x: bounds.midX - w / 2, y: bounds.midY - h / 2, width: w, height: h)
    }
    static func normalizedPoint(_ point: CGPoint, in rect: CGRect) -> CGPoint {
        guard rect.width > 0, rect.height > 0 else { return .zero }
        return CGPoint(x: min(1, max(0, (point.x - rect.minX) / rect.width)),
                       y: min(1, max(0, (point.y - rect.minY) / rect.height)))
    }
}
