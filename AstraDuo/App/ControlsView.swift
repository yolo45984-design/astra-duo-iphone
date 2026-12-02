// Astra Duo iPhone — commandes tactiles multipoint.
// Croix, sticks, boutons et écran tactile DS/3DS. Les positions viennent de
// astra_layout (testé pour plusieurs iPhone) ; un doigt peut glisser d'un
// bouton à l'autre comme sur l'édition Android.
// GPL-3.0-or-later.
import UIKit

final class ControlsView: UIView {
    private enum Role: Equatable { case buttons, dpad, stick, cstick, screen }

    private var layout = astra_layout()
    private var controls: [astra_control] = []
    private var roles: [ObjectIdentifier: Role] = [:]
    private var positions: [ObjectIdentifier: CGPoint] = [:]
    private var held = Set<Int32>()
    private var dpadBits: UInt32 = 0
    private var stick = CGPoint.zero
    private var cstick = CGPoint.zero
    private let haptic = UIImpactFeedbackGenerator(style: .light)
    var system = "gb"
    var style = 2              // 0 masquées, 1 discrètes, 2 normales
    var hapticsEnabled = true
    var inputEnabled = true

    override init(frame: CGRect) {
        super.init(frame: frame)
        isMultipleTouchEnabled = true
        isOpaque = false
        backgroundColor = .clear
        contentMode = .redraw
        isAccessibilityElement = true
        accessibilityLabel = "Commandes de jeu tactiles"
    }
    required init?(coder: NSCoder) { fatalError() }

    func update(_ l: astra_layout) {
        releaseAll()
        layout = l
        controls = withUnsafeBytes(of: l.controls) { raw in
            Array(raw.bindMemory(to: astra_control.self).prefix(Int(l.control_count)))
        }
        setNeedsDisplay()
    }

    private var touchScreenRect: CGRect? {
        guard layout.touch_screen >= 0 else { return nil }
        let r = layout.touch_screen == 0 ? layout.screen.0 : layout.screen.1
        return CGRect(x: CGFloat(r.x), y: CGFloat(r.y), width: CGFloat(r.w), height: CGFloat(r.h))
    }

    private func rect(_ c: astra_control) -> CGRect {
        CGRect(x: CGFloat(c.rect.x), y: CGFloat(c.rect.y), width: CGFloat(c.rect.w), height: CGFloat(c.rect.h))
    }

    private func label(_ c: astra_control) -> String {
        var c = c
        return withUnsafePointer(to: &c.label) { $0.withMemoryRebound(to: CChar.self, capacity: 8) { String(cString: $0) } }
    }

    // MARK: Dessin

    override func draw(_ dirty: CGRect) {
        guard style > 0, let ctx = UIGraphicsGetCurrentContext() else { return }
        let over = layout.controls_over_image
        let alpha: CGFloat = (style == 1 ? 0.35 : (over ? 0.6 : 0.92))
        let fill = UIColor(red: 0.153, green: 0.129, blue: 0.153, alpha: alpha)
        let stroke = UIColor(red: 0.404, green: 0.255, blue: 0.298, alpha: alpha)
        let pressed = UIColor(red: 0.808, green: 0.188, blue: 0.290, alpha: min(1, alpha + 0.2))
        let text = UIColor(red: 0.918, green: 0.827, blue: 0.863, alpha: min(1, alpha + 0.25))
        for c in controls {
            let r = rect(c)
            switch Int(c.shape) {
            case Int(ASTRA_SHAPE_DPAD.rawValue):
                drawDpad(r, fill: fill, pressed: pressed, text: text)
            case Int(ASTRA_SHAPE_STICK.rawValue):
                let isC = c.id == ASTRA_CONTROL_CSTICK
                UIColor(red: 0.03, green: 0.035, blue: 0.043, alpha: alpha).setFill()
                UIBezierPath(ovalIn: r).fill()
                stroke.setStroke()
                let ring = UIBezierPath(ovalIn: r.insetBy(dx: 1, dy: 1)); ring.lineWidth = 1.5; ring.stroke()
                let v = isC ? cstick : stick
                let rad = r.width * 0.3
                let knob = CGRect(x: r.midX + v.x * r.width * 0.32 - rad, y: r.midY + v.y * r.height * 0.32 - rad, width: rad * 2, height: rad * 2)
                (isC && system == "gc" ? UIColor(red: 0.698, green: 0.576, blue: 0.278, alpha: min(1, alpha + 0.2))
                                       : UIColor(red: 0.392, green: 0.341, blue: 0.365, alpha: min(1, alpha + 0.2))).setFill()
                UIBezierPath(ovalIn: knob).fill()
                if isC { drawText("C", in: knob, size: min(13, knob.width * 0.5), color: UIColor(white: 0.1, alpha: 1)) }
            default:
                let down = held.contains(c.id)
                let path = Int(c.shape) == Int(ASTRA_SHAPE_ROUND.rawValue)
                    ? UIBezierPath(ovalIn: r) : UIBezierPath(roundedRect: r, cornerRadius: min(12, r.height / 2))
                (down ? pressed : fill).setFill(); path.fill()
                (down ? pressed.withAlphaComponent(1) : stroke).setStroke(); path.lineWidth = 1.2; path.stroke()
                let name = label(c)
                drawText(name, in: r, size: name.count > 2 ? min(11, r.height * 0.36) : min(20, r.height * 0.42), color: text)
            }
        }
        ctx.flush()
    }

    private func drawDpad(_ r: CGRect, fill: UIColor, pressed: UIColor, text: UIColor) {
        let arm = r.width / 2, th = arm * 0.34
        let cx = r.midX, cy = r.midY
        let parts: [(CGRect, UInt32, String)] = [
            (CGRect(x: cx - th, y: cy - arm, width: th * 2, height: arm), 1 << RETRO_DEVICE_ID_JOYPAD_UP, "▲"),
            (CGRect(x: cx - th, y: cy, width: th * 2, height: arm), 1 << RETRO_DEVICE_ID_JOYPAD_DOWN, "▼"),
            (CGRect(x: cx - arm, y: cy - th, width: arm, height: th * 2), 1 << RETRO_DEVICE_ID_JOYPAD_LEFT, "◀"),
            (CGRect(x: cx, y: cy - th, width: arm, height: th * 2), 1 << RETRO_DEVICE_ID_JOYPAD_RIGHT, "▶"),
        ]
        let cross = UIBezierPath(roundedRect: CGRect(x: cx - th, y: cy - arm, width: th * 2, height: arm * 2), cornerRadius: 9)
        cross.append(UIBezierPath(roundedRect: CGRect(x: cx - arm, y: cy - th, width: arm * 2, height: th * 2), cornerRadius: 9))
        fill.setFill(); cross.fill()
        for (part, bit, glyph) in parts {
            if dpadBits & bit != 0 { pressed.setFill(); UIBezierPath(roundedRect: part, cornerRadius: 8).fill() }
            let g = CGRect(x: part.midX - 12, y: part.midY - 12, width: 24, height: 24)
            let shifted = g.offsetBy(dx: (part.midX - cx) * 0.25, dy: (part.midY - cy) * 0.25)
            drawText(glyph, in: shifted, size: 13, color: text)
        }
    }

    private func drawText(_ s: String, in r: CGRect, size: CGFloat, color: UIColor) {
        let attrs: [NSAttributedString.Key: Any] = [.font: UIFont.systemFont(ofSize: max(8, size), weight: .semibold),
                                                    .foregroundColor: color]
        let sz = (s as NSString).size(withAttributes: attrs)
        (s as NSString).draw(at: CGPoint(x: r.midX - sz.width / 2, y: r.midY - sz.height / 2), withAttributes: attrs)
    }

    // MARK: Toucher

    private func role(at p: CGPoint) -> Role? {
        for c in controls {
            let r = rect(c)
            switch c.id {
            case ASTRA_CONTROL_DPAD where r.insetBy(dx: -10, dy: -10).contains(p): return .dpad
            case ASTRA_CONTROL_STICK where r.insetBy(dx: -14, dy: -14).contains(p): return .stick
            case ASTRA_CONTROL_CSTICK where r.insetBy(dx: -10, dy: -10).contains(p): return .cstick
            default: continue
            }
        }
        if button(at: p) != nil { return .buttons }
        if let s = touchScreenRect, s.contains(p) { return .screen }
        return nil
    }

    /// Bouton le plus proche sous le doigt (zone légèrement élargie).
    private func button(at p: CGPoint) -> Int32? {
        var best: (Int32, CGFloat)?
        for c in controls where c.id < 100 {
            let r = rect(c)
            let grown = r.insetBy(dx: -8, dy: -8)
            guard grown.contains(p) else { continue }
            let d = hypot(p.x - r.midX, p.y - r.midY)
            if Int(c.shape) == Int(ASTRA_SHAPE_ROUND.rawValue) && d > r.width / 2 + 10 { continue }
            if best == nil || d < best!.1 { best = (c.id, d) }
        }
        return best?.0
    }

    override func point(inside point: CGPoint, with event: UIEvent?) -> Bool {
        guard inputEnabled else { return false }
        return role(at: point) != nil || !roles.isEmpty
    }

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard inputEnabled else { return }
        for t in touches {
            let p = t.location(in: self)
            guard let r = role(at: p) else { continue }
            // Un seul doigt par croix / stick / écran tactile.
            if r != .buttons, roles.values.contains(r) { continue }
            roles[ObjectIdentifier(t)] = r
            positions[ObjectIdentifier(t)] = p
        }
        apply(event)
    }

    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        for t in touches where roles[ObjectIdentifier(t)] != nil { positions[ObjectIdentifier(t)] = t.location(in: self) }
        apply(event)
    }

    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        for t in touches { end(t) }
        apply(event)
    }

    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        for t in touches { end(t) }
        apply(event)
    }

    private func end(_ t: UITouch) {
        let key = ObjectIdentifier(t)
        switch roles[key] {
        case .dpad?: setDpad(0)
        case .stick?: stick = .zero; astra_input_set_analog(0, 0, 0)
        case .cstick?: cstick = .zero; astra_input_set_analog(1, 0, 0)
        case .screen?: astra_input_set_pointer(0, 0, false)
        default: break
        }
        roles[key] = nil
        positions[key] = nil
    }

    private func apply(_ event: UIEvent?) {
        var now = Set<Int32>()
        var changed = false
        for (key, role) in roles {
            guard let p = positions[key] else { continue }
            switch role {
            case .buttons:
                if let b = button(at: p) { now.insert(b) }
            case .dpad:
                if let c = controls.first(where: { $0.id == ASTRA_CONTROL_DPAD }) {
                    let r = rect(c)
                    let dx = (p.x - r.midX) / (r.width / 2), dy = (p.y - r.midY) / (r.height / 2)
                    var bits: UInt32 = 0
                    if hypot(dx, dy) > 0.22 {
                        let angle = atan2(dy, dx) // 0 = droite, π/2 = bas
                        let octant = Int(((angle + .pi) / (.pi / 4)).rounded()) % 8
                        // 0 gauche, 1 haut-gauche, 2 haut, 3 haut-droite, 4 droite, 5 bas-droite, 6 bas, 7 bas-gauche
                        let map: [UInt32] = [
                            1 << RETRO_DEVICE_ID_JOYPAD_LEFT,
                            (1 << RETRO_DEVICE_ID_JOYPAD_LEFT) | (1 << RETRO_DEVICE_ID_JOYPAD_UP),
                            1 << RETRO_DEVICE_ID_JOYPAD_UP,
                            (1 << RETRO_DEVICE_ID_JOYPAD_UP) | (1 << RETRO_DEVICE_ID_JOYPAD_RIGHT),
                            1 << RETRO_DEVICE_ID_JOYPAD_RIGHT,
                            (1 << RETRO_DEVICE_ID_JOYPAD_RIGHT) | (1 << RETRO_DEVICE_ID_JOYPAD_DOWN),
                            1 << RETRO_DEVICE_ID_JOYPAD_DOWN,
                            (1 << RETRO_DEVICE_ID_JOYPAD_DOWN) | (1 << RETRO_DEVICE_ID_JOYPAD_LEFT),
                        ]
                        bits = map[octant]
                    }
                    if bits != dpadBits { setDpad(bits); changed = true }
                }
            case .stick, .cstick:
                let id = role == .stick ? ASTRA_CONTROL_STICK : ASTRA_CONTROL_CSTICK
                if let c = controls.first(where: { $0.id == id }) {
                    let r = rect(c)
                    var v = CGPoint(x: (p.x - r.midX) / (r.width * 0.38), y: (p.y - r.midY) / (r.height * 0.38))
                    let len = hypot(v.x, v.y)
                    if len > 1 { v = CGPoint(x: v.x / len, y: v.y / len) }
                    if role == .stick { stick = v } else { cstick = v }
                    astra_input_set_analog(role == .stick ? 0 : 1, Int16(v.x * 32767), Int16(v.y * 32767))
                    changed = true
                }
            case .screen:
                var px: Int16 = 0, py: Int16 = 0
                if astra_layout_touch_to_pointer(&layout, Float(p.x), Float(p.y), &px, &py) {
                    astra_input_set_pointer(px, py, true)
                }
            }
        }
        for b in held where !now.contains(b) { astra_input_press(UInt32(b), false); changed = true }
        var newPress = false
        for b in now where !held.contains(b) { astra_input_press(UInt32(b), true); changed = true; newPress = true }
        held = now
        if newPress && hapticsEnabled { haptic.impactOccurred(intensity: 0.7) }
        if changed && style > 0 { setNeedsDisplay() }
    }

    private func setDpad(_ bits: UInt32) {
        let mask: UInt32 = (1 << RETRO_DEVICE_ID_JOYPAD_UP) | (1 << RETRO_DEVICE_ID_JOYPAD_DOWN) |
            (1 << RETRO_DEVICE_ID_JOYPAD_LEFT) | (1 << RETRO_DEVICE_ID_JOYPAD_RIGHT)
        for id in [RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT] {
            let bit = UInt32(1) << UInt32(id)
            if (bits & bit) != (dpadBits & bit) { astra_input_press(UInt32(id), bits & bit != 0) }
        }
        dpadBits = bits & mask
        if bits != 0 && hapticsEnabled { haptic.impactOccurred(intensity: 0.4) }
        setNeedsDisplay()
    }

    func releaseAll() {
        for b in held { astra_input_press(UInt32(b), false) }
        held.removeAll()
        if dpadBits != 0 { setDpad(0) }
        stick = .zero; cstick = .zero
        astra_input_set_analog(0, 0, 0)
        astra_input_set_analog(1, 0, 0)
        astra_input_set_pointer(0, 0, false)
        roles.removeAll()
        positions.removeAll()
        setNeedsDisplay()
    }
}
