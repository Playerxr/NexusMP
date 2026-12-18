# NEXUS-MP — Next-Gen Modular Multiplayer Mobile Platform

Plateforme multijoueur Android & Linux **100 % indépendante**, modulaire et pilotée par profils serveurs dynamiques (`ServerProfile`), écrite en **C++20**, **Lua 5.4 sandboxé** et **Android NDK / Kotlin (Jetpack Compose + AGDK)**.

---

## 1. Architecture Modulaire

| Module | Emplacement | Rôle |
| :--- | :--- | :--- |
| **Core Engine** (`nexus_core`) | `engine/core/` | `ElementTree`, `EventBus` sécurisé, `PermissionEngine` RBAC, `ContextualInteractionEngine` 3D, `BitStream`, `Sha256` |
| **Config & Profiles** (`nexus_config`) | `engine/config/` | Parseur JSON RFC-8259, `ServerProfile` déclaratif, `ProfileValidator` (SemVer, sécurité, anti-cycle radial) |
| **Scripting & Resources** (`nexus_scripting`) | `engine/scripting/` | VM **Lua 5.4.7** sandboxée (quota CPU `lua_sethook`, sans `io`/`os`/`debug`) + `ResourceManager` SHA-256 |
| **UI & Radial Engine** (`nexus_ui`) | `engine/ui/` | `RadialMenuEngine` polaire multi-niveaux + `UiStateController` (HUD, Téléphone, Notifications) |
| **Net & Client Runtime** (`nexus_net`) | `engine/net/` | Transport UDP non-bloquant (POSIX/Android/WinSock2), protocole binaire `NXMP`, runtime `GameClient` partagé |
| **Multiplayer Server** (`nexus_server`) | `server/` | Serveur dédié autoritaire (validation anti-speedhack/anti-téléportation + RBAC + exécution Lua serveur) |
| **Android Client** (`NexusMPClient`) | `android/` | Application native Kotlin/Compose + pont JNI `libnexus_android.so` (`arm64-v8a`, `x86_64`) |

Documentation complémentaire : [ARCHITECTURE.md](docs/ARCHITECTURE.md), [PROFILE_SPEC.md](docs/PROFILE_SPEC.md), [MTA_DIFFERENCES.md](docs/MTA_DIFFERENCES.md).

---

## 2. Compilation Locale

### 2.1 Prérequis
- **Moteur C++ & Serveur Linux (Ubuntu 22.04 / 24.04)** :
  ```bash
  sudo apt-get update
  sudo apt-get install -y build-essential clang cmake ninja-build git
  ```
- **Client Android & APK** :
  - JDK **17** (Eclipse Temurin recommandé)
  - Gradle **8.11.1** (ou Android Studio Ladybug+)
  - Android SDK (`ANDROID_HOME` défini) avec :
    - `platforms;android-35`
    - `build-tools;35.0.0`
    - `ndk;27.1.12297006`
    - `cmake;3.22.1`

### 2.2 Compiler le moteur C++, le serveur Linux et exécuter les tests
```bash
# Configuration & compilation (Release)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"

# Exécution de la suite de tests automatisés (unitaires + intégration UDP)
ctest --test-dir build --output-on-failure

# Démonstration bout-en-bout (2 serveurs UDP, interactions contextuelles, radial menu, bascule de profil)
./build/nexus_client_sim

# Lancer un serveur dédié autonome
./build/nexus_server --profile profiles/vice_miami_rp.json --resources resources --port 7788
```

### 2.3 Exécuter les tests avec AddressSanitizer & UndefinedBehaviorSanitizer (Linux)
```bash
cmake -S . -B build-asan -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DNEXUS_ENABLE_SANITIZERS=ON
cmake --build build-asan -j"$(nproc)"
ctest --test-dir build-asan --output-on-failure
```

### 2.4 Compiler le client Android et générer l'APK localement
```bash
cd android

# Vérifier les bibliothèques natives NDK (arm64-v8a & x86_64) + tests unitaires Kotlin
gradle :app:externalNativeBuildDebug :app:testDebugUnitTest

# Générer l'APK de développement (Debug)
gradle :app:assembleDebug
# Sortie : android/app/build/outputs/apk/debug/app-debug.apk

# Générer un APK Release (non signé si aucune variable de signature locale n'est fournie)
gradle :app:assembleRelease
```

---

## 3. Infrastructure GitHub & Compilation Automatique (GitHub Actions)

L'ensemble de la chaîne de compilation et de validation est automatisé sur **`ubuntu-latest`** via **5 workflows distincts** dans `.github/workflows/` :

| Workflow | Fichier | Objectif | Déclencheurs | Artefacts générés |
| :--- | :--- | :--- | :--- | :--- |
| **1. Moteur C++** | `.github/workflows/01-cpp-engine.yml` | Compile `lua54`, `nexus_*`, `nexus_client_sim`, exécute `ctest` + simulation | PR, push `main`/`develop`, tags `v*.*.*`, manuel | `nexus-cpp-engine-linux-<ver>` (`.a`, headers, `SHA256SUMS.txt`) |
| **2. Client Android** | `.github/workflows/02-android-client.yml` | Compile NDK C++20 (`arm64-v8a`, `x86_64`) + Kotlin + `testDebugUnitTest` | PR, push `main`/`develop`, tags `v*.*.*`, manuel | `nexus-android-client-<variant>-<ver>` (`libnexus_android.so`, JUnit) |
| **3. Génération APK** | `.github/workflows/03-android-apk.yml` | Teste, assemble l'APK, vérifie les `.so` embarqués + publie Release sur tag | PR, push `main`/`develop`, tags `v*.*.*`, manuel | `nexus-android-apk-<variant>-<ver>` (`.apk`, `SHA256SUMS.txt`) |
| **4. Serveur Linux** | `.github/workflows/04-linux-server.yml` | Compile `nexus_server`, exécute `ctest` + smoke tests des 2 profils + Release sur tag | PR, push `main`/`develop`, tags `v*.*.*`, manuel | `nexus-server-linux-x86_64-<ver>` (`.tar.gz`, `SHA256SUMS.txt`) |
| **5. Tests Automatisés** | `.github/workflows/05-automated-tests.yml` | Audit secrets/JSON + matrice **GCC & Clang** sous **ASan/UBSan** (`ctest` + JUnit) | PR, push `main`/`develop`, tags `v*.*.*`, manuel | `nexus-test-reports-<compiler>-<sha>` (`ctest-junit.xml`, logs) |

### 3.1 Stratégie de branches et versions (Dev vs Stable)
- **Pull Request (`pull_request` vers `main`/`develop`)** : déclenche automatiquement une **compilation de développement** (`Debug`, APK `assembleDebug`, rétention des artefacts fixée à **7 jours**, annulation automatique des runs précédents sur la même PR via `concurrency`).
- **Tag de version stable (`git tag v0.1.0 && git push origin v0.1.0`)** : déclenche automatiquement une **compilation stable** (`Release`, APK `assembleRelease`, serveur Linux optimisé, rétention **30 jours**) et attache l'APK ainsi que l'archive serveur Linux à la **GitHub Release** correspondante.

### 3.2 Publier le projet sur GitHub et lancer la CI
```bash
git remote add origin https://github.com/<votre-compte>/NexusMP.git
git push -u origin main

# Pour déclencher une release stable complète (C++, Client Android, APK, Serveur Linux, Tests) :
git tag -a v0.1.0 -m "NEXUS-MP v0.1.0"
git push origin v0.1.0
```

### 3.3 Sécurité & Signature APK (Zéro secret dans le dépôt)
**Aucune clé privée, keystore, mot de passe ni certificat ne doit jamais être committé dans Git** (bloqué par `.gitignore` et vérifié à chaque exécution par `05-automated-tests.yml`).

Pour activer la signature automatique de l'APK Release uniquement sur les tags stables `v*.*.*`, configurez ces 4 **GitHub Repository Secrets** (*Settings → Secrets and variables → Actions*) :
- `ANDROID_KEYSTORE_BASE64` : keystore encodé en Base64 (`base64 -w 0 release.keystore`)
- `ANDROID_KEYSTORE_PASSWORD` : mot de passe du keystore
- `ANDROID_KEY_ALIAS` : alias de la clé de signature
- `ANDROID_KEY_PASSWORD` : mot de passe de la clé

> Si ces secrets ne sont pas renseignés, le workflow ne bloque pas : il génère un APK Release non signé (`app-release-unsigned.apk`) sur tag, et un APK Debug sur PR. Lorsque les secrets sont présents sur un tag, le keystore est décodé uniquement dans `${{ runner.temp }}` (hors dépôt) et supprimé immédiatement en fin de job (`if: always()`).

---

## 4. Limites GitHub Actions Vérifiées & Optimisations Appliquées

| Ressource GitHub Actions | Dépôt Public | Dépôt Privé (Plan Free) | Mesure appliquée dans nos workflows |
| :--- | :--- | :--- | :--- |
| **Minutes Linux (`ubuntu-latest`)** | Gratuit / illimité | 2 000 min / mois (1x) | `concurrency` annule les anciens runs sur PR |
| **Spécifications `ubuntu-latest`** | 4 vCPU, 16 Go RAM, 14 Go SSD | 2 vCPU, 8 Go RAM, 14 Go SSD | Installation NDK/SDK strictement ciblée (`android-35`, `ndk;27.1.12297006`, `cmake;3.22.1`) + `df -h` |
| **Stockage d'artefacts** | 500 Mo inclus (Free) / 1 Go (Pro) | 500 Mo inclus (Free) | `retention-days: 7` en dev, `30` sur tag + publication sur **GitHub Releases** |
| **Stockage Cache Actions** | 10 Go max / dépôt (éviction LRU 7j) | 10 Go max / dépôt | Cache Gradle géré par `gradle/actions/setup-gradle@v4` |
| **Concurrence & Durée max** | 20 jobs concurrents (Free), 6 h / job | 20 jobs concurrents, 6 h / job | `timeout-minutes` explicite (10 à 40 min) pour éviter tout job bloqué |

---

## 5. Statut d'Exécution & Transparence

- Les 5 workflows GitHub Actions, le code C++20/Lua 5.4, les profils, les ressources et le projet Android NDK/Kotlin ont été **validés statiquement en local** (syntaxe YAML/JSON, intégrité des chemins CMake/NDK, audit absence de secrets).
- **Important** : aucune compilation C++, Android APK ni exécution GitHub Actions n'a encore été exécutée dans cet environnement local (absence de compilateur C++/NDK local et dépôt non encore poussé vers un distant GitHub). La validation d'exécution réelle interviendra dès le premier `git push` vers GitHub.
