// Astra Duo iPhone — bibliothèque (interface web locale) et pont natif.
// La même interface que l'édition Android, chargée depuis l'application et
// servie par le schéma astra:// (jaquettes comprises).
// GPL-3.0-or-later.
import PhotosUI
import UIKit
import UniformTypeIdentifiers
import WebKit

final class LibraryViewController: UIViewController, WKScriptMessageHandler, WKNavigationDelegate,
                                   UIDocumentPickerDelegate, PHPickerViewControllerDelegate {
    private var web: WKWebView!
    private let store = LibraryStore.shared
    private let work = DispatchQueue(label: "astra.import", qos: .userInitiated)
    private var pickerPurpose = "import"
    private var coverTarget: String?
    private var pageReady = false

    override var preferredStatusBarStyle: UIStatusBarStyle { .lightContent }
    override var supportedInterfaceOrientations: UIInterfaceOrientationMask { .allButUpsideDown }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = UIColor(red: 0.047, green: 0.043, blue: 0.055, alpha: 1)
        let config = WKWebViewConfiguration()
        config.setURLSchemeHandler(AstraSchemeHandler(), forURLScheme: "astra")
        let bridge = """
        window.Astra={post:function(a,p){window.webkit.messageHandlers.astra.postMessage({action:a,payload:p||'{}'});}};
        """
        config.userContentController.addUserScript(WKUserScript(source: bridge, injectionTime: .atDocumentStart, forMainFrameOnly: true))
        config.userContentController.add(WeakMessageHandler(self), name: "astra")
        web = WKWebView(frame: view.bounds, configuration: config)
        web.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        web.isOpaque = false
        web.backgroundColor = view.backgroundColor
        web.scrollView.backgroundColor = view.backgroundColor
        web.scrollView.contentInsetAdjustmentBehavior = .never
        web.scrollView.bounces = true
        web.navigationDelegate = self
        view.addSubview(web)
        web.load(URLRequest(url: URL(string: "astra://app/index.html")!))
        store.onChange = { [weak self] in self?.publish() }
    }

    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        if let screen = view.window?.windowScene?.screen { UIScreenSize.points = screen.bounds.size }
    }

    func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
        pageReady = true
        publish()
        scanInbox()
    }

    /// Les liens externes (sources, licences) s'ouvrent dans Safari.
    func webView(_ webView: WKWebView, decidePolicyFor navigationAction: WKNavigationAction) async -> WKNavigationActionPolicy {
        if let url = navigationAction.request.url, url.scheme == "https" {
            _ = await UIApplication.shared.open(url)
            return .cancel
        }
        return .allow
    }

    // MARK: Vers la page

    func publish() {
        guard pageReady else { return }
        web.evaluateJavaScript("window.receiveLibrary&&window.receiveLibrary(\(store.json()))")
    }

    func notice(_ text: String) {
        guard pageReady, let data = try? JSONSerialization.data(withJSONObject: [text]),
              let json = String(data: data, encoding: .utf8) else { return }
        web.evaluateJavaScript("window.notice&&window.notice(\(json)[0])")
    }

    func progress(_ text: String) {
        guard pageReady, let data = try? JSONSerialization.data(withJSONObject: [text]),
              let json = String(data: data, encoding: .utf8) else { return }
        web.evaluateJavaScript("window.importProgress&&window.importProgress(\(json)[0])")
    }

    // MARK: Depuis la page

    func userContentController(_ controller: WKUserContentController, didReceive message: WKScriptMessage) {
        guard let body = message.body as? [String: Any], let action = body["action"] as? String else { return }
        var payload: [String: Any] = [:]
        if let text = body["payload"] as? String, let data = text.data(using: .utf8),
           let obj = try? JSONSerialization.jsonObject(with: data) as? [String: Any] { payload = obj }
        let id = payload["id"] as? String ?? ""
        switch action {
        case "import": pick(purpose: "import")
        case "bios": pick(purpose: "bios")
        case "play": play(id: id, resume: payload["resume"] as? Bool ?? true,
                          compatibility: payload["gcCompatibility"] as? Bool ?? false)
        case "favorite": store.update(id) { $0.favorite.toggle() }
        case "rename":
            let title = (payload["title"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            if !title.isEmpty { store.update(id) { $0.title = String(title.prefix(140)) } }
        case "remove": confirmRemove(id)
        case "cover": pickCover(id)
        case "covers": searchCovers(all: true)
        case "export": exportSaves()
        case "about": showText(title: "Moteurs, licences et sources", text: Licences.text)
        case "importReport": showText(title: "Dernier compte rendu d'import", text: store.lastImportReport)
        case "gcReport", "sessionReport":
            let text = (try? String(contentsOf: Paths.logs.appendingPathComponent("derniere-session.txt"), encoding: .utf8))
                ?? "Aucune partie lancée depuis l'installation."
            showText(title: "Diagnostic de la dernière partie", text: text)
        case "jitHelp": showText(title: "Activer le JIT (GameCube plus rapide)", text: Licences.jitHelp)
        case "threeDSMode": chooseThreeDSMode(id)
        default: break
        }
    }

    // MARK: Import

    private func pick(purpose: String) {
        pickerPurpose = purpose
        let picker = UIDocumentPickerViewController(forOpeningContentTypes: [.item], asCopy: true)
        picker.allowsMultipleSelection = true
        picker.delegate = self
        present(picker, animated: true)
    }

    func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        if pickerPurpose == "bios" { importSystemFiles(urls); return }
        runImport(urls, move: true)
    }

    func importExternal(urls: [URL]) {
        runImport(urls, move: false)
    }

    /// Fichiers déposés dans « À importer » avec l'app Fichiers.
    func scanInbox() {
        guard !store.busy else { return }
        let items = (try? FileManager.default.contentsOfDirectory(at: Paths.inbox, includingPropertiesForKeys: nil)) ?? []
        let files = items.filter { !$0.lastPathComponent.hasPrefix(".") && $0.lastPathComponent != "Lisez-moi.txt" }
        if !files.isEmpty { runImport(files, move: true) }
    }

    private func runImport(_ urls: [URL], move: Bool) {
        guard !urls.isEmpty else { return }
        store.busy = true
        publish()
        let importer = Importer()
        importer.progress = { [weak self] text in DispatchQueue.main.async { self?.progress(text) } }
        work.async { [weak self] in
            let (outcome, games) = importer.importFiles(urls, move: move)
            DispatchQueue.main.async {
                guard let self = self else { return }
                for g in games { self.store.add(g) }
                self.store.busy = false
                self.store.setReport(outcome.report)
                self.progress("")
                self.publish()
                self.notice(outcome.summary + (outcome.refused.isEmpty ? "" : " · Réglages › Dernier compte rendu d'import"))
                if !games.isEmpty { self.searchCovers(all: false, only: Set(games.map { $0.id })) }
            }
        }
    }

    private func importSystemFiles(_ urls: [URL]) {
        let accepted = ["bios7.bin", "bios9.bin", "firmware.bin", "gb_bios.bin", "gbc_bios.bin", "gba_bios.bin",
                        "aes_keys.txt", "seeddb.bin", "dspfirm.cdc"]
        var copied: [String] = [], ignored: [String] = []
        for url in urls {
            let name = url.lastPathComponent
            let lower = name.lowercased()
            guard accepted.contains(lower) else { ignored.append(name); continue }
            for dir in [Paths.system, Paths.coreSystem] {
                let dest = dir.appendingPathComponent(lower)
                try? FileManager.default.removeItem(at: dest)
                try? FileManager.default.copyItem(at: url, to: dest)
            }
            copied.append(lower)
        }
        var text = copied.isEmpty ? "Aucun fichier système reconnu." : "Importé : " + copied.joined(separator: ", ")
        if !ignored.isEmpty { text += " · Ignoré (nom non reconnu) : " + ignored.joined(separator: ", ") }
        notice(text)
    }

    // MARK: Jaquettes

    private func searchCovers(all: Bool, only: Set<String>? = nil) {
        let targets = store.games.filter { g in
            guard g.cover == nil else { return false }
            if let only = only { return only.contains(g.id) }
            return all
        }
        guard !targets.isEmpty else { if all { notice("Toutes les jaquettes disponibles sont déjà là.") }; return }
        if all { notice("Recherche de \(targets.count) jaquette\(targets.count > 1 ? "s" : "")…") }
        Task {
            var found = 0
            for g in targets {
                if let rel = await CoverCatalog.shared.download(for: g) {
                    found += 1
                    await MainActor.run {
                        self.store.update(g.id) {
                            $0.cover = rel + "?t=\(Int(Date().timeIntervalSince1970))"
                            $0.coverKind = "auto"
                        }
                    }
                } else {
                    await MainActor.run { self.store.update(g.id) { $0.coverCheckedAt = Date().timeIntervalSince1970 * 1000 } }
                }
            }
            if all { await MainActor.run { self.notice("\(found) jaquette\(found > 1 ? "s" : "") trouvée\(found > 1 ? "s" : "").") } }
        }
    }

    private func pickCover(_ id: String) {
        coverTarget = id
        var config = PHPickerConfiguration()
        config.filter = .images
        config.selectionLimit = 1
        let picker = PHPickerViewController(configuration: config)
        picker.delegate = self
        present(picker, animated: true)
    }

    func picker(_ picker: PHPickerViewController, didFinishPicking results: [PHPickerResult]) {
        picker.dismiss(animated: true)
        guard let id = coverTarget, let provider = results.first?.itemProvider,
              provider.canLoadObject(ofClass: UIImage.self) else { return }
        provider.loadObject(ofClass: UIImage.self) { [weak self] object, _ in
            guard let image = object as? UIImage, let rel = CoverCatalog.saveCustom(image, for: id) else { return }
            DispatchQueue.main.async {
                self?.store.update(id) {
                    $0.cover = rel + "?t=\(Int(Date().timeIntervalSince1970))"
                    $0.coverKind = "custom"
                }
            }
        }
    }

    // MARK: Jeu

    private func play(id: String, resume: Bool, compatibility: Bool) {
        guard let game = store.game(id) else { return }
        guard FileManager.default.fileExists(atPath: game.fileURL.path) else {
            notice("Le fichier de ce jeu n'est plus disponible : retire-le puis ajoute-le de nouveau.")
            return
        }
        store.update(id) { $0.lastPlayed = Date().timeIntervalSince1970 * 1000 }
        let controller = GameViewController(game: game, resume: resume && !compatibility, compatibility: compatibility)
        controller.modalPresentationStyle = .fullScreen
        present(controller, animated: true)
    }

    private func confirmRemove(_ id: String) {
        guard let game = store.game(id) else { return }
        let alert = UIAlertController(title: "Retirer « \(game.title) » ?",
                                      message: "Le fichier du jeu est supprimé de l'iPhone. Tes sauvegardes sont conservées et reviendront si tu ajoutes de nouveau le même jeu.",
                                      preferredStyle: .alert)
        alert.addAction(UIAlertAction(title: "Annuler", style: .cancel))
        alert.addAction(UIAlertAction(title: "Retirer", style: .destructive) { [weak self] _ in self?.store.remove(id) })
        present(alert, animated: true)
    }

    private func chooseThreeDSMode(_ id: String) {
        guard let game = store.game(id) else { return }
        let current = game.threeDSMode ?? "standard"
        let sheet = UIAlertController(title: "Mode 3DS", message: "Les modes d'essai utilisent leur propre reprise automatique. Relance le jeu après ton choix.", preferredStyle: .actionSheet)
        for (value, label) in [("standard", "Standard · New 3DS"), ("original", "3DS d'origine · essai"),
                               ("original_cpu", "3DS d'origine · shaders CPU (plus lent)")] {
            sheet.addAction(UIAlertAction(title: (value == current ? "✓ " : "") + label, style: .default) { [weak self] _ in
                self?.store.update(id) { $0.threeDSMode = value == "standard" ? nil : value }
            })
        }
        sheet.addAction(UIAlertAction(title: "Annuler", style: .cancel))
        sheet.popoverPresentationController?.sourceView = view
        present(sheet, animated: true)
    }

    // MARK: Sauvegardes

    private func exportSaves() {
        notice("Préparation de l'export…")
        work.async { [weak self] in
            let stamp = ISO8601DateFormatter().string(from: Date()).replacingOccurrences(of: ":", with: "-")
            let staging = Paths.temporary.appendingPathComponent("Astra-sauvegardes-\(stamp)", isDirectory: true)
            let fm = FileManager.default
            try? fm.removeItem(at: staging)
            try? fm.createDirectory(at: staging, withIntermediateDirectories: true)
            try? fm.copyItem(at: Paths.saves, to: staging.appendingPathComponent("Sauvegardes"))
            try? fm.copyItem(at: Paths.states, to: staging.appendingPathComponent("Reprises"))
            try? fm.copyItem(at: Paths.library, to: staging.appendingPathComponent("bibliotheque.json"))
            var zipURL: URL?
            var error: NSError?
            NSFileCoordinator().coordinate(readingItemAt: staging, options: .forUploading, error: &error) { tmp in
                let dest = Paths.exports.appendingPathComponent("Astra-sauvegardes-\(stamp).zip")
                try? fm.removeItem(at: dest)
                if (try? fm.copyItem(at: tmp, to: dest)) != nil { zipURL = dest }
            }
            try? fm.removeItem(at: staging)
            DispatchQueue.main.async {
                guard let self = self else { return }
                guard let url = zipURL else { self.notice("Export impossible."); return }
                let share = UIActivityViewController(activityItems: [url], applicationActivities: nil)
                share.popoverPresentationController?.sourceView = self.view
                self.present(share, animated: true)
                self.notice("Export enregistré aussi dans Fichiers › Sur mon iPhone › Astra Duo › Exports.")
            }
        }
    }

    private func showText(title: String, text: String) {
        let controller = TextViewController(title: title, text: text)
        present(UINavigationController(rootViewController: controller), animated: true)
    }
}

/// Évite le cycle de rétention entre WKUserContentController et le contrôleur.
final class WeakMessageHandler: NSObject, WKScriptMessageHandler {
    weak var target: WKScriptMessageHandler?
    init(_ target: WKScriptMessageHandler) { self.target = target }
    func userContentController(_ c: WKUserContentController, didReceive m: WKScriptMessage) {
        target?.userContentController(c, didReceive: m)
    }
}

/// Sert l'interface et les jaquettes depuis astra://app/…
final class AstraSchemeHandler: NSObject, WKURLSchemeHandler {
    func webView(_ webView: WKWebView, start task: WKURLSchemeTask) {
        guard let url = task.request.url else { return }
        var path = url.path.removingPercentEncoding ?? url.path
        if path.isEmpty || path == "/" { path = "/index.html" }
        let file: URL?
        if path.hasPrefix("/Jaquettes/") {
            let name = (path as NSString).lastPathComponent
            file = Paths.covers.appendingPathComponent(name)
        } else {
            let name = (path as NSString).lastPathComponent
            file = Bundle.main.url(forResource: (name as NSString).deletingPathExtension,
                                   withExtension: (name as NSString).pathExtension, subdirectory: "Web")
                ?? Bundle.main.url(forResource: (name as NSString).deletingPathExtension,
                                   withExtension: (name as NSString).pathExtension)
        }
        guard let f = file, let data = try? Data(contentsOf: f) else {
            task.didFailWithError(NSError(domain: NSURLErrorDomain, code: NSURLErrorFileDoesNotExist))
            return
        }
        let types = ["html": "text/html", "js": "text/javascript", "css": "text/css", "json": "application/json",
                     "jpg": "image/jpeg", "png": "image/png", "svg": "image/svg+xml"]
        let mime = types[f.pathExtension.lowercased()] ?? "application/octet-stream"
        let response = HTTPURLResponse(url: url, statusCode: 200, httpVersion: "HTTP/1.1",
                                       headerFields: ["Content-Type": mime, "Cache-Control": "no-cache"])!
        task.didReceive(response)
        task.didReceive(data)
        task.didFinish()
    }

    func webView(_ webView: WKWebView, stop task: WKURLSchemeTask) {}
}

/// Texte copiable et partageable (comptes rendus, diagnostic, licences).
final class TextViewController: UIViewController {
    private let text: String
    init(title: String, text: String) {
        self.text = text
        super.init(nibName: nil, bundle: nil)
        self.title = title
    }
    required init?(coder: NSCoder) { fatalError() }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = UIColor(red: 0.09, green: 0.078, blue: 0.094, alpha: 1)
        overrideUserInterfaceStyle = .dark
        let tv = UITextView(frame: view.bounds)
        tv.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        tv.isEditable = false
        tv.backgroundColor = .clear
        tv.textColor = UIColor(white: 0.9, alpha: 1)
        tv.font = UIFont.monospacedSystemFont(ofSize: 12.5, weight: .regular)
        tv.text = text
        tv.textContainerInset = UIEdgeInsets(top: 16, left: 14, bottom: 32, right: 14)
        view.addSubview(tv)
        navigationItem.leftBarButtonItem = UIBarButtonItem(systemItem: .close, primaryAction: UIAction { [weak self] _ in
            self?.dismiss(animated: true)
        })
        navigationItem.rightBarButtonItems = [
            UIBarButtonItem(image: UIImage(systemName: "square.and.arrow.up"), primaryAction: UIAction { [weak self] _ in
                guard let self = self else { return }
                let share = UIActivityViewController(activityItems: [self.text], applicationActivities: nil)
                share.popoverPresentationController?.sourceView = self.view
                self.present(share, animated: true)
            }),
            UIBarButtonItem(image: UIImage(systemName: "doc.on.doc"), primaryAction: UIAction { [weak self] _ in
                UIPasteboard.general.string = self?.text
            }),
        ]
    }
}
