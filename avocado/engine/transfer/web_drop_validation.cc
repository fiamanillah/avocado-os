#include "avocado/engine/transfer/web_drop_server.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/transfer/gdrive_client.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

namespace avocado {

std::string WebDropServer::auto_dest_for_filename(const std::string& filename) {
    std::string ext = lower_ext(filename);
    if (ext == ".epub" || ext == ".txt") return "books";
    if (ext == ".mp3" || ext == ".m3u" || ext == ".m3u8") return "audiobooks";
    if (ext == ".ttf") return "fonts";
    if (ext == ".jpg" || ext == ".jpeg" || ext == ".png") return "wallpapers";
    if (ext == ".ifo" || ext == ".idx" || ext == ".dict" || ext == ".dz") return "dict";
    return "";
}

bool WebDropServer::validate_file_suitability(const std::string& dest, const std::string& filename,
                                              const std::string& path_on_disk, std::string& out_note) {
    std::string ext = lower_ext(filename);
    std::ifstream f(path_on_disk, std::ios::binary);
    if (!f.good()) {
        out_note = "Could not read uploaded file";
        return false;
    }
    unsigned char hdr[16] = {};
    f.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    std::streamsize n = f.gcount();
    if (n <= 0) {
        out_note = "Empty file rejected";
        return false;
    }

    if (ext == ".epub") {
        if (n >= 4 && hdr[0] == 'P' && hdr[1] == 'K' && (hdr[2] == 3 || hdr[2] == 5)) {
            out_note = "Valid EPUB -> queued for E-Ink cover pre-cache";
            return true;
        }
        out_note = "Unsuitable EPUB (missing ZIP signature)";
        return false;
    }
    if (ext == ".txt") {
        for (std::streamsize i = 0; i < n; ++i) {
            if (hdr[i] == 0) {
                out_note = "Unsuitable TXT (binary data detected)";
                return false;
            }
        }
        out_note = "Valid TXT book -> indexed in Library";
        return true;
    }
    if (ext == ".mp3") {
        bool id3 = (n >= 3 && hdr[0] == 'I' && hdr[1] == 'D' && hdr[2] == '3');
        bool sync = (n >= 2 && hdr[0] == 0xFF && (hdr[1] & 0xE0) == 0xE0);
        if (id3 || sync) {
            out_note = "Valid MP3 -> queued for artwork pre-cache";
            return true;
        }
        out_note = "Unsuitable MP3 (no ID3/MPEG frame header)";
        return false;
    }
    if (ext == ".m3u" || ext == ".m3u8") {
        for (std::streamsize i = 0; i < n; ++i) {
            if (hdr[i] == 0) {
                out_note = "Unsuitable playlist (binary data detected)";
                return false;
            }
        }
        out_note = "Valid M3U playlist -> saved to /audiobooks/";
        return true;
    }
    if (ext == ".jpg" || ext == ".jpeg") {
        if (n >= 2 && hdr[0] == 0xFF && hdr[1] == 0xD8) {
            out_note = "Valid JPEG wallpaper -> ready for E-Ink dithering";
            return true;
        }
        out_note = "Invalid JPEG header";
        return false;
    }
    if (ext == ".png") {
        if (n >= 4 && hdr[0] == 0x89 && hdr[1] == 'P' && hdr[2] == 'N' && hdr[3] == 'G') {
            out_note = "Valid PNG wallpaper -> ready for E-Ink dithering";
            return true;
        }
        out_note = "Invalid PNG header";
        return false;
    }
    if (ext == ".otf") {
        out_note = "CFF .otf fonts disabled for flash savings; please convert to .ttf";
        return false;
    }
    if (ext == ".ttf") {
        bool ttf = (n >= 4 && ((hdr[0] == 0 && hdr[1] == 1 && hdr[2] == 0 && hdr[3] == 0) ||
                               (hdr[0] == 't' && hdr[1] == 'r' && hdr[2] == 'u' && hdr[3] == 'e') ||
                               (hdr[0] == 't' && hdr[1] == 't' && hdr[2] == 'c' && hdr[3] == 'f')));
        if (ttf) {
            out_note = "Valid TTF font -> ready in Fonts Settings";
            return true;
        }
        out_note = "Invalid TTF font file header";
        return false;
    }
    if (dest == "dict" && (ext == ".ifo" || ext == ".idx" || ext == ".dict" || ext == ".dz")) {
        out_note = "StarDict pack file saved to /dict/";
        return true;
    }
    out_note = "Unsupported format '" + ext + "' for Avocado OS";
    return false;
}

std::string WebDropServer::sanitize_rel_subpath(const std::string& raw) {
    std::string out;
    size_t i = 0;
    while (i < raw.size()) {
        while (i < raw.size() && (raw[i] == '/' || raw[i] == '\\')) ++i;
        size_t j = i;
        while (j < raw.size() && raw[j] != '/' && raw[j] != '\\') ++j;
        std::string seg = raw.substr(i, j - i);
        i = j;
        if (seg.empty() || seg == "." || seg == "..") continue;
        std::string clean;
        for (unsigned char uc : seg) {
            if (uc < 0x20 || uc == 0x7F) continue;
            clean.push_back(static_cast<char>(uc));
        }
        if (clean.empty() || clean == "." || clean == "..") continue;
        if (!out.empty()) out.push_back('/');
        out += clean;
    }
    return out;
}

std::string WebDropServer::sanitize_filename(const std::string& raw) const {
    std::string name = fs::path(raw).filename().string();
    std::string clean;
    for (unsigned char uc : name) {
        if (uc == '/' || uc == '\\' || uc == '"' || uc == ';' || uc < 0x20 || uc == 0x7F) continue;
        clean.push_back(static_cast<char>(uc));
    }
    if (clean.empty() || clean == "." || clean == "..") return "";
    if (clean.size() > 180) {
        std::string ext = fs::path(clean).extension().string();
        if (ext.size() < 16 && ext.size() < clean.size()) {
            clean = clean.substr(0, 180 - ext.size()) + ext;
        } else {
            clean.resize(180);
        }
    }
    return clean;
}


}  // namespace avocado
