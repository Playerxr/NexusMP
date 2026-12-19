/*****************************************************************************
 *  mta_port/renderware — Résolution de chemins insensible à la casse (Linux/Android)
 *  Résout les chemins Windows de gta.dat (ex: DATA\MAPS\LA\LAe2.IDE) vers le
 *  système de fichiers sensible à la casse Android/Linux.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace mta_port::rw {

std::string toLowerAscii(std::string_view input);
std::string trimWhitespace(std::string_view input);

// Détecte automatiquement la racine GTA:SA (gère <dir>/data/gta.dat et <dir>/files/data/gta.dat).
// Retourne un chemin vide si aucun gta.dat n'est trouvé.
std::filesystem::path detectGtaDataRoot(const std::filesystem::path& userDir);

// Résout un chemin relatif style Windows/POSIX sous `root` sans tenir compte de la casse.
// Retourne un chemin vide si le fichier/dossier n'existe pas.
std::filesystem::path resolveCaseInsensitivePath(
    const std::filesystem::path& root,
    std::string_view relativePath);

}  // namespace mta_port::rw
