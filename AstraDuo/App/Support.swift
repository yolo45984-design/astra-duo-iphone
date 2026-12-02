// Astra Duo iPhone — base Dolphin Sys, textes d'aide et licences.
// GPL-3.0-or-later.
import CryptoKit
import Foundation

/// Base de compatibilité Dolphin (Sys) incluse dans l'application et installée
/// au premier lancement GameCube, vérifiée par SHA-256 comme sur Android.
enum DolphinSys {
    private static let revision = "astra-ios-sys-1"
    private static let critical: [(String, String)] = [
        ("codehandler.bin", "2b2ff0716aeb9b806cc61181e559041312957f25f04c435bd7da80a78917b33b"),
        ("GC/dsp_rom.bin", "4ea1fea6c649bcf9f627007bc9403d5437896c681d3e089b083263a7646cd3ae"),
        ("GC/dsp_coef.bin", "d7741279c2e8ec5c5fb318f8fbdd6de6bf583520d288e836a5383233a4238179"),
    ]

    private static func valid(_ root: URL) -> Bool {
        for (rel, hash) in critical {
            guard let data = try? Data(contentsOf: root.appendingPathComponent(rel)) else { return false }
            let hex = SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
            if hex != hash { return false }
        }
        return true
    }

    static func prepare() {
        let fm = FileManager.default
        let root = Paths.coreSystem.appendingPathComponent("dolphin-emu", isDirectory: true)
        let dest = root.appendingPathComponent("Sys", isDirectory: true)
        let marker = dest.appendingPathComponent("astra-revision")
        if (try? String(contentsOf: marker, encoding: .utf8)) == revision && valid(dest) { return }
        guard let zip = Bundle.main.url(forResource: "dolphin-sys", withExtension: "zip") else { return }
        let stage = root.appendingPathComponent("Sys.part", isDirectory: true)
        try? fm.removeItem(at: stage)
        try? fm.createDirectory(at: stage, withIntermediateDirectories: true)
        var entriesPtr: UnsafeMutablePointer<astra_zip_entry>?
        var count = 0
        var err = [CChar](repeating: 0, count: 300)
        guard astra_zip_list(zip.path, &entriesPtr, &count, &err, err.count), let entries = entriesPtr else { return }
        defer { free(entries) }
        for i in 0..<count {
            var e = entries[i]
            let name = withUnsafePointer(to: &e.name) { $0.withMemoryRebound(to: CChar.self, capacity: 512) { String(cString: $0) } }
            // L'archive contient « Sys/… » ou directement les fichiers.
            var rel = name.hasPrefix("Sys/") ? String(name.dropFirst(4)) : name
            rel = rel.replacingOccurrences(of: "\\", with: "/")
            if rel.isEmpty || rel.contains("..") { continue }
            let target = stage.appendingPathComponent(rel)
            if e.directory {
                try? fm.createDirectory(at: target, withIntermediateDirectories: true)
                continue
            }
            try? fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
            var x = [CChar](repeating: 0, count: 300)
            if !astra_zip_extract(zip.path, &e, target.path, nil, nil, &x, x.count) { try? fm.removeItem(at: stage); return }
        }
        guard valid(stage) else { try? fm.removeItem(at: stage); return }
        try? revision.write(to: stage.appendingPathComponent("astra-revision"), atomically: true, encoding: .utf8)
        try? fm.removeItem(at: dest)
        try? fm.moveItem(at: stage, to: dest)
    }
}

enum Licences {
    static let jitHelp = """
    Le JIT (recompilateur) rend la GameCube beaucoup plus rapide. iOS ne l'autorise que \
    lorsqu'un débogueur accompagne l'application ; sans lui, Astra Duo utilise l'interpréteur, \
    plus lent mais sans réglage.

    Sur iPhone 18 Pro Max (iOS 26 et suivants) :
    1. Installe StikDebug (site officiel stikdebug.xyz ou sa source AltStore / SideStore) et \
       fais son appairage une fois avec un ordinateur, en suivant son guide.
    2. Active le VPN local demandé par StikDebug (LocalDevVPN).
    3. Dans StikDebug, associe le script « universal.js » à Astra Duo si l'application ne le \
       choisit pas d'elle-même.
    4. Touche « Enable JIT » puis choisis Astra Duo. L'application s'ouvre ; au premier \
       démarrage avec JIT, la préparation de la mémoire peut prendre quelques secondes.
    5. Dans Réglages d'Astra Duo, la ligne JIT doit indiquer « JIT actif ».

    À refaire à chaque ouverture d'Astra Duo. Sans StikDebug, tout fonctionne quand même : \
    DS, Game Boy et la plupart des jeux légers restent fluides ; les jeux GameCube et 3DS \
    lourds peuvent ralentir.

    La 3DS (Azahar) utilise un interpréteur rapide sur iOS : le JIT ne change rien pour elle.
    """

    static var text: String {
        var out = """
        ASTRA DUO · iPhone 2.0
        Interface et frontal : GPL-3.0 ou ultérieure.

        Moteurs inclus (compilations iOS libretro, sans modification) :
        • Nintendo DS : melonDS (libretro) — GPL-3.0 — https://github.com/libretro/melonDS
        • Nintendo 3DS : Azahar (libretro) — GPL-2.0 ou ultérieure — https://github.com/azahar-emu/azahar
        • Game Boy / Color / Advance : mGBA (libretro) — MPL-2.0 — https://github.com/libretro/mgba
        • GameCube : Dolphin (libretro) — GPL-2.0 ou ultérieure — https://github.com/libretro/dolphin
        • Vulkan sur Metal : MoltenVK — Apache-2.0 — https://github.com/KhronosGroup/MoltenVK

        Gestion du JIT iOS 26 adaptée de RetroArch (GPL-3.0) et UTM.
        Jaquettes : Libretro Thumbnails ; catalogue : libretro-database (No-Intro / Redump).
        Aucun jeu, BIOS, firmware ni clé de console n'est fourni.
        Aucun lien avec Nintendo, Apple ou les projets cités. Sans publicité, sans garantie.

        """
        if let dir = Bundle.main.url(forResource: "Licences", withExtension: nil),
           let files = try? FileManager.default.contentsOfDirectory(at: dir, includingPropertiesForKeys: nil) {
            for f in files.sorted(by: { $0.lastPathComponent < $1.lastPathComponent }) {
                if let t = try? String(contentsOf: f, encoding: .utf8) {
                    out += "\n\n──── \(f.lastPathComponent) ────\n\n" + t
                }
            }
        }
        if let versions = Bundle.main.url(forResource: "cores-versions", withExtension: "txt"),
           let t = try? String(contentsOf: versions, encoding: .utf8) {
            out += "\n\n──── Versions des moteurs ────\n\n" + t
        }
        return out
    }
}
