/*****************************************************************************
 *  mta_port/renderware — Implémentation résolution de chemins (Linux/Android)
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "mta_port/rw_path_util.hpp"

#include <algorithm>
#include <cctype>
#include <vector>

namespace mta_port::rw {

std::string toLowerAscii(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (char c : input) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string trimWhitespace(std::string_view input) {
    std::size_t start = 0;
    while (start < input.size() && std::isspace(static_cast<unsigned char>(input[start]))) {
        ++start;
    }
    std::size_t end = input.size();
    while (end > start && std::isspace(static_cast<unsigned char>(input[end - 1]))) {
        --end;
    }
    return std::string(input.substr(start, end - start));
}

std::filesystem::path resolveCaseInsensitivePath(
    const std::filesystem::path& root,
    std::string_view relativePath) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (root.empty() || !fs::exists(root, ec)) {
        return {};
    }

    // Normalise '\' -> '/' et découpe en segments
    std::vector<std::string> segments;
    std::string current;
    for (char c : relativePath) {
        if (c == '\\' || c == '/') {
            if (!current.empty()) {
                segments.push_back(std::move(current));
                current.clear();
            }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty()) {
        segments.push_back(std::move(current));
    }

    fs::path cur = root;
    for (const auto& seg : segments) {
        if (seg == ".") {
            continue;
        }
        if (seg == "..") {
            // Sécurité anti-traversal : interdit de sortir de root
            return {};
        }
        // Essai direct (rapide sur Windows ou quand la casse correspond)
        fs::path direct = cur / seg;
        if (fs::exists(direct, ec)) {
            cur = std::move(direct);
            continue;
        }
        // Fallback insensible à la casse (essentiel sur Linux / Android)
        const std::string targetLower = toLowerAscii(seg);
        bool matched = false;
        if (fs::is_directory(cur, ec)) {
            for (const auto& entry : fs::directory_iterator(cur, ec)) {
                if (ec) {
                    break;
                }
                const std::string name = entry.path().filename().string();
                if (toLowerAscii(name) == targetLower) {
                    cur = entry.path();
                    matched = true;
                    break;
                }
            }
        }
        if (!matched) {
            return {};
        }
    }
    return fs::exists(cur, ec) ? cur : fs::path{};
}

std::filesystem::path detectGtaDataRoot(const std::filesystem::path& userDir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (userDir.empty() || !fs::exists(userDir, ec) || !fs::is_directory(userDir, ec)) {
        return {};
    }

    // 1. Racine directe : <userDir>/data/gta.dat
    if (!resolveCaseInsensitivePath(userDir, "data/gta.dat").empty()) {
        return userDir;
    }

    // 2. Sous-dossier `files/` (cas standard après extraction de files.zip GTA:SA Android)
    const fs::path filesSub = resolveCaseInsensitivePath(userDir, "files");
    if (!filesSub.empty() && fs::is_directory(filesSub, ec)) {
        if (!resolveCaseInsensitivePath(filesSub, "data/gta.dat").empty()) {
            return filesSub;
        }
    }

    // 3. Sous-dossier `gta_sa/` ou `gta_sa/files/`
    const fs::path gtaSaSub = resolveCaseInsensitivePath(userDir, "gta_sa");
    if (!gtaSaSub.empty() && fs::is_directory(gtaSaSub, ec)) {
        if (!resolveCaseInsensitivePath(gtaSaSub, "data/gta.dat").empty()) {
            return gtaSaSub;
        }
        const fs::path nestedFiles = resolveCaseInsensitivePath(gtaSaSub, "files");
        if (!nestedFiles.empty() && !resolveCaseInsensitivePath(nestedFiles, "data/gta.dat").empty()) {
            return nestedFiles;
        }
    }

    return {};
}

}  // namespace mta_port::rw
