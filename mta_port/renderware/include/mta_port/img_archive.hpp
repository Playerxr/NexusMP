/*****************************************************************************
 *  mta_port/renderware — Lecteur open-source d'archives RenderWare IMG v2 (VER2)
 *  Compatible avec models/gta3.img (PC) et texdb/gta3.img, gta_int.img,
 *  player.img (GTA:SA Mobile).
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#include "mta_port/rw_types.hpp"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace mta_port::rw {

class ImgArchive {
public:
    ImgArchive() = default;
    ~ImgArchive() = default;

    ImgArchive(const ImgArchive&) = delete;
    ImgArchive& operator=(const ImgArchive&) = delete;
    ImgArchive(ImgArchive&&) = delete;
    ImgArchive& operator=(ImgArchive&&) = delete;

    bool open(const std::filesystem::path& imgPath, int archiveIndex = 0);
    void close();

    bool isOpen() const noexcept { return !m_entries.empty(); }
    const std::filesystem::path& path() const noexcept { return m_path; }
    std::size_t entryCount() const noexcept { return m_entries.size(); }

    const RwImgEntry* findEntry(const std::string& nameLower) const;
    bool readEntryBytes(const std::string& nameLower, std::vector<uint8_t>& outBytes) const;

    // Retourne les noms en minuscule de toutes les entrées se terminant par extLower (ex: ".ipl")
    std::vector<std::string> listEntriesWithExtension(const std::string& extLower) const;

private:
    std::filesystem::path m_path;
    uint64_t m_fileSize{0};
    std::unordered_map<std::string, RwImgEntry> m_entries;
    mutable std::mutex m_ioMutex;
};

}  // namespace mta_port::rw
