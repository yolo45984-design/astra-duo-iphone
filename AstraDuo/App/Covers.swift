// Astra Duo iPhone — jaquettes Libretro Thumbnails.
// Reconnaissance prudente : on ne devine jamais entre deux jeux différents.
// Seuls le nom et l'identifiant du jeu servent à la recherche ; les octets
// du jeu ne quittent jamais l'iPhone.
// GPL-3.0-or-later.
import Foundation
import UIKit

final class CoverCatalog {
    static let shared = CoverCatalog()
    private var names: [String: [String]] = [:]
    private var available: [String: Set<String>] = [:]
    private var serials: [String: [String: [String]]] = [:]
    private var loaded = false

    private func loadIfNeeded() {
        if loaded { return }
        loaded = true
        guard let url = Bundle.main.url(forResource: "cover-catalog", withExtension: "json"),
              let data = try? Data(contentsOf: url),
              let root = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return }
        for system in ["ds", "3ds", "gb", "gbc", "gba", "gc"] {
            guard let entry = root[system] as? [String: Any] else { continue }
            let list = entry["names"] as? [String] ?? []
            names[system] = list
            available[system] = Set(list)
            serials[system] = entry["serials"] as? [String: [String]] ?? [:]
        }
    }

    static func normalize(_ value: String) -> String {
        var s = value.folding(options: [.diacriticInsensitive, .caseInsensitive, .widthInsensitive], locale: Locale(identifier: "fr"))
        s = s.lowercased()
        s = s.replacingOccurrences(of: #"\.(nds|3ds|cci|cxi|3dsx|app|gb|gbc|gba|iso|gcm|rvz|gcz|ciso)$"#, with: "", options: .regularExpression)
        s = s.replacingOccurrences(of: #"\([^)]*\)|\[[^\]]*\]"#, with: " ", options: .regularExpression)
        return s.unicodeScalars.filter { CharacterSet.alphanumerics.contains($0) }.map(String.init).joined()
    }

    static func regionRank(_ n: String) -> Int {
        let s = n.lowercased()
        var base = 40
        if s.contains("(france)") { base = 0 } else if s.contains("(europe)") { base = 10 }
        else if s.contains("(usa)") { base = 20 } else if s.contains("(world)") { base = 25 }
        if s.contains("(rev ") { base += 2 }
        if s.contains("(beta") || s.contains("(demo") { base += 100 }
        return base
    }

    static func preferred(_ list: [String]) -> String? {
        list.sorted { (regionRank($0), $0) < (regionRank($1), $1) }.first
    }

    static func choose(_ title: String, _ candidates: [String]) -> String? {
        let key = normalize(title)
        if key.isEmpty || candidates.isEmpty { return nil }
        let exact = candidates.filter { normalize($0) == key }
        if !exact.isEmpty { return preferred(exact) }
        if key.count < 8 { return nil }
        var groups: [String: [String]] = [:]
        for n in candidates {
            let k = normalize(n)
            if k.count >= 8 && (k.contains(key) || key.contains(k)) { groups[k, default: []].append(n) }
        }
        return groups.count == 1 ? preferred(groups.values.first!) : nil
    }

    func identify(_ game: Game) -> String? {
        loadIfNeeded()
        let system = game.system
        let list = names[system] ?? []
        var matching: [String] = []
        if let code = game.code, let mapped = serials[system]?[code] {
            for value in mapped {
                if available[system]?.contains(value) == true { matching.append(value) }
                else if let f = CoverCatalog.choose(value, list) { matching.append(f) }
            }
        }
        if !matching.isEmpty { return CoverCatalog.preferred(matching) }
        return CoverCatalog.choose(game.title, list)
    }

    static func folder(_ system: String) -> String? {
        ["ds": "Nintendo - Nintendo DS", "3ds": "Nintendo - Nintendo 3DS", "gb": "Nintendo - Game Boy",
         "gbc": "Nintendo - Game Boy Color", "gba": "Nintendo - Game Boy Advance", "gc": "Nintendo - GameCube"][system]
    }

    /// Télécharge, réduit à 900 px et enregistre la jaquette. Renvoie le chemin relatif.
    func download(for game: Game) async -> String? {
        guard let title = identify(game), let folder = CoverCatalog.folder(game.system) else { return nil }
        // Les caractères &*/:`<>?\| sont remplacés par _ dans les noms de Libretro Thumbnails.
        let safeTitle = title.replacingOccurrences(of: #"[&*/:`<>?\\|]"#, with: "_", options: .regularExpression)
        var allowed = CharacterSet.urlPathAllowed
        allowed.remove(charactersIn: "/?#[]@!$&'()*+,;=")
        guard let f = folder.addingPercentEncoding(withAllowedCharacters: allowed),
              let t = (safeTitle + ".png").addingPercentEncoding(withAllowedCharacters: allowed),
              let url = URL(string: "https://thumbnails.libretro.com/\(f)/Named_Boxarts/\(t)") else { return nil }
        var request = URLRequest(url: url, timeoutInterval: 10)
        request.setValue("AstraDuo/2.0 (iPhone)", forHTTPHeaderField: "User-Agent")
        guard let result = try? await URLSession.shared.data(for: request),
              (result.1 as? HTTPURLResponse)?.statusCode == 200, result.0.count < 5 << 20,
              let image = UIImage(data: result.0) else { return nil }
        let scale = min(1, 900 / max(image.size.width, image.size.height))
        let size = CGSize(width: max(1, image.size.width * scale), height: max(1, image.size.height * scale))
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        let resized = UIGraphicsImageRenderer(size: size, format: format).image { _ in
            image.draw(in: CGRect(origin: .zero, size: size))
        }
        guard let jpeg = resized.jpegData(compressionQuality: 0.9) else { return nil }
        let rel = "Jaquettes/\(game.id).jpg"
        do { try jpeg.write(to: Paths.support.appendingPathComponent(rel), options: .atomic) } catch { return nil }
        return rel
    }

    /// Image personnelle choisie par l'utilisateur.
    static func saveCustom(_ image: UIImage, for id: String) -> String? {
        let scale = min(1, 900 / max(image.size.width, image.size.height))
        let size = CGSize(width: max(1, image.size.width * scale), height: max(1, image.size.height * scale))
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        let resized = UIGraphicsImageRenderer(size: size, format: format).image { _ in
            image.draw(in: CGRect(origin: .zero, size: size))
        }
        guard let jpeg = resized.jpegData(compressionQuality: 0.9) else { return nil }
        let rel = "Jaquettes/\(id).jpg"
        do { try jpeg.write(to: Paths.support.appendingPathComponent(rel), options: .atomic) } catch { return nil }
        return rel
    }
}
