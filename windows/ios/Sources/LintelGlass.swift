// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI

/// Native Liquid Glass on iOS 26+, system material on older supported releases.
struct LintelGlass: ViewModifier {
    var radius: CGFloat = 18
    func body(content: Content) -> some View {
        if #available(iOS 26.0, *) {
            content.glassEffect(.regular, in: .rect(cornerRadius: radius))
        } else {
            content.background(.regularMaterial, in: RoundedRectangle(cornerRadius: radius))
        }
    }
}
extension View {
    func lintelGlass(radius: CGFloat = 18) -> some View { modifier(LintelGlass(radius: radius)) }
}
