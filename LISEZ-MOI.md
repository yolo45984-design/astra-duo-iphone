# Astra Duo iPhone 2.0 · iPhone 18 Pro Max

Ton émulateur Astra Duo, en application iPhone, avec des écrans beaucoup plus grands.

**Consoles :** Nintendo DS · Nintendo 3DS · Game Boy / Color / Advance · GameCube

![Aperçu des écrans](docs/apercu-ecrans.png)

## Ce qui change par rapport à l'édition Android 1.6.0

- **Écrans agrandis.** Plus de barre d'outils en haut ni de grandes marges : en portrait,
  l'image prend toute la largeur (DS : 440 × 330 points par écran, contre 303 × 227 sur le
  S24) ; en paysage, toute la hauteur (GameCube : 587 × 440, contre 412 × 309). La surface
  affichée est 1,5 à 2 fois plus grande, jusqu'à 4,9 fois pour l'écran du haut de la DS en
  paysage.
- **Cinq dispositions DS / 3DS** : automatique, superposés, côte à côte, écran du haut agrandi,
  écran tactile agrandi. **Taille de l'image** : maximale, 90 % ou 80 %.
- **Commandes en paysage** par-dessus l'image (image maximale) ou à côté (rien de couvert).
  L'écran tactile n'est jamais recouvert. Trois styles : normales, discrètes, masquées.
- **Moteurs mis à jour** : versions iOS libretro les plus récentes au moment de la
  compilation (melonDS, Azahar, Dolphin, mGBA), et MoltenVK pour le rendu GameCube / 3DS.
- **GameCube en 16:9** (essai, par jeu), **compteur d'images**, **vibrations** des boutons.
- **Manettes** MFi, Xbox, PlayStation, Switch : les commandes tactiles se masquent seules ;
  bouton Accueil de la manette = menu.
- **Import par l'app Fichiers** (dossier « À importer ») et ouverture directe depuis
  Fichiers ou Safari (« Ouvrir avec Astra Duo »).
- Son rééchantillonné en continu (pas de craquements quand l'iPhone change de fréquence).
- Diagnostic de la dernière partie pour toutes les consoles.

Conservé : bibliothèque, recherche, favoris, récents, jaquettes automatiques (Libretro
Thumbnails) ou personnelles, import ZIP, reprise automatique, sauvegarde rapide, filtre
net / doux, résolution ×1 / ×2 / ×3 (3DS / GameCube), vitesse ×2, modes 3DS d'essai,
démarrage GameCube en compatibilité, export des sauvegardes.

### Pas sur iPhone : PS3, Wii U, Switch

RPCSX (PS3), Cemu (Wii U) et Eden (Switch) n'ont pas de version iOS intégrable. Ces trois
rubriques sont retirées de cette édition.

## 1. Compiler sur GitHub

1. Crée un nouveau dépôt sur GitHub (par exemple `astra-duo-iphone`).
2. Envoie **tout le contenu** de ce dossier, y compris le dossier `.github`.
3. Onglet **Actions** › « Construire Astra Duo iPhone ». La compilation démarre toute seule
   (15 à 25 minutes : elle télécharge les moteurs iOS et MoltenVK).
4. Quand c'est vert : ouvre la compilation › **Artifacts** › `Astra-Duo-iPhone-ipa`.
   Dézippe-le : tu obtiens **Astra-Duo.ipa**. Sur la branche `main`, il est aussi publié dans
   **Releases** › « derniere-version ».

Si c'est rouge : ouvre l'étape « Compiler Astra Duo », copie les lignes `error:`
(ou télécharge l'artifact `journal-compilation`) et envoie-les-moi.

## 2. Installer avec Sideloadly

1. Branche l'iPhone au PC, ouvre Sideloadly, glisse **Astra-Duo.ipa**, mets ton identifiant
   Apple, Start.
2. Sur l'iPhone : Réglages › Général › VPN et gestion de l'appareil › fais confiance à ton
   identifiant.
3. Si iOS le demande : Réglages › Confidentialité et sécurité › Mode développeur › activer.

Avec un identifiant Apple gratuit, l'app est à réinstaller tous les 7 jours (Sideloadly peut
le faire automatiquement). Réinstaller par-dessus garde tes jeux et tes sauvegardes.

## 3. GameCube plus rapide : le JIT avec StikDebug

iOS interdit aux applications de générer du code (JIT), ce qui ralentit la GameCube. Sur
iOS 26, StikDebug peut l'autoriser pour Astra Duo :

1. Installe StikDebug (site officiel ou sa source AltStore / SideStore) et fais son
   appairage une fois, en suivant son guide.
2. Active son VPN local, associe le script **universal.js** à Astra Duo si besoin.
3. **Enable JIT** › Astra Duo. Réglages d'Astra Duo doit afficher « JIT actif ».

À refaire à chaque ouverture. Sans StikDebug tout fonctionne, en plus lent pour la
GameCube. DS, Game Boy et les jeux légers n'en ont pas besoin ; la 3DS (Azahar) utilise de
toute façon un interpréteur rapide sur iOS.

## Où sont les fichiers ?

Fichiers › Sur mon iPhone › Astra Duo :

- **À importer** : dépose des jeux (.nds, .3ds, .cci, .cxi, .3dsx, .gb, .gbc, .gba, .iso,
  .gcm, .rvz, .gcz, .ciso, .dol, .zip) ; ils sont ajoutés à l'ouverture de l'app.
- **Système** : fichiers facultatifs de ta console (bios7.bin, bios9.bin, firmware.bin,
  gb_bios.bin, gbc_bios.bin, gba_bios.bin, aes_keys.txt, seeddb.bin, dspfirm.cdc).
- **Exports** : les .zip de sauvegardes créés depuis Réglages.

Les jeux, sauvegardes et reprises restent dans l'espace privé d'Astra Duo. 3DS : copies
déchiffrées uniquement, pas de .cia. Archives .7z / .rar : à extraire avant.

## Ce qui a été vérifié, et ce qui reste à vérifier

Vérifié ici (`tests/run_host_tests.sh`) :

- géométrie des écrans et des commandes sur 4 tailles d'iPhone, portrait et paysage,
  toutes les consoles et dispositions : 960 configurations, 60 712 vérifications (pas de
  chevauchement, zone sûre de l'île dynamique respectée, écran tactile jamais couvert,
  proportions conservées) ;
- frontal libretro avec un vrai moteur mGBA compilé depuis ses sources : image, son,
  entrées, options, états, sauvegarde de cartouche, deux cycles chargement /
  déchargement, sous AddressSanitizer : 110 vérifications ;
- reconnaissance des jeux et extraction ZIP (Deflate, stocké, ZIP64, chemin dangereux,
  CRC, archive tronquée) : 37 vérifications ;
- interface de la bibliothèque dans Chromium à 440 × 956 et 956 × 440, avec les marges de
  l'île dynamique : 28 vérifications.

Pas vérifié ici, faute de Mac et d'iPhone : la compilation Swift / Objective-C (elle se
fait sur GitHub), le rendu Metal / MoltenVK, le son et la fluidité sur l'iPhone 18 Pro Max,
et le JIT avec StikDebug. La première compilation peut demander une correction.

## Sources et licences

Interface et frontal : GPL-3.0 ou ultérieure. melonDS : GPL-3.0. Azahar et Dolphin :
GPL-2.0 ou ultérieure. mGBA : MPL-2.0. MoltenVK : Apache-2.0. Gestion du JIT iOS 26 adaptée
de RetroArch (GPL-3.0). Détail dans l'app : Réglages › Moteurs, licences et sources.
Aucun jeu, BIOS, firmware ni clé n'est fourni.
