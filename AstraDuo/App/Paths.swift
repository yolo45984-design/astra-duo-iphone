// Astra Duo iPhone — dossiers de l'application.
// Les dossiers « À importer » et « Exports » sont visibles dans l'app Fichiers
// (Sur mon iPhone › Astra Duo). Les jeux, sauvegardes et fichiers système
// restent dans l'espace privé de l'application.
// GPL-3.0-or-later.
import Foundation

enum Paths {
    static let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
    static let support: URL = {
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
        return base.appendingPathComponent("Astra", isDirectory: true)
    }()

    /// Déposer des jeux ici avec l'app Fichiers : ils sont ajoutés à l'ouverture.
    static var inbox: URL { documents.appendingPathComponent("À importer", isDirectory: true) }
    static var exports: URL { documents.appendingPathComponent("Exports", isDirectory: true) }
    /// Fichiers système (BIOS, aes_keys.txt…) : visibles dans Fichiers pour les déposer facilement.
    static var system: URL { documents.appendingPathComponent("Système", isDirectory: true) }

    /// Dossier système remis aux moteurs (privé) : base Dolphin, BIOS copiés depuis « Système ».
    static var coreSystem: URL { support.appendingPathComponent("Systeme-moteurs", isDirectory: true) }
    static var games: URL { support.appendingPathComponent("Jeux", isDirectory: true) }
    static var saves: URL { support.appendingPathComponent("Sauvegardes", isDirectory: true) }
    static var states: URL { support.appendingPathComponent("Reprises", isDirectory: true) }
    static var covers: URL { support.appendingPathComponent("Jaquettes", isDirectory: true) }
    static var logs: URL { support.appendingPathComponent("Journaux", isDirectory: true) }
    static var temporary: URL { FileManager.default.temporaryDirectory.appendingPathComponent("astra-import", isDirectory: true) }
    static var library: URL { support.appendingPathComponent("bibliotheque.json") }

    static func prepare() {
        for url in [inbox, exports, system, coreSystem, games, saves, states, covers, logs, temporary] {
            try? FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
        }
        // Les jeux et sauvegardes ne partent pas dans la sauvegarde iCloud de l'iPhone
        // (trop volumineux) ; l'export manuel reste disponible dans Réglages.
        var values = URLResourceValues()
        values.isExcludedFromBackup = true
        var gamesURL = games
        try? gamesURL.setResourceValues(values)
        let readme = inbox.appendingPathComponent("Lisez-moi.txt")
        if !FileManager.default.fileExists(atPath: readme.path) {
            let text = """
            Dépose ici tes jeux (.nds, .3ds, .cci, .cxi, .3dsx, .gb, .gbc, .gba, .iso, .gcm, .rvz, .gcz, .ciso, .dol ou .zip).
            Ils sont ajoutés à la bibliothèque d'Astra Duo à la prochaine ouverture, puis retirés de ce dossier.
            """
            try? text.write(to: readme, atomically: true, encoding: .utf8)
        }
    }

    static func gameDirectory(_ id: String) -> URL { games.appendingPathComponent(id, isDirectory: true) }
    static func saveDirectory(_ id: String) -> URL { saves.appendingPathComponent(id, isDirectory: true) }

    static func freeBytes() -> Int64 {
        let values = try? support.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey])
        return values?.volumeAvailableCapacityForImportantUsage ?? 0
    }
}
