# Spécification `ServerProfile` v1.0 (`nexus_config`)

Chaque serveur NEXUS-MP publie un profil déclaratif JSON permettant de personnaliser intégralement l'identité visuelle, le HUD, les permissions RBAC, les actions contextuelles et les menus radiaux du client Android sans modifier le moteur central.

## Contrôles de Validation (`ProfileValidator`)
1. **Versionnage SemVer** : `schema_version` doit être au format `1.x.y` ; `profile_version` doit respecter `MAJOR.MINOR.PATCH`.
2. **Sécurité des Identifiants** : `identity.server_id`, les noms de rôles, les `actionId`, les `menuId` et les noms de `allowed_resources` sont restreints à `[A-Za-z0-9_.-]` et rejettent toute séquence `..`.
3. **Validation Graphique** : Toutes les couleurs du thème sont vérifiées au format hexadécimal `#RRGGBB` ou `#RRGGBBAA` ; `ui_scale` est borné dans `[0.5, 2.5]`.
4. **Bornes Gameplay Anti-Abus** :
   - `max_walk_speed_mps` $\in (0.1, 15.0]$
   - `max_sprint_speed_mps` $\in [\text{walk}, 25.0]$
   - `interaction_radius_m` $\in (0.5, 25.0]$
5. **Graphe Acyclique des Menus Radiaux** : Chaque segment radial (`slice`) doit pointer soit vers un `action_id` existant, soit vers un `submenu_id` existant. Un parcours DFS tricolore rejette tout cycle de sous-menus (`A -> B -> A`).
6. **Intégrité Cryptographique** : Lors de la réception réseau (`ServerWelcome`), le client vérifie le condensat **SHA-256** du profil ainsi que les condensats SHA-256 des ressources Lua autorisées.
