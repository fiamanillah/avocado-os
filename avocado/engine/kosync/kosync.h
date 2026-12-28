#pragma once

#include <cstdint>
#include <string>

#include "avocado/hal/avocado_hal.h"

namespace avocado {

struct KoSyncProgress {
    std::string document_hash;
    std::string progress_xpath;
    float percentage = 0.0f;  // 0.0 .. 1.0
    std::string device = "avocado-metalio";
    int64_t timestamp = 0;
};

// KOReader Sync (KoSync) protocol client + exact partial-MD5 document hasher.
class KoSyncClient {
public:
    static std::string md5_hex(const uint8_t* data, size_t len);
    static std::string md5_string(const std::string& s);

    // Exact KOReader partialMD5 algorithm (1024-byte samples at 1024 << (2*i), i=-1..10).
    static std::string document_partial_md5(const std::string& file_path);
    static std::string document_filename_md5(const std::string& file_path);

    static bool verify_auth(Hal& hal, const std::string& server_url,
                            const std::string& user, const std::string& pass,
                            std::string* err_out = nullptr);

    static bool push_progress(Hal& hal, const std::string& server_url,
                              const std::string& user, const std::string& pass,
                              const KoSyncProgress& prog, std::string* err_out = nullptr);

    static bool pull_progress(Hal& hal, const std::string& server_url,
                              const std::string& user, const std::string& pass,
                              const std::string& doc_hash, KoSyncProgress& out,
                              std::string* err_out = nullptr);
};

}  // namespace avocado
