#include "avocado/engine/transfer/gdrive_client.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>

namespace fs = std::filesystem;

namespace avocado {

std::vector<GDriveFile> GDriveClient::parse_files_json(const std::string& json) {
    std::vector<GDriveFile> out;
    size_t lb = json_find_key_value(json, "files");
    if (lb == std::string::npos || lb >= json.size() || json[lb] != '[') return out;

    size_t pos = lb + 1;
    while (pos < json.size()) {
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' ||
                                     json[pos] == '\n' || json[pos] == ',')) {
            ++pos;
        }
        if (pos >= json.size() || json[pos] == ']') break;
        if (json[pos] != '{') {
            ++pos;
            continue;
        }
        // Walk balanced braces while respecting JSON strings and escapes
        size_t ob = pos;
        int depth = 0;
        size_t cb = std::string::npos;
        for (size_t i = ob; i < json.size(); ++i) {
            if (json[i] == '"') {
                std::string dummy;
                size_t after = i;
                if (!json_read_string_at(json, i, dummy, &after)) break;
                i = after - 1;
            } else if (json[i] == '{') {
                ++depth;
            } else if (json[i] == '}') {
                --depth;
                if (depth == 0) { cb = i; break; }
            }
        }
        if (cb == std::string::npos) break;
        std::string item = json.substr(ob, cb - ob + 1);

        GDriveFile f;
        json_extract_str(item, "id", f.id);
        json_extract_str(item, "name", f.name);
        json_extract_str(item, "mimeType", f.mime_type);
        std::string sz_str;
        if (json_extract_str(item, "size", sz_str)) {
            f.size_bytes = std::strtoull(sz_str.c_str(), nullptr, 10);
        } else {
            json_extract_u64(item, "size", f.size_bytes);
        }
        if (!f.id.empty() && !f.name.empty()) out.push_back(std::move(f));
        pos = cb + 1;
    }
    return out;
}

std::string GDriveClient::extract_folder_id(const std::string& link_or_id) {
    // Trim surrounding whitespace
    size_t b = 0, e = link_or_id.size();
    while (b < e && std::isspace(static_cast<unsigned char>(link_or_id[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(link_or_id[e - 1]))) --e;
    std::string s = link_or_id.substr(b, e - b);
    if (s.empty()) return "";

    std::string cand = s;
    // Match .../folders/<ID>
    if (auto p = s.find("/folders/"); p != std::string::npos) {
        cand = s.substr(p + 9);
    } else if (auto p = s.find("?id="); p != std::string::npos) {
        cand = s.substr(p + 4);
    } else if (auto p = s.find("&id="); p != std::string::npos) {
        cand = s.substr(p + 4);
    } else if (auto p = s.find("/d/"); p != std::string::npos) {
        cand = s.substr(p + 3);
    }
    // Strip query string, fragment, or trailing slash
    for (size_t i = 0; i < cand.size(); ++i) {
        char c = cand[i];
        if (c == '?' || c == '#' || c == '&' || c == '/') {
            cand.resize(i);
            break;
        }
    }
    // Validate Google Drive ID charset [A-Za-z0-9_-]
    std::string clean;
    for (char c : cand) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') clean.push_back(c);
    }
    return clean;
}

std::string GDriveClient::target_subdir_for_file(const std::string& filename) {
    std::string ext = fs::path(filename).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".mp3" || ext == ".m3u" || ext == ".m3u8") return "audiobooks";
    if (ext == ".ttf") return "fonts";
    if (ext == ".ifo" || ext == ".idx" || ext == ".dict" || ext == ".dz") return "dict";
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg") return "wallpapers";
    return "books";
}

namespace {

std::string sanitize_drive_filename(const std::string& filename) {
    std::string raw = fs::path(filename).filename().string();
    std::string safe;
    safe.reserve(raw.size());
    for (unsigned char uc : raw) {
        if (uc == '/' || uc == '\\' || uc < 0x20 || uc == 0x7F) continue;
        safe.push_back(static_cast<char>(uc));
    }
    if (safe.empty() || safe == "." || safe == "..") return "";
    return safe;
}

}  // namespace

std::string GDriveClient::local_path_for_file(const std::string& sd_root, const std::string& filename) {
    std::string safe_name = sanitize_drive_filename(filename);
    if (safe_name.empty()) return "";
    return sd_root + "/" + target_subdir_for_file(safe_name) + "/" + safe_name;
}

bool GDriveClient::is_file_on_sd(const std::string& sd_root, const std::string& filename) {
    std::string safe_name = sanitize_drive_filename(filename);
    if (safe_name.empty()) return false;
    std::error_code ec;
    std::string primary = local_path_for_file(sd_root, safe_name);
    if (fs::exists(primary, ec)) return true;
    // Also check /music/ for MP3s
    std::string sub = target_subdir_for_file(safe_name);
    if (sub == "audiobooks" && fs::exists(sd_root + "/music/" + safe_name, ec)) return true;
    return false;
}

bool GDriveClient::list_folder(Hal& hal, const std::string& folder_id,
                               const std::string& api_key, const std::string& access_token,
                               std::vector<GDriveFile>& out, std::string* err_out) {
    out.clear();
    std::string fid = extract_folder_id(folder_id);
    if (fid.empty()) {
        if (err_out) *err_out = "Paste a Google Drive folder link in the Web Manager first";
        return false;
    }
    std::string base_url = "https://www.googleapis.com/drive/v3/files?q='" + fid +
                           "'+in+parents+and+trashed=false&fields=nextPageToken,files(id,name,mimeType,size)&pageSize=100";
    std::vector<std::string> headers;
    if (!access_token.empty()) {
        headers.push_back("Authorization: Bearer " + access_token);
    } else if (!api_key.empty()) {
        base_url += "&key=" + url_encode(api_key);
    } else {
        if (err_out) *err_out = "Missing Google Drive API key or OAuth token";
        return false;
    }

    std::string page_token;
    for (int page = 0; page < 10; ++page) {
        std::string url = base_url;
        if (!page_token.empty()) url += "&pageToken=" + url_encode(page_token);
        auto res = hal.http_request("GET", url, headers, "");
        if (res.status_code < 200 || res.status_code >= 300) {
            if (err_out) {
                *err_out = !res.error.empty() ? res.error
                                              : ("Drive HTTP " + std::to_string(res.status_code));
            }
            out.clear();
            return false;
        }
        auto chunk = parse_files_json(res.body);
        out.insert(out.end(), std::make_move_iterator(chunk.begin()), std::make_move_iterator(chunk.end()));
        page_token.clear();
        if (!json_extract_str(res.body, "nextPageToken", page_token) || page_token.empty()) break;
    }
    std::sort(out.begin(), out.end(), [](const GDriveFile& a, const GDriveFile& b) {
        if (a.is_folder() != b.is_folder()) return a.is_folder() > b.is_folder();
        std::string al = a.name, bl = b.name;
        std::transform(al.begin(), al.end(), al.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::transform(bl.begin(), bl.end(), bl.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return al < bl;
    });
    return true;
}

bool GDriveClient::download_file(Hal& hal, const GDriveFile& file,
                                 const std::string& api_key, const std::string& access_token,
                                 const std::string& sd_root, std::string* saved_path,
                                 std::string* err_out,
                                 TransferProgressCb progress_cb,
                                 const std::atomic<bool>* cancel_flag) {
    if (file.id.empty() || file.name.empty() || file.is_folder()) return false;
    if (file.mime_type.rfind("application/vnd.google-apps.", 0) == 0) {
        if (err_out) *err_out = "Cannot download native Google Workspace files";
        return false;
    }
    for (unsigned char c : file.id) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) {
            if (err_out) *err_out = "Invalid Drive file ID";
            return false;
        }
    }
    std::string url = "https://www.googleapis.com/drive/v3/files/" + file.id + "?alt=media";
    std::vector<std::string> headers;
    if (!access_token.empty()) headers.push_back("Authorization: Bearer " + access_token);
    else if (!api_key.empty()) url += "&key=" + url_encode(api_key);

    std::string safe_name = sanitize_drive_filename(file.name);
    if (safe_name.empty()) {
        if (err_out) *err_out = "Invalid Drive filename";
        return false;
    }
    std::string subdir = target_subdir_for_file(safe_name);
    std::error_code ec;
    fs::create_directories(sd_root + "/" + subdir, ec);

    std::string dst = sd_root + "/" + subdir + "/" + safe_name;
    std::string part = dst + ".part";
    if (!hal.http_download_file(url, headers, part, err_out, std::move(progress_cb), cancel_flag)) {
        fs::remove(part, ec);
        return false;
    }
    if (!atomic_replace_file(part, dst)) {
        fs::remove(part, ec);
        if (err_out) *err_out = "Failed to commit downloaded file";
        return false;
    }
    if (saved_path) *saved_path = dst;
    return true;
}

}  // namespace avocado
