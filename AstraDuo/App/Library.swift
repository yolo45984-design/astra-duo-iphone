// Astra Duo iPhone — bibliothèque de jeux.
// Les jeux sont copiés dans l'espace privé, identifiés par leur empreinte
// SHA-256 et dédoublonnés, comme dans l'édition Android.
// GPL-3.0-or-later.
import CryptoKit
import Foundation

struct Game: Codable, Equatable {
    var id: String
    var title: String
    var system: String
    var file: String          // chemin relatif dans Paths.games
    var size: Int64
    var added: Double
    var favorite: Bool = false
    var lastPlayed: Double?
    var cover: String?
    var coverKind: String?
    var coverCheckedAt: Double?
    var threeDSMode: String?
    var code: String?

    var fileURL: URL { Paths.games.appendingPathComponent(file) }
}

enum Systems {
    static let names = ["ds": "Nintendo DS", "3ds": "Nintendo 3DS", "gb": "Game Boy", "gbc": "Game Boy Color",
                        "gba": "Game Boy Advance", "gc": "GameCube"]
    static func name(_ s: String) -> String { names[s] ?? s }

    static func title(fromFileName name: String) -> String {
        var t = (name as NSString).deletingPathExtension
        if t.isEmpty { t = name }
        t = t.replacingOccurrences(of: "_", with: " ").trimmingCharacters(in: .whitespaces)
        return String(t.prefix(140))
    }
}

/// Stockage JSON de la bibliothèque, toujours manipulé sur le fil principal.
final class LibraryStore {
    static let shared = LibraryStore()
    private(set) var games: [Game] = []
    var busy = false
    var onChange: (() -> Void)?
    private(set) var lastImportReport = "Aucun import pour le moment."

    private init() { load() }

    func load() {
        guard let data = try? Data(contentsOf: Paths.library),
              let list = try? JSONDecoder().decode([Game].self, from: data) else { games = []; return }
        // Un jeu dont le fichier a disparu reste visible : l'utilisateur décide de le retirer.
        games = list
    }

    func save() {
        if let data = try? JSONEncoder().encode(games) {
            try? data.write(to: Paths.library, options: .atomic)
        }
        onChange?()
    }

    func game(_ id: String) -> Game? { games.first { $0.id == id } }

    func update(_ id: String, _ change: (inout Game) -> Void) {
        guard let i = games.firstIndex(where: { $0.id == id }) else { return }
        change(&games[i])
        save()
    }

    func add(_ game: Game) {
        games.removeAll { $0.id == game.id }
        games.append(game)
        save()
    }

    func remove(_ id: String) {
        guard let g = game(id) else { return }
        games.removeAll { $0.id == id }
        save()
        // Le fichier du jeu est supprimé ; les sauvegardes sont conservées pour une réimportation.
        try? FileManager.default.removeItem(at: Paths.gameDirectory(g.id))
        if let cover = g.cover?.components(separatedBy: "?").first {
            try? FileManager.default.removeItem(at: Paths.support.appendingPathComponent(cover))
        }
    }

    func setReport(_ text: String) { lastImportReport = text }

    /// Données envoyées à l'interface web (window.receiveLibrary).
    func json() -> String {
        var list: [[String: Any]] = []
        for g in games {
            var item: [String: Any] = ["id": g.id, "title": g.title, "system": g.system, "size": g.size,
                                       "favorite": g.favorite, "added": g.added]
            if let v = g.lastPlayed { item["lastPlayed"] = v }
            if let v = g.cover { item["cover"] = v }
            if let v = g.threeDSMode { item["threeDSMode"] = v }
            if !FileManager.default.fileExists(atPath: g.fileURL.path) { item["missing"] = true }
            list.append(item)
        }
        let db: [String: Any] = ["games": list, "busy": busy, "freeBytes": Paths.freeBytes(),
                                 "deviceName": DeviceInfo.marketingName, "jit": astra_jit_available(),
                                 "jitStatus": String(cString: astra_jit_status())]
        let data = (try? JSONSerialization.data(withJSONObject: db)) ?? Data("{}".utf8)
        return String(data: data, encoding: .utf8) ?? "{}"
    }
}

enum DeviceInfo {
    static var identifier: String {
        var sys = utsname()
        uname(&sys)
        return withUnsafePointer(to: &sys.machine) {
            $0.withMemoryRebound(to: CChar.self, capacity: 1) { String(cString: $0) }
        }
    }

    /// Nom affiché ; l'iPhone 18 Pro Max (956 points de haut) est la cible de cette édition.
    static var marketingName: String {
        let screen = max(UIScreenSize.points.width, UIScreenSize.points.height)
        return screen >= 950 ? "iPhone 18 Pro Max" : "iPhone"
    }
}

enum UIScreenSize {
    static var points: CGSize = CGSize(width: 440, height: 956)
}

// MARK: - Import

struct ImportOutcome {
    var added: [String] = []
    var duplicates: [String] = []
    var refused: [(String, String)] = []

    var summary: String {
        var parts: [String] = []
        if !added.isEmpty { parts.append(added.count == 1 ? "1 jeu ajouté" : "\(added.count) jeux ajoutés") }
        if !duplicates.isEmpty { parts.append(duplicates.count == 1 ? "1 jeu déjà présent" : "\(duplicates.count) jeux déjà présents") }
        if !refused.isEmpty { parts.append(refused.count == 1 ? "1 fichier refusé" : "\(refused.count) fichiers refusés") }
        return parts.isEmpty ? "Aucun fichier importé." : parts.joined(separator: " · ")
    }

    var report: String {
        var lines = ["Compte rendu d'import · \(Date().formatted(date: .abbreviated, time: .shortened))", summary, ""]
        for a in added { lines.append("✓ \(a)") }
        for d in duplicates { lines.append("= \(d) (déjà dans la bibliothèque)") }
        for (name, why) in refused { lines.append("✗ \(name) : \(why)") }
        return lines.joined(separator: "\n")
    }
}

enum ImportError: LocalizedError {
    case refused(String)
    var errorDescription: String? { if case .refused(let s) = self { return s }; return nil }
}

final class Importer {
    static let maxGameBytes: Int64 = 8 << 30      // 8 Gio par jeu
    static let maxArchiveBytes: Int64 = 16 << 30  // 16 Gio extraits par archive
    private let fm = FileManager.default
    var progress: ((String) -> Void)?

    /// Importe des fichiers ; `move` : déplacer plutôt que copier (copies temporaires, dossier À importer).
    func importFiles(_ urls: [URL], move: Bool) -> (ImportOutcome, [Game]) {
        var outcome = ImportOutcome()
        var newGames: [Game] = []
        var known = Set(DispatchQueue.main.sync { LibraryStore.shared.games.map { $0.id } })
        for (index, url) in urls.enumerated() {
            let name = url.lastPathComponent
            progress?("Import \(index + 1)/\(urls.count) · \(name)")
            let scoped = url.startAccessingSecurityScopedResource()
            defer { if scoped { url.stopAccessingSecurityScopedResource() } }
            do {
                let head = try readHead(url)
                let ext = url.pathExtension.lowercased()
                let kind = head.withUnsafeBytes { astra_detect($0.bindMemory(to: UInt8.self).baseAddress, head.count, ext) }
                if kind == ASTRA_KIND_ZIP {
                    try importZip(url, outcome: &outcome, newGames: &newGames, known: &known)
                    if move { try? fm.removeItem(at: url) }
                    continue
                }
                let game = try importGame(url, name: name, head: head, kind: kind, move: move, known: &known)
                if let game = game { newGames.append(game); outcome.added.append(game.title) }
                else { outcome.duplicates.append(Systems.title(fromFileName: name)) }
            } catch {
                outcome.refused.append((name, error.localizedDescription))
            }
        }
        return (outcome, newGames)
    }

    private func readHead(_ url: URL) throws -> Data {
        guard let h = try? FileHandle(forReadingFrom: url) else {
            throw ImportError.refused("fichier illisible ou inaccessible.")
        }
        defer { try? h.close() }
        return (try? h.read(upToCount: Int(ASTRA_DETECT_HEADER))) ?? Data()
    }

    private func fileSize(_ url: URL) -> Int64 {
        (try? fm.attributesOfItem(atPath: url.path)[.size] as? NSNumber)?.int64Value ?? 0
    }

    private func importGame(_ url: URL, name: String, head: Data, kind: astra_kind, move: Bool,
                            known: inout Set<String>) throws -> Game? {
        let ext = url.pathExtension.lowercased()
        if let refusal = astra_kind_refusal(kind, ext) { throw ImportError.refused(String(cString: refusal)) }
        var systemPtr = astra_kind_system(kind)
        if systemPtr == nil { systemPtr = astra_system_for_extension(ext) }
        guard let sp = systemPtr else { throw ImportError.refused("format non reconnu.") }
        var system = String(cString: sp)
        // .gb avec en-tête Color : la cartouche est rangée selon son contenu.
        if (system == "gb" || system == "gbc"), kind == ASTRA_KIND_GB || kind == ASTRA_KIND_GBC {
            system = kind == ASTRA_KIND_GBC ? "gbc" : "gb"
        }
        let size = fileSize(url)
        if size <= 0 { throw ImportError.refused("le fichier est vide.") }
        if size > Importer.maxGameBytes { throw ImportError.refused("fichier trop volumineux (8 Go maximum).") }
        if system == "gc" {
            if ext == "dol" {
                let ok = head.withUnsafeBytes { astra_dol_valid($0.bindMemory(to: UInt8.self).baseAddress, head.count, UInt64(size)) }
                if !ok { throw ImportError.refused("homebrew GameCube .dol incomplet ou invalide.") }
            } else if (ext == "iso" || ext == "gcm") && kind != ASTRA_KIND_GC_DISC {
                throw ImportError.refused("cette image n'est pas reconnue comme un disque GameCube complet.")
            }
        }
        if Paths.freeBytes() > 0 && Paths.freeBytes() < size + (256 << 20) {
            throw ImportError.refused("espace libre insuffisant sur l'iPhone.")
        }
        let id = try sha256(url)
        if known.contains(id) {
            if move { try? fm.removeItem(at: url) }
            return nil
        }
        let dir = Paths.gameDirectory(id)
        try? fm.removeItem(at: dir)
        try fm.createDirectory(at: dir, withIntermediateDirectories: true)
        var safe = [CChar](repeating: 0, count: 256)
        astra_zip_safe_basename(name, &safe, safe.count)
        let fileName = String(cString: safe)
        let dest = dir.appendingPathComponent(fileName)
        do {
            if move { try fm.moveItem(at: url, to: dest) } else { try fm.copyItem(at: url, to: dest) }
        } catch {
            try? fm.removeItem(at: dir)
            throw ImportError.refused("copie impossible (\(error.localizedDescription)).")
        }
        var code = [CChar](repeating: 0, count: 32)
        astra_rom_code(dest.path, system, &code, code.count)
        known.insert(id)
        return Game(id: id, title: Systems.title(fromFileName: name), system: system,
                    file: "\(id)/\(fileName)", size: size, added: Date().timeIntervalSince1970 * 1000,
                    code: String(cString: code).isEmpty ? nil : String(cString: code))
    }

    private func importZip(_ url: URL, outcome: inout ImportOutcome, newGames: inout [Game],
                           known: inout Set<String>) throws {
        var entriesPtr: UnsafeMutablePointer<astra_zip_entry>?
        var count = 0
        var err = [CChar](repeating: 0, count: 300)
        guard astra_zip_list(url.path, &entriesPtr, &count, &err, err.count), let entries = entriesPtr else {
            throw ImportError.refused(String(cString: err))
        }
        defer { free(entries) }
        let tmp = Paths.temporary.appendingPathComponent(UUID().uuidString, isDirectory: true)
        try fm.createDirectory(at: tmp, withIntermediateDirectories: true)
        defer { try? fm.removeItem(at: tmp) }
        var total: Int64 = 0
        var candidates = 0
        for i in 0..<count {
            var entry = entries[i]
            if entry.directory { continue }
            let entryName = withUnsafePointer(to: &entry.name) {
                $0.withMemoryRebound(to: CChar.self, capacity: 512) { String(cString: $0) }
            }
            let base = (entryName as NSString).lastPathComponent
            if base.hasPrefix(".") || entryName.hasPrefix("__MACOSX") { continue }
            let ext = (base as NSString).pathExtension.lowercased()
            // Seuls les fichiers de jeu reconnus par leur extension sont extraits.
            guard astra_system_for_extension(ext) != nil else { continue }
            candidates += 1
            let size = Int64(entry.uncompressed_size)
            total += size
            if size > Importer.maxGameBytes || total > Importer.maxArchiveBytes {
                outcome.refused.append((base, "trop volumineux pour l'import (8 Go par jeu, 16 Go par archive)."))
                continue
            }
            if Paths.freeBytes() > 0 && Paths.freeBytes() < size * 2 + (256 << 20) {
                outcome.refused.append((base, "espace libre insuffisant pour extraire puis ranger le jeu."))
                continue
            }
            var safe = [CChar](repeating: 0, count: 256)
            astra_zip_safe_basename(entryName, &safe, safe.count)
            let dest = tmp.appendingPathComponent(String(cString: safe))
            progress?("Extraction · \(base)")
            var e = [CChar](repeating: 0, count: 300)
            if !astra_zip_extract(url.path, &entry, dest.path, nil, nil, &e, e.count) {
                outcome.refused.append((base, String(cString: e)))
                continue
            }
            do {
                let head = try readHead(dest)
                let kind = head.withUnsafeBytes { astra_detect($0.bindMemory(to: UInt8.self).baseAddress, head.count, ext) }
                if let g = try importGame(dest, name: base, head: head, kind: kind, move: true, known: &known) {
                    newGames.append(g); outcome.added.append(g.title)
                } else {
                    outcome.duplicates.append(Systems.title(fromFileName: base))
                }
            } catch {
                outcome.refused.append((base, error.localizedDescription))
            }
        }
        if candidates == 0 {
            outcome.refused.append((url.lastPathComponent, "aucun jeu reconnu dans cette archive."))
        }
    }

    private func sha256(_ url: URL) throws -> String {
        guard let h = try? FileHandle(forReadingFrom: url) else { throw ImportError.refused("lecture impossible.") }
        defer { try? h.close() }
        var hasher = SHA256()
        while true {
            let chunk = autoreleasepool { (try? h.read(upToCount: 4 << 20)) ?? Data() }
            if chunk.isEmpty { break }
            hasher.update(data: chunk)
        }
        let hex = hasher.finalize().map { String(format: "%02x", $0) }.joined()
        return String(hex.prefix(32))
    }
}
