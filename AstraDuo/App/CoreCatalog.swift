// Astra Duo iPhone — moteurs intégrés et réglages par jeu.
// GPL-3.0-or-later.
import Foundation

/// Réglages mémorisés par jeu (comme les préférences de l'édition Android).
struct GamePrefs {
    let id: String
    private let d = UserDefaults.standard
    init(id: String) { self.id = id }
    private func key(_ k: String) -> String { "\(k)-\(id)" }

    /// -1 automatique, 0 superposés, 1 côte à côte, 2 principal + petit, 3 tactile agrandi
    var screenMode: Int {
        get { d.object(forKey: key("screens")) as? Int ?? -1 }
        nonmutating set { d.set(newValue, forKey: key("screens")) }
    }
    var resolution: Int {
        get { max(1, min(3, d.object(forKey: key("resolution")) as? Int ?? 1)) }
        nonmutating set { d.set(newValue, forKey: key("resolution")) }
    }
    var smooth: Bool {
        get { d.bool(forKey: key("smooth")) }
        nonmutating set { d.set(newValue, forKey: key("smooth")) }
    }
    var imageScale: Float {
        get { d.object(forKey: key("image-scale")) as? Float ?? 1.0 }
        nonmutating set { d.set(newValue, forKey: key("image-scale")) }
    }
    var widescreen: Bool {
        get { d.bool(forKey: key("widescreen")) }
        nonmutating set { d.set(newValue, forKey: key("widescreen")) }
    }

    // Réglages communs à tous les jeux.
    static var orientation: String {
        get { UserDefaults.standard.string(forKey: "orientation") ?? "auto" }
        set { UserDefaults.standard.set(newValue, forKey: "orientation") }
    }
    static var controlsOverlay: Bool {
        get { UserDefaults.standard.object(forKey: "controls-overlay") as? Bool ?? true }
        set { UserDefaults.standard.set(newValue, forKey: "controls-overlay") }
    }
    /// 0 masquées, 1 discrètes, 2 normales
    static var controlsStyle: Int {
        get { UserDefaults.standard.object(forKey: "controls-style") as? Int ?? 2 }
        set { UserDefaults.standard.set(newValue, forKey: "controls-style") }
    }
    static var haptics: Bool {
        get { UserDefaults.standard.object(forKey: "haptics") as? Bool ?? true }
        set { UserDefaults.standard.set(newValue, forKey: "haptics") }
    }
    static var audio: Bool {
        get { UserDefaults.standard.object(forKey: "audio") as? Bool ?? true }
        set { UserDefaults.standard.set(newValue, forKey: "audio") }
    }
    static var showFPS: Bool {
        get { UserDefaults.standard.bool(forKey: "show-fps") }
        set { UserDefaults.standard.set(newValue, forKey: "show-fps") }
    }
}

enum CoreCatalog {
    static func framework(for system: String) -> String {
        switch system {
        case "ds": return "melonds"
        case "3ds": return "azahar"
        case "gc": return "dolphin"
        default: return "mgba"
        }
    }

    static func corePath(for system: String) -> String? {
        let name = framework(for: system)
        guard let base = Bundle.main.privateFrameworksPath else { return nil }
        let path = "\(base)/\(name).framework/\(name)"
        return FileManager.default.fileExists(atPath: path) ? path : nil
    }

    /// GameCube et 3DS dessinent avec Vulkan (MoltenVK) ; les autres en logiciel.
    static func usesHardware(_ system: String) -> Bool { system == "gc" || system == "3ds" }

    static func dual(_ system: String) -> Bool { system == "ds" || system == "3ds" }

    static func aspect(_ system: String, widescreen: Bool) -> Float {
        switch system {
        case "gba": return 1.5
        case "gb", "gbc": return 160.0 / 144.0
        case "gc": return widescreen ? 16.0 / 9.0 : 4.0 / 3.0
        default: return 4.0 / 3.0
        }
    }

    /// Espace de reprise : les modes d'essai 3DS ont leur propre reprise (comme sur Android).
    static func stateNamespace(_ game: Game) -> String {
        guard game.system == "3ds", let mode = game.threeDSMode, mode != "standard" else { return "" }
        return "3ds-\(mode)-v1"
    }

    static func options(for game: Game, prefs: GamePrefs, compatibility: Bool) -> [String: String] {
        switch game.system {
        case "ds":
            return ["melonds_language": "French", "melonds_boot_directly": "enabled",
                    "melonds_screen_layout": "Top/Bottom", "melonds_screen_gap": "0",
                    "melonds_touch_mode": "Touch", "melonds_jit_enable": "disabled",
                    "melonds_threaded_renderer": "enabled", "melonds_use_fw_settings": "disabled",
                    "melonds_opengl_renderer": "disabled"]
        case "3ds":
            let mode = game.threeDSMode ?? "standard"
            var o = ["citra_graphics_api": "Vulkan", "citra_resolution_factor": "\(prefs.resolution)",
                     "citra_use_hw_shader": mode == "original_cpu" ? "disabled" : "enabled",
                     "citra_render_3d": "off", "citra_use_disk_shader_cache": "enabled",
                     "citra_layout_option": "default",
                     "citra_enable_touch_touchscreen": "enabled", "citra_enable_mouse_touchscreen": "disabled",
                     "citra_analog_function": "c_stick",
                     "citra_use_libretro_save_path": "LibRetro Default", "citra_language_value": "French",
                     "citra_use_fastinterp": "enabled"]
            if mode != "standard" {
                o["citra_is_new_3ds"] = "Old 3DS"
                o["citra_cpu_clock_percentage"] = "100"
                o["citra_audio_emulation"] = "hle"
                o["citra_shaders_accurate_mul"] = "enabled"
                o["citra_texture_filter"] = "none"
                o["citra_custom_textures"] = "disabled"
                o["citra_dump_textures"] = "disabled"
            }
            return o
        case "gc":
            let scale = compatibility ? 1 : prefs.resolution
            return ["dolphin_cpu_core": "4",
                    "dolphin_main_cpu_thread": compatibility ? "disabled" : "enabled",
                    // Pas de « fastmem » : iOS limite l'espace d'adressage sans droit spécial.
                    "dolphin_fastmem": "disabled", "dolphin_fastmem_arena": "disabled",
                    "dolphin_renderer": "Hardware", "dolphin_efb_scale": "\(scale)",
                    "dolphin_widescreen_hack": prefs.widescreen ? "enabled" : "disabled",
                    "dolphin_aspect_ratio": prefs.widescreen ? "1" : "2",
                    "dolphin_language": "3", "dolphin_dsp_hle": "enabled",
                    "dolphin_emulation_speed": "1.0", "dolphin_cpu_clock_rate": "1.00",
                    "dolphin_main_load_game_into_memory": "disabled",
                    "dolphin_skip_gc_bios": "enabled", "dolphin_enable_rumble": "disabled"]
        default:
            return ["mgba_gb_model": "Autodetect", "mgba_use_bios": "ON", "mgba_skip_bios": "ON",
                    "mgba_sgb_borders": "OFF", "mgba_frameskip": "disabled"]
        }
    }
}
