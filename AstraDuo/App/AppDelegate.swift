// Astra Duo iPhone — application et scène.
// GPL-3.0-or-later.
import UIKit

@objc(AppDelegate)
final class AppDelegate: UIResponder, UIApplicationDelegate {
    /// Orientation autorisée, modifiée par l'écran de jeu (verrouillage portrait / paysage).
    static var orientationLock: UIInterfaceOrientationMask = .allButUpsideDown

    func application(_ application: UIApplication,
                     didFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]?) -> Bool {
        Paths.prepare()
        return true
    }

    func application(_ application: UIApplication,
                     configurationForConnecting connectingSceneSession: UISceneSession,
                     options: UIScene.ConnectionOptions) -> UISceneConfiguration {
        let config = UISceneConfiguration(name: "Astra", sessionRole: connectingSceneSession.role)
        config.delegateClass = SceneDelegate.self
        return config
    }

    func application(_ application: UIApplication,
                     supportedInterfaceOrientationsFor window: UIWindow?) -> UIInterfaceOrientationMask {
        AppDelegate.orientationLock
    }
}

final class SceneDelegate: UIResponder, UIWindowSceneDelegate {
    var window: UIWindow?
    private var library: LibraryViewController?

    func scene(_ scene: UIScene, willConnectTo session: UISceneSession,
               options connectionOptions: UIScene.ConnectionOptions) {
        guard let windowScene = scene as? UIWindowScene else { return }
        let window = UIWindow(windowScene: windowScene)
        let library = LibraryViewController()
        window.rootViewController = library
        window.backgroundColor = UIColor(red: 0.047, green: 0.043, blue: 0.055, alpha: 1)
        window.makeKeyAndVisible()
        self.window = window
        self.library = library
        if !connectionOptions.urlContexts.isEmpty {
            library.importExternal(urls: connectionOptions.urlContexts.map { $0.url })
        }
    }

    /// Fichiers ouverts avec Astra Duo depuis l'app Fichiers ou une autre app.
    func scene(_ scene: UIScene, openURLContexts URLContexts: Set<UIOpenURLContext>) {
        library?.importExternal(urls: URLContexts.map { $0.url })
    }

    func sceneDidBecomeActive(_ scene: UIScene) {
        library?.scanInbox()
    }
}
