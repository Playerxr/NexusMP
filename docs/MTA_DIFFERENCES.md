# Différences Techniques & Architecturales avec Multi Theft Auto (`mtasa-blue`)

Ce document détaille les choix techniques distinguant **NEXUS-MP** de **MTA:SA** afin de garantir une technologie 100 % indépendante, légale et native sur mobile Android.

## 1. Indépendance vis-à-vis de GTA: San Andreas
- **MTA:SA** injecte des DLL Win32 x86 dans le processus `gta_sa.exe` et détourne DirectX 9 ainsi que les structures mémoire propriétaires de Rockstar.
- **NEXUS-MP** est un moteur autonome multi-plateforme (C++20 / Android ARM64 / Linux x86_64-ARM64) conçu pour charger ses propres scènes et modèles standards ouverts (`glTF 2.0`, textures `KTX2`), sans aucun code ni ressource propriétaire externe.

## 2. Transport Réseau Ouvert
- Dans `mtasa-blue`, les modules réseau/anti-triche `netc.dll` et `net.dll`/`net.so` sont distribués sous forme de binaires fermés (*closed-source*).
- **NEXUS-MP** intègre sa propre couche transport UDP non-bloquante (`nexus_net`) et sa validation autoritaire directement côté serveur (`DedicatedServer`).

## 3. Runtime Lua 5.4 Sandboxé vs Lua 5.1
- **MTA:SA** repose sur Lua 5.1 et des manifestes `meta.xml`.
- **NEXUS-MP** embarque **Lua 5.4.7** (GC générationnel adapté aux budgets temps-réel mobiles, entiers 64 bits natifs) configuré en sandbox stricte :
  - Désactivation de `io`, `os`, `package`, `debug`, `loadfile`, `dofile` et rejet du bytecode binaire précompilé (`mode "t"` uniquement).
  - Protection anti-gel par quota d'instructions (`lua_sethook`) sur chaque événement ou appel RPC.
  - Manifestes `resource.json` vérifiés par condensat cryptographique **SHA-256** déclaré dans le `ServerProfile`.

## 4. Interactions Mobile-First & Personnalisation par Profil
- Au lieu d'imposer la saisie de commandes `/texte` au clavier virtuel, **NEXUS-MP** intègre nativement le `ContextualInteractionEngine` (proximité 3D + alignement caméra + états + RBAC) couplé au `RadialMenuEngine` et aux `ServerProfile` dynamiques.
- **Note de compatibilité** : Les scripts Lua écrits pour MTA:SA (qui appellent des fonctions liées aux IDs GTA ou à CEGUI comme `guiCreateWindow` / `engineLoadDFF`) ne sont **pas directement compatibles sans adaptation**. Les concepts événementiels (`nexus.onEvent`, `nexus.emitEvent`, ressources modulaires, permissions) conservent toutefois une ergonomie familière pour faciliter la création de serveurs Roleplay.
