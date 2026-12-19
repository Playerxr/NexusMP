# NexusMP — Adaptation & Portage Android sur la Véritable Base MTA:SA (`mtasa-blue`)

> **Licence : GNU GPLv3** (voir [LICENSE](LICENSE) et [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md)).
> Ce projet s'appuie directement sur le code source officiel de **Multi Theft Auto: San Andreas** (`https://github.com/multitheftauto/mtasa-blue`) intégré en sous-module Git dans `upstream/mtasa-blue`.

---

## État Technique Honnête du Projet

- **Base MTA réelle intégrée** : `upstream/mtasa-blue` (sous-module officiel, GNU GPLv3).
- **Rendu 3D cubique retiré** : l'ancien prototype procédural (`nexus_gles_renderer`, `Game3DSurface`) a été supprimé. Aucun « faux APK terminé » n'est produit.
- **Ce qui compile et passe réellement les tests aujourd'hui (Linux x86_64 & Android NDK `arm64-v8a` / `x86_64`)** :
  - `mta_port/` : compilation CMake réelle de `upstream/mtasa-blue/Shared/XML/` (`CXML` + `vendor/tinyxml2`), `upstream/mtasa-blue/Shared/sdk/` (`CVector`, `CMatrix`, `SString`, `SharedUtil`, `SyncStructures.h`, `Packets.h`), `upstream/mtasa-blue/vendor/lua` (**véritable Lua 5.1.5 MTA**), `upstream/mtasa-blue/Shared/mods/deathmatch/logic/` (`CZoneNames`, `CIdArray`, `CStringName`).
  - `mta_port/net/` : implémentation open-source GPLv3 de `NetBitStreamInterface`, `CNet` (`Client/sdk/net/CNet.h`) et `CNetServer` (`Server/sdk/net/CNetServer.h`) remplaçant les binaires fermés `netc.dll`/`net.so`, validée sur `SPositionSync`, `SPlayerHealthSync`, `SVehicleHealthSync`, `ElementID` et échange UDP loopback réel.
  - `mta_port/game_android/` : adaptation portable Clang/ARM64 du contrat `Client/sdk/game/CGame.h` (`MtaAndroidGameBackend`) et diagnostic des données locales fournies par l'utilisateur (zéro asset propriétaire Rockstar/Mobile SA dans le dépôt ou l'APK).
  - `libmta_android_core.so` : bibliothèque native Android (`arm64-v8a` et `x86_64`) compilant ces véritables modules `mtasa-blue` via Android NDK r27.
  - **Serveur Linux officiel `mtasa-blue`** : compilé en CI GitHub Actions (`mta-server64`, `core.so`, `xmll.so`, `deathmatch.so`).
  - **Prototypes UI mobiles découplés conservés** : joystick tactile, roue radiale, HUD dynamique, téléphone, inventaire, chat et profils multi-serveurs (`profiles/*.json`).
- **Ce qui reste à construire dans les prochaines phases** :
  - Portage incrémental de `upstream/mtasa-blue/Client/mods/deathmatch/logic/` (éléments client, gestionnaire Lua 5.1 client, paquets, téléchargement ressources).
  - Implémentation d'un backend open-source compatible RenderWare (`.img`/`.dff`/`.txd`/`.ide`/`.ipl`/`.col`/`.ifp`) sous OpenGL ES 3.2 / Vulkan pour les 44 sous-systèmes `CGame`, lisant au runtime les données légalement fournies par l'utilisateur.

Voir le rapport d'audit complet et la feuille de route dans [docs/MTA_ANDROID_PORT_STRATEGY.md](docs/MTA_ANDROID_PORT_STRATEGY.md).

---

## Compilation Locale (Linux / Ubuntu)

```bash
git clone --recurse-submodules https://github.com/Playerxr/NexusMP.git
cd NexusMP

# 1. Compiler le portage réel mtasa-blue (mta_port) + tests automatisés
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DNEXUS_ENABLE_SANITIZERS=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure -V
```

## Workflows GitHub Actions (5 pipelines automatisés)

1. `01-cpp-engine.yml` : Compilation CMake de `mta_port` (sources réelles `upstream/mtasa-blue`) et exécution de `MtaBlueRealPortSuite` + `NexusEngineFullSuite`.
2. `02-android-client.yml` : Compilation Android NDK r27 de `libmta_android_core.so` (`arm64-v8a` & `x86_64`) + `libnexus_android.so` + tests Kotlin/JVM.
3. `03-android-apk.yml` : Empaquetage de l'APK de **diagnostic NDK** vérifiant la présence de `libmta_android_core.so` (`arm64-v8a`/`x86_64`) et l'absence stricte d'assets propriétaires.
4. `04-linux-server.yml` : Compilation du **serveur Linux officiel `upstream/mtasa-blue` (`x64`)** (`mta-server64`, `core.so`, `deathmatch.so`, `xmll.so`) + serveur de profils/OpenNet.
5. `05-automated-tests.yml` : Audit GPLv3 / secrets / assets propriétaires + matrice GCC & Clang sous **AddressSanitizer + UndefinedBehaviorSanitizer + LeakSanitizer**.
