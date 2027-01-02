#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace avocado {

struct ZipEntry {
    uint16_t method = 0;
    uint32_t comp_size = 0;
    uint32_t uncomp_size = 0;
    uint32_t local_hdr_offset = 0;
};

// Lightweight streaming ZIP reader (zlib only, zero disk extraction).
class ZipReader {
public:
    ZipReader() = default;
    ~ZipReader();

    ZipReader(const ZipReader&) = delete;
    ZipReader& operator=(const ZipReader&) = delete;

    bool open(const std::string& path);
    // Fast-path open using pre-computed chapter/resource offsets (skips EOCD + full CD scan).
    bool open_indexed(const std::string& path,
                      const std::vector<std::pair<std::string, ZipEntry>>& entries);
    void close();
    void close_file_only();
    bool reopen_file_only(const std::string& path);
    bool is_open() const { return fp_ != nullptr; }

    bool has_entry(const std::string& name) const;
    bool get_entry(const std::string& name, ZipEntry& out) const;
    uint32_t entry_uncomp_size(const std::string& name) const;
    bool read_entry(const std::string& name, std::string& out) const;
    bool read_entry(const std::string& name, std::vector<uint8_t>& out) const;
    bool read_entry_prefix(const std::string& name, std::vector<uint8_t>& out, size_t max_bytes) const;
    std::vector<std::string> list_entries() const;

private:
    const ZipEntry* find_entry_ptr(const std::string& name) const;
    bool prepare_entry_read(const std::string& name, ZipEntry& out_entry) const;
    bool read_entry_raw(const ZipEntry& e, std::string* dst_str, std::vector<uint8_t>* dst_vec) const;
    void finalize_index();

    FILE* fp_ = nullptr;
    uint64_t file_size_ = 0;
    struct ZipIndexEntry {
        uint64_t hash = 0;
        uint32_t norm_off = 0;
        uint32_t exact_off = 0;
        uint16_t norm_len = 0;
        uint16_t exact_len = 0;
        ZipEntry entry;
    };
    std::vector<char> name_arena_;
    std::vector<ZipIndexEntry> entries_;
    mutable std::vector<uint8_t> scratch_inbuf_;
};

}  // namespace avocado
