// Astra Duo iPhone — menu de pause.
// Reprise, sauvegarde rapide, image, écrans, commandes, orientation, vitesse,
// son, compteur d'images et diagnostic. Mêmes couleurs que l'édition Android.
// GPL-3.0-or-later.
import UIKit

final class PauseMenuView: UIView {
    enum Panel { case main, image, screens, controls, error }

    private weak var controller: GameViewController?
    private let card = UIScrollView()
    private let stack = UIStackView()
    private var panel: Panel = .main

    private let accent = UIColor(red: 0.953, green: 0.294, blue: 0.361, alpha: 1)
    private let selectedFill = UIColor(red: 0.647, green: 0.122, blue: 0.196, alpha: 1)
    private let rowFill = UIColor(red: 0.141, green: 0.125, blue: 0.145, alpha: 1)

    init(frame: CGRect, controller: GameViewController) {
        self.controller = controller
        super.init(frame: frame)
        backgroundColor = UIColor(red: 0.035, green: 0.031, blue: 0.043, alpha: 0.78)
        card.backgroundColor = UIColor(red: 0.09, green: 0.078, blue: 0.094, alpha: 1)
        card.layer.cornerRadius = 22
        card.layer.borderWidth = 1
        card.layer.borderColor = UIColor(red: 0.341, green: 0.188, blue: 0.224, alpha: 1).cgColor
        card.alwaysBounceVertical = true
        addSubview(card)
        stack.axis = .vertical
        stack.spacing = 7
        card.addSubview(stack)
        let tap = UITapGestureRecognizer(target: self, action: #selector(backgroundTap(_:)))
        tap.cancelsTouchesInView = false
        addGestureRecognizer(tap)
    }
    required init?(coder: NSCoder) { fatalError() }

    @objc private func backgroundTap(_ g: UITapGestureRecognizer) {
        if !card.frame.contains(g.location(in: self)) && panel != .error { controller?.closeMenu() }
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        let safe = safeAreaInsets
        let width = min(bounds.width - safe.left - safe.right - 32, 470)
        stack.frame.size.width = width - 44
        let fitting = stack.systemLayoutSizeFitting(CGSize(width: width - 44, height: UIView.layoutFittingCompressedSize.height),
                                                    withHorizontalFittingPriority: .required, verticalFittingPriority: .fittingSizeLevel)
        stack.frame = CGRect(x: 22, y: 20, width: width - 44, height: fitting.height)
        let maxH = bounds.height - safe.top - safe.bottom - 24
        let h = min(maxH, fitting.height + 40)
        card.frame = CGRect(x: (bounds.width - width) / 2, y: safe.top + (bounds.height - safe.top - safe.bottom - h) / 2, width: width, height: h)
        card.contentSize = CGSize(width: width, height: fitting.height + 40)
    }

    func show(_ p: Panel) {
        panel = p
        stack.arrangedSubviews.forEach { $0.removeFromSuperview() }
        guard let c = controller else { return }
        let system = c.game.system
        let tagText: String
        switch p {
        case .main: tagText = "EN PAUSE"
        case .image: tagText = "IMAGE"
        case .screens: tagText = "ÉCRANS"
        case .controls: tagText = "COMMANDES"
        case .error: tagText = "OUVERTURE"
        }
        let tag = UILabel()
        tag.text = "ASTRA DUO  /  \(tagText)"
        tag.font = .systemFont(ofSize: 10, weight: .bold)
        tag.textColor = accent
        stack.addArrangedSubview(tag)
        let heading = UILabel()
        heading.numberOfLines = 2
        heading.font = .systemFont(ofSize: 22, weight: .bold)
        heading.textColor = UIColor(red: 0.98, green: 0.957, blue: 0.961, alpha: 1)
        heading.text = p == .main ? c.game.title : p == .image ? "Une image à ta façon." :
            p == .screens ? (CoreCatalog.dual(system) ? "Tes deux écrans, en grand." : "Ton écran, en grand.") :
            p == .controls ? "Commandes à ta main." : "Ouverture impossible"
        stack.addArrangedSubview(heading)
        stack.setCustomSpacing(14, after: heading)

        switch p {
        case .error:
            note(c.failureText ?? "")
            row("Diagnostic", false) { c.showDiagnostic() }
            row("Retour à la bibliothèque", true) { c.quit() }
        case .main:
            if !c.isRunning { note("Le jeu est en cours d'ouverture…") }
            if c.compatibilityMode { note("Mode de compatibilité GameCube actif pour ce lancement (sans reprise automatique).") }
            if system == "3ds" { note("Mode 3DS : \(c.game.threeDSMode == "original" ? "3DS d'origine · essai" : c.game.threeDSMode == "original_cpu" ? "3DS d'origine · shaders CPU" : "standard"). Change-le dans la bibliothèque → ⋯.") }
            row("▶  Reprendre la partie", true) { c.closeMenu() }
            if c.isRunning {
                row("Sauvegarde rapide", false) { c.quickSave() }
                row("Charger la sauvegarde rapide", false) { c.quickLoad() }
                let res = (system == "3ds" || system == "gc") ? " · ×\(c.gamePrefs.resolution)" : ""
                row("Image · \(c.gamePrefs.smooth ? "Douce" : "Nette")\(res)", false) { [weak self] in self?.show(.image) }
                row(CoreCatalog.dual(system) ? "Écrans, taille et orientation" : "Taille de l'image et orientation", false) { [weak self] in self?.show(.screens) }
                row("Commandes tactiles et vibrations", false) { [weak self] in self?.show(.controls) }
                if system != "gc" {
                    row("Vitesse : \(c.isFastForward ? "×2" : "normale")", c.isFastForward) { [weak self] in c.toggleFastForward(); self?.show(.main) }
                }
                row("Son : \(GamePrefs.audio ? "activé" : "coupé")", false) { [weak self] in c.toggleAudio(); self?.show(.main) }
                row("Compteur d'images : \(GamePrefs.showFPS ? "affiché" : "masqué")", false) { [weak self] in c.toggleFPS(); self?.show(.main) }
                row("Redémarrer le jeu", false) { c.resetGame() }
                row("Diagnostic", false) { c.showDiagnostic() }
            }
            row("Retour à la bibliothèque", false) { c.quit() }
        case .image:
            note("Les réglages sont mémorisés pour ce jeu.")
            let smooth = c.gamePrefs.smooth
            row((!smooth ? "●  " : "○  ") + "Nette · pixels précis", !smooth) { [weak self] in c.setSmooth(false); self?.show(.image) }
            row((smooth ? "●  " : "○  ") + "Douce · image lissée", smooth) { [weak self] in c.setSmooth(true); self?.show(.image) }
            if system == "3ds" || system == "gc" {
                note("Résolution \(system == "3ds" ? "3DS" : "GameCube") · si un jeu ralentit, choisis ×1. Un changement peut demander de relancer le jeu.")
                let labels = ["×1 · priorité à la fluidité", "×2 · image plus fine", "×3 · détails renforcés"]
                for n in 1...3 {
                    let on = c.gamePrefs.resolution == n
                    row((on ? "●  " : "○  ") + labels[n - 1], on) { [weak self] in c.setResolution(n); self?.show(.image) }
                }
            }
            if system == "gc" {
                let wide = c.gamePrefs.widescreen
                row("Format : \(wide ? "16:9 · écran large (essai)" : "4:3 · d'origine")", wide) { [weak self] in c.setWidescreen(!wide); self?.show(.image) }
            }
            row("‹  Retour au menu", false) { [weak self] in self?.show(.main) }
            row("Reprendre la partie", true) { c.closeMenu() }
        case .screens:
            if CoreCatalog.dual(system) {
                let mode = c.gamePrefs.screenMode
                let options: [(Int, String)] = [(-1, "Automatique · superposés en portrait, grand écran en paysage"),
                                                (0, "Superposés · façon console"), (1, "Côte à côte"),
                                                (2, "Écran du haut agrandi"), (3, "Écran tactile agrandi")]
                for (value, label) in options {
                    row((mode == value ? "●  " : "○  ") + label, mode == value) { [weak self] in c.setScreenMode(value); self?.show(.screens) }
                }
            } else {
                note(system == "gc" ? "Stick gauche, stick C, A/B/X/Y, L/R, L½/R½ et Z. Avec une manette : L2/R2 = gâchettes, R1 = Z." :
                        "L'image garde les proportions de ta console, à la plus grande taille possible.")
            }
            note("Taille de l'image")
            let scale = c.gamePrefs.imageScale
            for (value, label) in [(Float(1.0), "Maximale"), (Float(0.9), "Grande · 90 %"), (Float(0.8), "Moyenne · 80 %")] {
                let on = abs(scale - value) < 0.01
                row((on ? "●  " : "○  ") + label, on) { [weak self] in c.setImageScale(value); self?.show(.screens) }
            }
            note("Orientation")
            for (value, label) in [("auto", "Automatique"), ("landscape", "Paysage"), ("portrait", "Portrait")] {
                let on = GamePrefs.orientation == value
                row((on ? "●  " : "○  ") + label, on) { [weak self] in c.setOrientation(value); self?.show(.screens) }
            }
            row("‹  Retour au menu", false) { [weak self] in self?.show(.main) }
            row("Reprendre la partie", true) { c.closeMenu() }
        case .controls:
            let style = GamePrefs.controlsStyle
            for (value, label) in [(2, "Normales"), (1, "Discrètes · plus transparentes"), (0, "Masquées · manette uniquement")] {
                row((style == value ? "●  " : "○  ") + label, style == value) { [weak self] in c.setControlsStyle(value); self?.show(.controls) }
            }
            note("En paysage, les commandes peuvent passer par-dessus l'image pour la garder la plus grande possible. L'écran tactile n'est jamais recouvert.")
            let over = GamePrefs.controlsOverlay
            row("Paysage : \(over ? "image maximale, commandes par-dessus" : "commandes à côté de l'image")", over) { [weak self] in c.setControlsOverlay(!over); self?.show(.controls) }
            row("Vibrations : \(GamePrefs.haptics ? "activées" : "coupées")", false) { [weak self] in c.setHaptics(!GamePrefs.haptics); self?.show(.controls) }
            note("Une manette Bluetooth ou USB masque automatiquement les commandes tactiles. Bouton Accueil de la manette : ce menu.")
            row("‹  Retour au menu", false) { [weak self] in self?.show(.main) }
            row("Reprendre la partie", true) { c.closeMenu() }
        }
        setNeedsLayout()
        layoutIfNeeded()
        card.setContentOffset(.zero, animated: false)
    }

    private func note(_ text: String) {
        let l = UILabel()
        l.numberOfLines = 0
        l.text = text
        l.font = .systemFont(ofSize: 12.5)
        l.textColor = UIColor(red: 0.706, green: 0.624, blue: 0.647, alpha: 1)
        stack.addArrangedSubview(l)
        stack.setCustomSpacing(10, after: l)
    }

    private func row(_ title: String, _ selected: Bool, _ action: @escaping () -> Void) {
        var config = UIButton.Configuration.filled()
        config.title = title
        config.baseBackgroundColor = selected ? selectedFill : rowFill
        config.baseForegroundColor = selected ? UIColor(red: 1, green: 0.96, blue: 0.965, alpha: 1)
                                              : UIColor(red: 0.882, green: 0.812, blue: 0.831, alpha: 1)
        config.titleAlignment = .leading
        config.contentInsets = NSDirectionalEdgeInsets(top: 13, leading: 15, bottom: 13, trailing: 15)
        config.background.cornerRadius = 11
        config.background.strokeColor = selected ? UIColor(red: 0.898, green: 0.271, blue: 0.349, alpha: 1)
                                                 : UIColor(red: 0.22, green: 0.188, blue: 0.22, alpha: 1)
        config.background.strokeWidth = 1
        config.titleTextAttributesTransformer = UIConfigurationTextAttributesTransformer { attrs in
            var a = attrs
            a.font = UIFont.systemFont(ofSize: 14, weight: selected ? .semibold : .regular)
            return a
        }
        let b = UIButton(configuration: config, primaryAction: UIAction { _ in action() })
        b.contentHorizontalAlignment = .leading
        b.heightAnchor.constraint(greaterThanOrEqualToConstant: 48).isActive = true
        stack.addArrangedSubview(b)
    }
}
