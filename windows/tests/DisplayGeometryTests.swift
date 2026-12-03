import Foundation
import CoreGraphics
@main struct DisplayGeometryTests {
    static func near(_ a: CGFloat, _ b: CGFloat) { precondition(abs(a-b) < 0.0001, "\(a) != \(b)") }
    static func main() {
        let view = CGRect(x: 0, y: 0, width: 844, height: 390)
        let source = CGSize(width: 800, height: 600)
        let fill = DisplayGeometry.imageRect(in: view, image: source, fill: true)
        near(fill.width, 844); near(fill.width / fill.height, 800 / 600)
        precondition(fill.minY < 0)
        let center = DisplayGeometry.normalizedPoint(CGPoint(x: 422, y: 195), in: fill)
        near(center.x, 0.5); near(center.y, 0.5)
        let edge = DisplayGeometry.normalizedPoint(CGPoint(x: 0, y: 0), in: fill)
        near(edge.x, 0); precondition(edge.y > 0 && edge.y < 0.5)
        let fit = DisplayGeometry.imageRect(in: view, image: source, fill: false)
        near(fit.height, 390); near(fit.width / fit.height, 800 / 600)
        near(DisplayGeometry.normalizedPoint(CGPoint(x: 0, y: 195), in: fit).x, 0)
        let portrait = DisplayGeometry.imageRect(in: CGRect(x: 10, y: 20, width: 390, height: 844), image: source, fill: true)
        near(portrait.height, 844); near(portrait.width / portrait.height, 800 / 600)
        precondition(portrait.minX < 10)
        print("Display geometry and touch mapping passed")
    }
}
