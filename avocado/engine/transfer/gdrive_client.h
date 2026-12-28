#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "avocado/hal/avocado_hal.h"

namespace avocado {

struct GDriveFile {
    std::string id;
    std::string name;
    std::string mime_type;
    uint64_t size_bytes = 0;
    bool is_folder() const { return mime_type == "application/vnd.google-apps.folder"; }
};

// Lightweight Google Drive v3 REST client (shared folder + public API key / OAuth token).
class GDriveClient {
public:
    // Parse Google Drive v3 /files JSON listing response (pure, unit-testable).
    static std::vector<GDriveFile> parse_files_json(const std::string& json);

    // Extract raw Google Drive Folder ID from either a full share link or a plain ID.
    static std::string extract_folder_id(const std::string& link_or_id);

    // Pick destination SD subdirectory automatically by file extension.
    static std::string target_subdir_for_file(const std::string& filename);

    // Compute exact SD card path for a Drive file & check if already downloaded on SD.
    static std::string local_path_for_file(const std::string& sd_root, const std::string& filename);
    static bool is_file_on_sd(const std::string& sd_root, const std::string& filename);

    // List files inside a Google Drive folder (using either OAuth access_token or public api_key).
    static bool list_folder(Hal& hal, const std::string& folder_id,
                            const std::string& api_key, const std::string& access_token,
                            std::vector<GDriveFile>& out, std::string* err_out = nullptr);

    // Stream-download a Drive file atomically (.part -> rename) into the right SD folder.
    static bool download_file(Hal& hal, const GDriveFile& file,
                              const std::string& api_key, const std::string& access_token,
                              const std::string& sd_root, std::string* saved_path = nullptr,
                              std::string* err_out = nullptr,
                              TransferProgressCb progress_cb = nullptr,
                              const std::atomic<bool>* cancel_flag = nullptr);
};

}  // namespace avocado
