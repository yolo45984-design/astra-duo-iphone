// Astra Duo iPhone — manettes Bluetooth / USB (MFi, Xbox, PlayStation, Switch).
// Même correspondance que l'édition Android : boutons selon leur nom,
// L2 / R2 = gâchettes, R1 = Z sur GameCube.
// GPL-3.0-or-later.
import GameController

final class GamepadInput {
    private var mask: UInt32 = 0
    private var observers: [NSObjectProtocol] = []
    var onConnectionChange: ((Bool) -> Void)?
    var onMenu: (() -> Void)?
    var enabled = true { didSet { if !enabled { releaseAll() } } }

    var connected: Bool { GCController.controllers().contains { $0.extendedGamepad != nil } }

    func start() {
        let nc = NotificationCenter.default
        observers.append(nc.addObserver(forName: .GCControllerDidConnect, object: nil, queue: .main) { [weak self] note in
            if let c = note.object as? GCController { self?.attach(c) }
            self?.onConnectionChange?(self?.connected ?? false)
        })
        observers.append(nc.addObserver(forName: .GCControllerDidDisconnect, object: nil, queue: .main) { [weak self] _ in
            self?.releaseAll()
            self?.onConnectionChange?(self?.connected ?? false)
        })
        GCController.controllers().forEach(attach)
        GCController.startWirelessControllerDiscovery(completionHandler: nil)
    }

    func stop() {
        observers.forEach { NotificationCenter.default.removeObserver($0) }
        observers.removeAll()
        GCController.stopWirelessControllerDiscovery()
        for c in GCController.controllers() { c.extendedGamepad?.valueChangedHandler = nil }
        releaseAll()
    }

    private func attach(_ controller: GCController) {
        guard let pad = controller.extendedGamepad else { return }
        pad.valueChangedHandler = { [weak self] pad, element in
            self?.read(pad, changed: element)
        }
        pad.buttonHome?.pressedChangedHandler = { [weak self] _, _, pressed in
            if pressed { self?.onMenu?() }
        }
    }

    private func read(_ p: GCExtendedGamepad, changed: GCControllerElement) {
        guard enabled else { return }
        var m: UInt32 = 0
        func set(_ id: Int32, _ on: Bool) { if on { m |= UInt32(1) << UInt32(id) } }
        set(RETRO_DEVICE_ID_JOYPAD_A, p.buttonA.isPressed)
        set(RETRO_DEVICE_ID_JOYPAD_B, p.buttonB.isPressed)
        set(RETRO_DEVICE_ID_JOYPAD_X, p.buttonX.isPressed)
        set(RETRO_DEVICE_ID_JOYPAD_Y, p.buttonY.isPressed)
        set(RETRO_DEVICE_ID_JOYPAD_L, p.leftShoulder.isPressed)
        set(RETRO_DEVICE_ID_JOYPAD_R, p.rightShoulder.isPressed)
        set(RETRO_DEVICE_ID_JOYPAD_L2, p.leftTrigger.value > 0.5)
        set(RETRO_DEVICE_ID_JOYPAD_R2, p.rightTrigger.value > 0.5)
        set(RETRO_DEVICE_ID_JOYPAD_L3, p.leftThumbstickButton?.isPressed ?? false)
        set(RETRO_DEVICE_ID_JOYPAD_R3, p.rightThumbstickButton?.isPressed ?? false)
        set(RETRO_DEVICE_ID_JOYPAD_START, p.buttonMenu.isPressed)
        set(RETRO_DEVICE_ID_JOYPAD_SELECT, p.buttonOptions?.isPressed ?? false)
        set(RETRO_DEVICE_ID_JOYPAD_UP, p.dpad.up.isPressed)
        set(RETRO_DEVICE_ID_JOYPAD_DOWN, p.dpad.down.isPressed)
        set(RETRO_DEVICE_ID_JOYPAD_LEFT, p.dpad.left.isPressed)
        set(RETRO_DEVICE_ID_JOYPAD_RIGHT, p.dpad.right.isPressed)
        apply(m)
        astra_input_set_analog(0, axis(p.leftThumbstick.xAxis.value), axis(-p.leftThumbstick.yAxis.value))
        astra_input_set_analog(1, axis(p.rightThumbstick.xAxis.value), axis(-p.rightThumbstick.yAxis.value))
    }

    private func axis(_ v: Float) -> Int16 {
        let dead: Float = 0.12
        if abs(v) < dead { return 0 }
        return Int16(max(-1, min(1, v)) * 32767)
    }

    private func apply(_ m: UInt32) {
        let changed = m ^ mask
        guard changed != 0 else { return }
        for id in 0..<16 where changed & (UInt32(1) << UInt32(id)) != 0 {
            astra_input_press(UInt32(id), m & (UInt32(1) << UInt32(id)) != 0)
        }
        mask = m
    }

    func releaseAll() {
        apply(0)
        astra_input_set_analog(0, 0, 0)
        astra_input_set_analog(1, 0, 0)
    }
}
