# Architecture Interne NEXUS-MP (v0.1)

## 1. Découpage en 5 Moteurs Indépendants

1. **`nexus_core` (`engine/core/`)**
   - **`ElementTree`** : Graphe hiérarchique d'entités du monde (`Zone`, `Player`, `Vehicle`, `Building`, `Object`) avec états clé-valeur synchronisables, propriétaires (`ownerId`) et requêtes spatiales 3D (`queryRadius`).
   - **`EventBus`** : Bus d'événements supportant l'annulation (`cancelled`), l'étiquetage par propriétaire (`res:<nom>`) pour le déchargement propre à chaud, et une liste blanche stricte (`allowRemoteTrigger`) protégeant contre l'injection d'événements réseau non autorisés.
   - **`PermissionEngine`** : Contrôle d'accès RBAC hiérarchique avec héritage multi-niveaux anti-cycle, jokers par préfixe (`police.*`) et priorité absolue des règles `deny`.
   - **`ContextualInteractionEngine`** : Évalue en temps réel les entités environnantes sans saisie de commandes textuelles en combinant distance 3D, alignement avec le vecteur de visée caméra, propriété d'entité, états requis/interdits et permissions RBAC.
   - **`BitStream` & `Sha256`** : Sérialisation réseau binaire Little-Endian protégée contre les dépassements de tampon et vérification cryptographique FIPS 180-4.

2. **`nexus_config` (`engine/config/`)**
   - **`ServerProfile`** & **`ProfileValidator`** : Chargement, validation SemVer, vérification des bornes physiques/UI, détection DFS de cycles dans les sous-menus radiaux et reconfiguration dynamique à chaud des sous-systèmes client et serveur.

3. **`nexus_scripting` (`engine/scripting/`)**
   - **`ScriptRuntime`** : Machine virtuelle **Lua 5.4.7** isolée (aucune bibliothèque `io`, `os`, `package`, `debug` ; chargement texte `"t"` uniquement ; quota CPU par appel via `lua_sethook`).
   - **`ResourceManager`** : Découverte des manifestes `resource.json`, calcul d'empreinte **SHA-256**, résolution des dépendances et cycle `start` / `stop` / `restart`.

4. **`nexus_ui` (`engine/ui/`)**
   - **`RadialMenuEngine`** : Calcul polaire tactile `(dx, dy) -> (rayon, angle)` avec zone morte centrale d'annulation/retour, pile de navigation de sous-menus et contrat d'exécution à 5 points (`Action -> Event -> Permission -> ServerLuaFn -> VisualFeedback`).
   - **`UiStateController`** : Gestionnaire d'état multi-résolution du HUD, des applications du téléphone RP et des notifications, piloté par le `ServerProfile`.

5. **`nexus_net` & `nexus_server` (`engine/net/`, `server/`)**
   - **`UdpTransport` & `Protocol`** : Transport UDP non-bloquant (POSIX/Android/WinSock2) et trames binaires typées `NXMP`.
   - **`DedicatedServer` & `GameClient`** : Serveur autoritaire validant les déplacements (`PlayerPureSync` anti-speedhack/anti-teleport) et réévaluant systématiquement la distance 3D et les permissions RBAC avant d'invoquer les fonctions Lua serveur.

## 2. Intégration Android NDK & Kotlin (`android/`)

- **`libnexus_android.so`** compile directement `nexus_core`, `nexus_config`, `nexus_scripting`, `nexus_ui`, `nexus_net` et `lua54` via CMake NDK (`arm64-v8a`, `x86_64`) sans aucune duplication du code moteur.
- **`NexusNativeBridge.kt` & `nexus_jni_bridge.cpp`** assurent la passerelle JNI thread-safe entre la boucle native C++20 et l'interface tactile `RadialMenuOverlay.kt` (Jetpack Compose Canvas).
