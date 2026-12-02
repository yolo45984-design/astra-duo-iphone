// Astra Duo iPhone — écran de jeu.
// Écrans agrandis (pleine largeur en portrait, pleine hauteur en paysage),
// commandes tactiles, manettes, menu de pause, reprise automatique.
// GPL-3.0-or-later.
import UIKit

final class MetalHostView: UIView {
    override class var layerClass: AnyClass { CAMetalLayer.self }
    var metalLayer: CAMetalLayer { layer as! CAMetalLayer }
}

final class GameViewController: UIViewController, AstraEmulatorDelegate {
    let game: Game
    private let resume: Bool
    private let compatibility: Bool
    private let prefs: GamePrefs
    private let host = MetalHostView()
    private let controls = ControlsView()
    private let menuButton = UIButton(type: .system)
    private let status = UILabel()
    private let fpsLabel = UILabel()
    private let toast = UILabel()
    private var menu: PauseMenuView?
    private var emulator: AstraEmulator?
    private let gamepad = GamepadInput()
    private var started = false
    private var failed: String?
    private var closing = false
    private var fastForward = false
    private var observers: [NSObjectProtocol] = []
    private var lastLayoutKey = ""

    init(game: Game, resume: Bool, compatibility: Bool) {
        self.game = game
        self.resume = resume
        self.compatibility = compatibility
        self.prefs = GamePrefs(id: game.id)
        super.init(nibName: nil, bundle: nil)
    }
    required init?(coder: NSCoder) { fatalError() }

    override var prefersStatusBarHidden: Bool { true }
    override var prefersHomeIndicatorAutoHidden: Bool { true }
    override var preferredScreenEdgesDeferringSystemGestures: UIRectEdge { .all }
    override var supportedInterfaceOrientations: UIInterfaceOrientationMask { Self.mask(GamePrefs.orientation) }

    static func mask(_ o: String) -> UIInterfaceOrientationMask {
        switch o {
        case "landscape": return .landscape
        case "portrait": return .portrait
        default: return .allButUpsideDown
        }
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = UIColor(red: 0.035, green: 0.035, blue: 0.043, alpha: 1)
        host.frame = view.bounds
        host.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        host.metalLayer.contentsScale = traitCollection.displayScale
        view.addSubview(host)

        controls.frame = view.bounds
        controls.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        controls.system = game.system
        controls.style = GamePrefs.controlsStyle
        controls.hapticsEnabled = GamePrefs.haptics
        controls.inputEnabled = false
        view.addSubview(controls)

        var config = UIButton.Configuration.filled()
        config.image = UIImage(systemName: "line.3.horizontal", withConfiguration: UIImage.SymbolConfiguration(pointSize: 15, weight: .semibold))
        config.baseBackgroundColor = UIColor(red: 0.09, green: 0.078, blue: 0.094, alpha: 0.72)
        config.baseForegroundColor = UIColor(red: 0.96, green: 0.86, blue: 0.88, alpha: 1)
        config.cornerStyle = .capsule
        menuButton.configuration = config
        menuButton.accessibilityLabel = "Menu de pause"
        menuButton.addAction(UIAction { [weak self] _ in self?.openMenu() }, for: .touchUpInside)
        view.addSubview(menuButton)

        status.text = "Ouverture de \(game.title)…" + (CoreCatalog.usesHardware(game.system)
            ? "\nLa première ouverture prépare les shaders : elle peut prendre un moment." : "")
        status.numberOfLines = 0
        status.textAlignment = .center
        status.textColor = UIColor(red: 0.88, green: 0.77, blue: 0.79, alpha: 1)
        status.font = .systemFont(ofSize: 15, weight: .medium)
        view.addSubview(status)

        fpsLabel.font = .monospacedDigitSystemFont(ofSize: 12, weight: .semibold)
        fpsLabel.textColor = UIColor(red: 1, green: 0.85, blue: 0.4, alpha: 1)
        fpsLabel.backgroundColor = UIColor(white: 0, alpha: 0.45)
        fpsLabel.textAlignment = .center
        fpsLabel.layer.cornerRadius = 6
        fpsLabel.clipsToBounds = true
        fpsLabel.isHidden = !GamePrefs.showFPS
        view.addSubview(fpsLabel)

        toast.numberOfLines = 0
        toast.textAlignment = .center
        toast.font = .systemFont(ofSize: 13, weight: .medium)
        toast.textColor = .white
        toast.backgroundColor = UIColor(red: 0.12, green: 0.1, blue: 0.12, alpha: 0.92)
        toast.layer.cornerRadius = 12
        toast.clipsToBounds = true
        toast.alpha = 0
        view.addSubview(toast)

        gamepad.onConnectionChange = { [weak self] _ in self?.view.setNeedsLayout() }
        gamepad.onMenu = { [weak self] in self?.openMenu() }
        gamepad.start()

        let nc = NotificationCenter.default
        // Pause dès que l'app passe au second plan (Centre de contrôle, appel, arrière-plan).
        // Les moteurs Vulkan (GameCube, 3DS) enregistrent leur reprise tant que le GPU est encore
        // autorisé ; les moteurs logiciels l'enregistrent seulement en arrière-plan réel.
        observers.append(nc.addObserver(forName: UIApplication.willResignActiveNotification, object: nil, queue: .main) { [weak self] _ in
            self?.enterBackground(saveState: CoreCatalog.usesHardware(self?.game.system ?? ""))
        })
        observers.append(nc.addObserver(forName: UIApplication.didEnterBackgroundNotification, object: nil, queue: .main) { [weak self] _ in
            guard let self = self, !CoreCatalog.usesHardware(self.game.system) else { return }
            self.enterBackground(saveState: true)
        })
        observers.append(nc.addObserver(forName: UIApplication.didBecomeActiveNotification, object: nil, queue: .main) { [weak self] _ in
            guard let self = self, self.started, self.menu == nil, self.failed == nil else { return }
            self.emulator?.resume()
        })
    }

    override func viewDidAppear(_ animated: Bool) {
        super.viewDidAppear(animated)
        applyOrientation()
        if emulator == nil { startEmulator() }
    }

    deinit {
        observers.forEach { NotificationCenter.default.removeObserver($0) }
    }

    // MARK: Disposition

    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        let size = view.bounds.size
        let safe = view.safeAreaInsets
        let showControls = GamePrefs.controlsStyle > 0 && !gamepad.connected
        var params = astra_layout_params()
        params.width = Float(size.width)
        params.height = Float(size.height)
        params.safe_top = Float(safe.top)
        params.safe_bottom = Float(safe.bottom)
        params.safe_left = Float(safe.left)
        params.safe_right = Float(safe.right)
        params.screen_mode = Int32(prefs.screenMode)
        params.aspect = CoreCatalog.aspect(game.system, widescreen: prefs.widescreen)
        params.image_scale = prefs.imageScale
        params.show_controls = showControls
        params.overlay_controls = GamePrefs.controlsOverlay
        var layout = astra_layout()
        game.system.withCString { sys in
            params.system = sys
            astra_layout_compute(&params, &layout)
        }
        let key = "\(size)|\(safe)|\(showControls)|\(prefs.screenMode)|\(prefs.imageScale)|\(GamePrefs.controlsOverlay)|\(GamePrefs.controlsStyle)|\(prefs.widescreen)"
        if key != lastLayoutKey {
            lastLayoutKey = key
            controls.style = showControls ? GamePrefs.controlsStyle : 0
            controls.update(layout)
        }
        host.metalLayer.contentsScale = traitCollection.displayScale
        emulator?.update(layout: &layout, viewSize: size, scale: traitCollection.displayScale)
        let m = layout.menu_button
        menuButton.frame = CGRect(x: CGFloat(m.x), y: CGFloat(m.y), width: CGFloat(m.w), height: CGFloat(m.h))
        let s0 = layout.screen.0
        let screen0 = CGRect(x: CGFloat(s0.x), y: CGFloat(s0.y), width: CGFloat(s0.w), height: CGFloat(s0.h))
        status.frame = screen0.insetBy(dx: 16, dy: 8)
        fpsLabel.frame = CGRect(x: screen0.minX + 6, y: screen0.minY + 6, width: 64, height: 20)
        let tw = min(size.width - 40, 380)
        toast.frame = CGRect(x: (size.width - tw) / 2, y: size.height - safe.bottom - 120, width: tw, height: 0)
        menu?.frame = view.bounds
    }

    private func applyOrientation() {
        AppDelegate.orientationLock = Self.mask(GamePrefs.orientation)
        setNeedsUpdateOfSupportedInterfaceOrientations()
        view.window?.windowScene?.requestGeometryUpdate(.iOS(interfaceOrientations: AppDelegate.orientationLock)) { _ in }
    }

    // MARK: Moteur

    private func startEmulator() {
        guard let core = CoreCatalog.corePath(for: game.system) else {
            showFailure("Le moteur \(CoreCatalog.framework(for: game.system)) est absent de cette installation. Recompile l'application avec le script fetch-cores.sh.")
            return
        }
        let saveDir = Paths.saveDirectory(game.id)
        let ns = CoreCatalog.stateNamespace(game)
        let stateDir = Paths.states.appendingPathComponent(game.id, isDirectory: true)
            .appendingPathComponent(ns.isEmpty ? "standard" : ns, isDirectory: true)
        let fm = FileManager.default
        try? fm.createDirectory(at: saveDir, withIntermediateDirectories: true)
        try? fm.createDirectory(at: stateDir, withIntermediateDirectories: true)

        let config = AstraSessionConfig()
        config.corePath = core
        config.romPath = game.fileURL.path
        config.systemDirectory = Paths.coreSystem.path
        config.saveDirectory = saveDir.path
        config.stateDirectory = stateDir.path
        config.logPath = Paths.logs.appendingPathComponent("moteur.log").path
        config.system = game.system
        config.options = CoreCatalog.options(for: game, prefs: prefs, compatibility: compatibility)
        config.resume = resume
        config.autoSaveAllowed = !compatibility
        config.hardwareRendering = CoreCatalog.usesHardware(game.system)

        let emu = AstraEmulator(config: config, layer: host.metalLayer)
        emu.delegate = self
        emu.setVolume(GamePrefs.audio ? 1 : 0)
        emu.setSmoothFilter(prefs.smooth)
        emulator = emu
        view.setNeedsLayout()
        view.layoutIfNeeded()
        // La base Dolphin (2 600 fichiers) s'installe au premier lancement GameCube : hors du fil principal.
        let game = self.game
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            SystemFiles.prepare(for: game, saveDirectory: saveDir)
            DispatchQueue.main.async {
                guard let self = self, !self.closing else { return }
                emu.start()
            }
        }
    }

    func emulatorDidStart() {
        started = true
        status.isHidden = true
        controls.inputEnabled = true
        if menu != nil { emulator?.pause() }
        if UIApplication.shared.applicationState != .active { emulator?.pause() }
    }

    func emulatorDidFail(message: String) {
        showFailure(message)
    }

    func emulatorShow(message: String) {
        showToast(message)
    }

    func emulatorDidUpdate(fps: Double) {
        fpsLabel.text = String(format: "%.0f i/s", fps)
    }

    private func showFailure(_ message: String) {
        let hint: String
        switch game.system {
        case "3ds": hint = "Vérifie que le jeu est complet et déchiffré (.3ds, .cci, .cxi ou .3dsx)."
        case "gc": hint = "Vérifie que le disque GameCube est complet (.iso, .gcm, .rvz, .gcz, .ciso ou .dol). Essaie « Démarrer en compatibilité »."
        case "ds": hint = "Vérifie que le fichier .nds est complet."
        default: hint = "Vérifie que le fichier .gb, .gbc ou .gba est complet."
        }
        failed = hint + "\n\n" + message
        status.isHidden = true
        controls.inputEnabled = false
        writeDiagnostic()
        openMenu(panel: .error)
    }

    private func showToast(_ text: String) {
        toast.text = "  \(text)  "
        let size = toast.sizeThatFits(CGSize(width: toast.frame.width - 16, height: 200))
        toast.frame.size.height = size.height + 18
        toast.frame.origin.y = view.bounds.height - view.safeAreaInsets.bottom - toast.frame.height - 24
        UIView.animate(withDuration: 0.2) { self.toast.alpha = 1 }
        UIView.animate(withDuration: 0.3, delay: 4, options: []) { self.toast.alpha = 0 }
    }

    private func enterBackground(saveState: Bool) {
        guard let emu = emulator, started, !closing else { return }
        controls.releaseAll()
        gamepad.releaseAll()
        emu.pauseAndWait()
        if saveState {
            let task = UIApplication.shared.beginBackgroundTask(withName: "Astra · reprise")
            emu.saveBackgroundState()
            UIApplication.shared.endBackgroundTask(task)
        }
    }

    private func writeDiagnostic() {
        var text = "Astra Duo iPhone · \(game.title) (\(Systems.name(game.system)))\n"
        text += "Lancement : \(resume ? "avec reprise" : "sans reprise")\(compatibility ? " · mode compatibilité" : "")\n"
        if let f = failed { text += "Erreur : \(f)\n" }
        if let emu = emulator { text += "\n" + emu.diagnostic() }
        if let log = try? String(contentsOf: Paths.logs.appendingPathComponent("moteur.log"), encoding: .utf8) {
            text += "\n\nJournal du moteur (fin) :\n" + String(log.suffix(6000))
        }
        try? text.write(to: Paths.logs.appendingPathComponent("derniere-session.txt"), atomically: true, encoding: .utf8)
    }

    func quit() {
        guard !closing else { return }
        closing = true
        controls.releaseAll()
        gamepad.stop()
        menu?.isUserInteractionEnabled = false
        let finish: () -> Void = { [weak self] in
            guard let self = self else { return }
            self.writeDiagnostic()
            // Le menu retient le contrôleur par ses actions : on le retire pour libérer la session.
            self.menu?.removeFromSuperview()
            self.menu = nil
            AppDelegate.orientationLock = .allButUpsideDown
            self.presentingViewController?.dismiss(animated: true) {
                LibraryStore.shared.onChange?()
            }
        }
        if let emu = emulator { emu.resume(); emu.stop(completion: finish) } else { finish() }
    }

    // MARK: Menu

    func openMenu(panel: PauseMenuView.Panel = .main) {
        guard !closing else { return }
        controls.releaseAll()
        gamepad.releaseAll()
        gamepad.enabled = false
        emulator?.pause()
        if menu == nil {
            let m = PauseMenuView(frame: view.bounds, controller: self)
            m.autoresizingMask = [.flexibleWidth, .flexibleHeight]
            view.addSubview(m)
            menu = m
        }
        menu?.show(panel)
    }

    func closeMenu() {
        guard failed == nil, !closing else { return }
        menu?.removeFromSuperview()
        menu = nil
        gamepad.enabled = true
        if started { emulator?.resume() }
    }

    // Actions appelées par le menu.
    var isRunning: Bool { started && failed == nil }
    var failureText: String? { failed }
    var gamePrefs: GamePrefs { prefs }
    var compatibilityMode: Bool { compatibility }
    var isFastForward: Bool { fastForward }

    func quickSave() {
        emulator?.saveState(named: "quick") { [weak self] ok in
            self?.showToast(ok ? "Sauvegarde rapide enregistrée." : "Sauvegarde rapide impossible pour ce jeu.")
        }
    }

    func quickLoad() {
        emulator?.loadState(named: "quick") { [weak self] ok in
            self?.showToast(ok ? "Sauvegarde rapide chargée." : "Aucune sauvegarde rapide pour ce jeu.")
            if ok { self?.closeMenu() }
        }
    }

    func setSmooth(_ smooth: Bool) {
        prefs.smooth = smooth
        emulator?.setSmoothFilter(smooth)
    }

    func setResolution(_ value: Int) {
        prefs.resolution = value
        let key = game.system == "3ds" ? "citra_resolution_factor" : "dolphin_efb_scale"
        emulator?.setOption(key, value: "\(value)")
    }

    func setWidescreen(_ on: Bool) {
        prefs.widescreen = on
        emulator?.setOption("dolphin_widescreen_hack", value: on ? "enabled" : "disabled")
        emulator?.setOption("dolphin_aspect_ratio", value: on ? "1" : "2")
        relayout()
    }

    func setScreenMode(_ mode: Int) { prefs.screenMode = mode; relayout() }
    func setImageScale(_ s: Float) { prefs.imageScale = s; relayout() }
    func setControlsStyle(_ s: Int) { GamePrefs.controlsStyle = s; relayout() }
    func setControlsOverlay(_ on: Bool) { GamePrefs.controlsOverlay = on; relayout() }
    func setHaptics(_ on: Bool) { GamePrefs.haptics = on; controls.hapticsEnabled = on }

    func setOrientation(_ o: String) {
        GamePrefs.orientation = o
        applyOrientation()
    }

    func toggleFastForward() {
        fastForward.toggle()
        emulator?.setFastForward(fastForward)
    }

    func toggleAudio() {
        GamePrefs.audio.toggle()
        emulator?.setVolume(GamePrefs.audio ? 1 : 0)
    }

    func toggleFPS() {
        GamePrefs.showFPS.toggle()
        fpsLabel.isHidden = !GamePrefs.showFPS
    }

    func resetGame() {
        emulator?.resetGame()
        closeMenu()
    }

    func showDiagnostic() {
        writeDiagnostic()
        let text = (try? String(contentsOf: Paths.logs.appendingPathComponent("derniere-session.txt"), encoding: .utf8)) ?? ""
        present(UINavigationController(rootViewController: TextViewController(title: "Diagnostic", text: text)), animated: true)
    }

    private func relayout() {
        lastLayoutKey = ""
        view.setNeedsLayout()
        view.layoutIfNeeded()
    }
}

/// Fichiers système facultatifs remis aux moteurs avant le lancement.
enum SystemFiles {
    static func prepare(for game: Game, saveDirectory: URL) {
        let fm = FileManager.default
        // Fichiers déposés dans Fichiers › Astra Duo › Système.
        for name in ["bios7.bin", "bios9.bin", "firmware.bin", "gb_bios.bin", "gbc_bios.bin", "gba_bios.bin"] {
            let src = Paths.system.appendingPathComponent(name)
            let dst = Paths.coreSystem.appendingPathComponent(name)
            if fm.fileExists(atPath: src.path) && !fm.contentsEqual(atPath: src.path, andPath: dst.path) {
                try? fm.removeItem(at: dst)
                try? fm.copyItem(at: src, to: dst)
            }
        }
        if game.system == "3ds" {
            let sysdata = saveDirectory.appendingPathComponent("Azahar/sysdata", isDirectory: true)
            try? fm.createDirectory(at: sysdata, withIntermediateDirectories: true)
            for name in ["aes_keys.txt", "seeddb.bin", "dspfirm.cdc"] {
                let src = Paths.system.appendingPathComponent(name)
                if fm.fileExists(atPath: src.path) {
                    let dst = sysdata.appendingPathComponent(name)
                    try? fm.removeItem(at: dst)
                    try? fm.copyItem(at: src, to: dst)
                }
            }
        }
        if game.system == "gc" { DolphinSys.prepare() }
    }
}
