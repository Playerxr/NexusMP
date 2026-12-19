# Licences & Composants Tiers (`NexusMP` / Portail Android MTA:SA)

Ce projet est distribué sous licence **GNU General Public License v3.0 (GPLv3)** (voir [LICENSE](LICENSE)), en conformité directe avec le code source de **Multi Theft Auto: San Andreas (`mtasa-blue`)** intégré en sous-module dans `upstream/mtasa-blue`.

## Composants tiers & Upstream

| Composant | Emplacement | Licence | Remarques |
|---|---|---|---|
| **Multi Theft Auto: San Andreas (`mtasa-blue`)** | `upstream/mtasa-blue` (sous-module Git officiel `https://github.com/multitheftauto/mtasa-blue`) | **GNU GPLv3** | Code source officiel MTA:SA (Shared, Server, Client SDK/Logic). Les binaires réseau fermés (`netc.dll` / `net.so`) ne sont pas open-source et sont remplacés par `mta_port/net/` sous GPLv3. |
| **Lua 5.1.5 (MTA Vendor)** | `upstream/mtasa-blue/vendor/lua` | **MIT** | Moteur de scripts officiel utilisé par MTA:SA (avec support UTF-8). |
| **TinyXML-2 (MTA Vendor)** | `upstream/mtasa-blue/vendor/tinyxml2` | **zlib** | Parser XML utilisé par `upstream/mtasa-blue/Shared/XML/`. |
| **Openwall Blowfish / bcrypt (MTA Vendor)** | `upstream/mtasa-blue/vendor/bcrypt` | **Domaine public / Openwall** | Utilisé par `SharedUtil.Hash.hpp`. |
| **Lua 5.4.7** | `third_party/lua54` | **MIT** | Utilisé uniquement par les anciens modules de transition `engine/scripting/` en cours de migration vers MTA Lua 5.1. |

## Propriété intellectuelle et contenus tiers exclus
- Ce dépôt ne contient **aucun code propriétaire, modèle 3D, texture, son, logo ou archive** provenant de Rockstar Games (*Grand Theft Auto: San Andreas*) ou de *Mobile SA*.
- L'utilisateur final doit fournir ses propres données de jeu légalement acquises sur son appareil Android lors des phases ultérieures d'exécution du backend RenderWare.
