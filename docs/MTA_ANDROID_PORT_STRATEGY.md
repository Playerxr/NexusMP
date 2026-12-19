# Audit Technique & Stratégie de Reconstruction — Portage Android sur la Véritable Base MTA:SA (`mtasa-blue`)

Ce document consigne l'audit factuel de `NexusMP` face au véritable dépôt `multitheftauto/mtasa-blue` (intégré en sous-module dans `upstream/mtasa-blue`, commit `1f924ce1b612824f227371e47b257207a2686313`, licence GNU GPLv3) ainsi que la feuille de route technique de portage vers Android (`arm64-v8a`).

## 1. Résumé de l'Audit
- **Avant la correction (`v0.2.1`)** : 0 fichier du véritable `mtasa-blue` ; rendu 3D cubique procédural (`nexus_gles_renderer.cpp`) retiré du build actif.
- **Composants conservés de `NexusMP`** : prototypes d'interface tactile Android découplés (`TouchControls.kt`, `RadialMenuOverlay.kt`, `RoleplayPanels.kt`), système de profils multi-serveurs (`ServerProfile`, `profiles/*.json`), moteur radial C++ (`engine/ui/`).
- **Composants intégrés depuis `upstream/mtasa-blue`** :
  - `Shared/sdk/` (mathématiques `CVector`/`CMatrix`, `Common.h`, `SString`, `SharedUtil`, `net/bitstream.h`, `net/Packets.h`, `net/rpc_enums.h`, `net/SyncStructures.h`).
  - `Shared/XML/` + `vendor/tinyxml2/` (module XML officiel de MTA).
  - `Shared/mods/deathmatch/logic/` (`CZoneNames`, `CIdArray`).
  - `vendor/lua/` (véritable VM Lua 5.1.5 + UTF-8 de MTA).
  - `Server/` (serveur dédié officiel Linux `x64`/`arm64`).

## 2. Obstacles Réels du Portage Android Mesurés dans `upstream/mtasa-blue/Client/`
- **112 fichiers** utilisent de l'assembleur inline x86 (`__asm`) ou des hooks binaires (`HookInstall`).
- **92 fichiers** référencent des adresses mémoire codées en dur de `gta_sa.exe` PC x86 v1.0.
- **91 fichiers** dépendent de Direct3D 9 (`d3d9` / `IDirect3D*`).
- **77 fichiers** dépendent de l'API Win32 (`windows.h`, `HWND`).
- **`netc.dll` et `net.so` sont fermés** (seules les interfaces `CNet.h`, `CNetServer.h`, `bitstream.h` sont open-source dans `mtasa-blue`).
- **`Client/sdk/game/CGame.h`** expose 48 interfaces dépendantes du moteur de jeu GTA:SA / RenderWare et utilise `__declspec(novtable)` (MSVC).

## 3. Stratégie de Reconstruction
1. **Couche `mta_port/` (Phase actuelle)** :
   - Compilation CMake réelle des sources `upstream/mtasa-blue` (`Shared/sdk`, `Shared/XML`, `vendor/tinyxml2`, `vendor/lua` 5.1, `CZoneNames`, `CIdArray`) sur Linux (`x86_64`) et Android NDK (`arm64-v8a`, `x86_64`).
   - Implémentation open-source GPLv3 de `NetBitStreamInterface`, `CNet` et `CNetServer` (`mta_port/net/`) compatible avec les structures officielles `SyncStructures.h` et `Packets.h`.
   - Couche d'adaptation Android `mta_port/game_android/` (compatibilité Clang/ARM64 pour `Client/sdk/game/CGame.h` + diagnostic de présence des données locales fournies légalement par l'utilisateur).
2. **Serveur officiel `mtasa-blue` Linux** : compilation automatisée sur GitHub Actions (`04-linux-server.yml`).
3. **Portage progressif de `Client/mods/deathmatch/logic/`** : éléments client, VM Lua 5.1, ressources, paquets et synchronisation au-dessus de `mta_port/net` et `mta_port/game_android`.
4. **Backend RenderWare open-source sur Android (OpenGL ES 3.2 / Vulkan)** : chargement au runtime des archives `.img`/`.dff`/`.txd`/`.ide`/`.ipl`/`.col`/`.ifp` fournies légalement par l'utilisateur (zéro ressource propriétaire dans le dépôt ou l'APK), piloté par les interfaces `CGame` et relié à nos prototypes d'interface mobile configurables par profil serveur.

## 4. Conformité Légale & Licences
- Le projet adopte la licence **GNU GPLv3** (`LICENSE`) en conformité avec `upstream/mtasa-blue/LICENSE`.
- Aucune donnée propriétaire de Rockstar Games (GTA:SA) ni de Mobile SA n'est copiée, suivie dans Git ou empaquetée dans les artefacts CI.
