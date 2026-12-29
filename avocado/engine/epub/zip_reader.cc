#include "avocado/engine/epub/zip_reader.h"

#include <zlib.h>

#include <algorithm>
#include <climits>
#include <cstring>

namespace avocado {

namespace {

inline uint16_t rd16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

inline uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

}  // namespace

ZipReader::~ZipReader() { close(); }

void ZipReader::close() {
    if (fp_) {
        std::fclose(fp_);
        fp_ = nullptr;
    }
    file_size_ = 0;
    entries_.clear();
}

bool ZipReader::open(const std::string& path) {
    close();
    fp_ = std::fopen(path.c_str(), "rb");
    if (!fp_) return false;

    if (std::fseek(fp_, 0, SEEK_END) != 0) {
        close();
        return false;
    }
    long file_size = std::ftell(fp_);
    if (file_size < 22) {
        close();
        return false;
    }
    file_size_ = static_cast<uint64_t>(file_size);

    // Search tail (up to 65 KB + 22 bytes) for EOCD signature 0x06054b50
    long tail_len = std::min<long>(file_size, 65557);
    std::vector<uint8_t> tail(static_cast<size_t>(tail_len));
    if (std::fseek(fp_, file_size - tail_len, SEEK_SET) != 0 ||
        std::fread(tail.data(), 1, tail.size(), fp_) != tail.size()) {
        close();
        return false;
    }

    long eocd_pos = -1;
    for (long i = tail_len - 22; i >= 0; --i) {
        if (rd32(&tail[static_cast<size_t>(i)]) == 0x06054b50u) {
            eocd_pos = i;
            break;
        }
    }
    if (eocd_pos < 0) {
        close();
        return false;
    }

    const uint8_t* eocd = &tail[static_cast<size_t>(eocd_pos)];
    uint16_t entry_count = rd16(eocd + 10);
    uint32_t cd_size = rd32(eocd + 12);
    uint32_t cd_offset = rd32(eocd + 16);

    constexpr uint32_t kMaxCdBytes = 8u * 1024u * 1024u;
    if (cd_size > kMaxCdBytes ||
        static_cast<uint64_t>(cd_offset) + static_cast<uint64_t>(cd_size) > static_cast<uint64_t>(file_size)) {
        close();
        return false;
    }

    std::vector<uint8_t> cd(cd_size);
    if (std::fseek(fp_, static_cast<long>(cd_offset), SEEK_SET) != 0 ||
        std::fread(cd.data(), 1, cd.size(), fp_) != cd.size()) {
        close();
        return false;
    }

    entries_.reserve(entry_count);
    size_t pos = 0;
    while (pos + 46 <= cd.size()) {
        if (rd32(&cd[pos]) != 0x02014b50u) break;
        ZipEntry e;
        e.method = rd16(&cd[pos + 10]);
        e.comp_size = rd32(&cd[pos + 20]);
        e.uncomp_size = rd32(&cd[pos + 24]);
        uint16_t name_len = rd16(&cd[pos + 28]);
        uint16_t extra_len = rd16(&cd[pos + 30]);
        uint16_t cmt_len = rd16(&cd[pos + 32]);
        e.local_hdr_offset = rd32(&cd[pos + 42]);

        if (pos + 46 + name_len > cd.size()) break;
        std::string name(reinterpret_cast<const char*>(&cd[pos + 46]), name_len);
        entries_.emplace(std::move(name), e);
        pos += 46 + name_len + extra_len + cmt_len;
    }
    return !entries_.empty();
}

bool ZipReader::open_indexed(const std::string& path,
                             const std::vector<std::pair<std::string, ZipEntry>>& entries) {
    close();
    if (entries.empty()) return false;
    fp_ = std::fopen(path.c_str(), "rb");
    if (!fp_) return false;
    if (std::fseek(fp_, 0, SEEK_END) != 0) {
        close();
        return false;
    }
    long fsz = std::ftell(fp_);
    if (fsz < 22) {
        close();
        return false;
    }
    file_size_ = static_cast<uint64_t>(fsz);
    entries_.reserve(entries.size());
    for (const auto& kv : entries) {
        if (kv.second.local_hdr_offset < file_size_) {
            entries_.emplace(kv.first, kv.second);
        }
    }
    return !entries_.empty();
}

bool ZipReader::has_entry(const std::string& name) const {
    return entries_.find(name) != entries_.end();
}

bool ZipReader::get_entry(const std::string& name, ZipEntry& out) const {
    auto it = entries_.find(name);
    if (it == entries_.end()) return false;
    out = it->second;
    return true;
}

uint32_t ZipReader::entry_uncomp_size(const std::string& name) const {
    auto it = entries_.find(name);
    return (it == entries_.end()) ? 0u : it->second.uncomp_size;
}

std::vector<std::string> ZipReader::list_entries() const {
    std::vector<std::string> out;
    out.reserve(entries_.size());
    for (const auto& kv : entries_) out.push_back(kv.first);
    return out;
}

bool ZipReader::read_entry(const std::string& name, std::vector<uint8_t>& out) const {
    out.clear();
    if (!fp_) return false;
    auto it = entries_.find(name);
    if (it == entries_.end()) return false;

    const ZipEntry& e = it->second;
    // Sanity guard against corrupt/absurd entries
#ifdef AVOCADO_TARGET_ESP32S31
    constexpr uint32_t kMaxEntryBytes = 8u * 1024u * 1024u;
#else
    constexpr uint32_t kMaxEntryBytes = 32u * 1024u * 1024u;
#endif
    if (e.uncomp_size > kMaxEntryBytes || e.comp_size > kMaxEntryBytes) return false;

    const uint64_t lhdr_off = static_cast<uint64_t>(e.local_hdr_offset);
    if (lhdr_off > static_cast<uint64_t>(LONG_MAX) || lhdr_off + 30u > file_size_) {
        return false;
    }

    uint8_t lhdr[30];
    if (std::fseek(fp_, static_cast<long>(lhdr_off), SEEK_SET) != 0 ||
        std::fread(lhdr, 1, sizeof(lhdr), fp_) != sizeof(lhdr) ||
        rd32(lhdr) != 0x04034b50u) {
        return false;
    }

    uint16_t name_len = rd16(lhdr + 26);
    uint16_t extra_len = rd16(lhdr + 28);
    if (lhdr_off + 30u + static_cast<uint64_t>(name_len) + static_cast<uint64_t>(extra_len) > file_size_) {
        return false;
    }
    if (std::fseek(fp_, name_len + extra_len, SEEK_CUR) != 0) return false;

    if (e.method == 0) {
        out.resize(e.uncomp_size);
        if (e.uncomp_size == 0) return true;
        return std::fread(out.data(), 1, out.size(), fp_) == out.size();
    }

    if (e.method != 8) return false;  // Only STORE (0) and DEFLATE (8)
    if (e.uncomp_size == 0) return true;
    out.resize(e.uncomp_size);
    return read_entry_raw(name, nullptr, &out);
}

bool ZipReader::read_entry_raw(const std::string& name, std::string* dst_str, std::vector<uint8_t>* dst_vec) const {
    auto it = entries_.find(name);
    if (it == entries_.end()) return false;
    const ZipEntry& e = it->second;
    uint8_t* out_data = dst_str ? reinterpret_cast<uint8_t*>(dst_str->data())
                                : (dst_vec ? dst_vec->data() : nullptr);
    const size_t out_cap = dst_str ? dst_str->size() : (dst_vec ? dst_vec->size() : 0);
    if (!out_data || out_cap == 0) return false;

    z_stream zs{};
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
        if (dst_str) dst_str->clear();
        if (dst_vec) dst_vec->clear();
        return false;
    }
    zs.next_out = out_data;
    zs.avail_out = static_cast<uInt>(out_cap);

    static constexpr uint32_t kChunkBytes = 16u * 1024u;
    std::vector<uint8_t> inbuf(std::min<uint32_t>(std::max<uint32_t>(1u, e.comp_size), kChunkBytes));
    uint32_t rem = e.comp_size;
    int rc = Z_OK;
    bool read_ok = true;
    while (rem > 0 && rc == Z_OK) {
        const uint32_t want = std::min<uint32_t>(rem, static_cast<uint32_t>(inbuf.size()));
        if (std::fread(inbuf.data(), 1, want, fp_) != want) {
            read_ok = false;
            break;
        }
        rem -= want;
        zs.next_in = inbuf.data();
        zs.avail_in = static_cast<uInt>(want);
        rc = inflate(&zs, rem == 0 ? Z_FINISH : Z_NO_FLUSH);
        if (rc == Z_BUF_ERROR && zs.avail_in == 0 && rem > 0) {
            rc = Z_OK;
        }
    }
    if (read_ok && rc == Z_OK) {
        rc = inflate(&zs, Z_FINISH);
    }
    const uLong total_out = zs.total_out;
    inflateEnd(&zs);
    if (!read_ok || rc != Z_STREAM_END) {
        if (dst_str) dst_str->clear();
        if (dst_vec) dst_vec->clear();
        return false;
    }
    if (dst_str) dst_str->resize(total_out);
    if (dst_vec) dst_vec->resize(total_out);
    return true;
}

bool ZipReader::read_entry_prefix(const std::string& name, std::vector<uint8_t>& out, size_t max_bytes) const {
    out.clear();
    if (!fp_ || max_bytes == 0) return false;
    auto it = entries_.find(name);
    if (it == entries_.end()) return false;
    const ZipEntry& e = it->second;
#ifdef AVOCADO_TARGET_ESP32S31
    constexpr uint32_t kMaxEntryBytes = 8u * 1024u * 1024u;
#else
    constexpr uint32_t kMaxEntryBytes = 32u * 1024u * 1024u;
#endif
    if (e.uncomp_size > kMaxEntryBytes || e.comp_size > kMaxEntryBytes) return false;

    const uint64_t lhdr_off = static_cast<uint64_t>(e.local_hdr_offset);
    if (lhdr_off > static_cast<uint64_t>(LONG_MAX) || lhdr_off + 30u > file_size_) return false;
    uint8_t lhdr[30];
    if (std::fseek(fp_, static_cast<long>(lhdr_off), SEEK_SET) != 0 ||
        std::fread(lhdr, 1, sizeof(lhdr), fp_) != sizeof(lhdr) ||
        rd32(lhdr) != 0x04034b50u) {
        return false;
    }
    const uint16_t name_len = rd16(lhdr + 26);
    const uint16_t extra_len = rd16(lhdr + 28);
    if (lhdr_off + 30u + static_cast<uint64_t>(name_len) + static_cast<uint64_t>(extra_len) > file_size_) return false;
    if (std::fseek(fp_, name_len + extra_len, SEEK_CUR) != 0) return false;

    const size_t want_out = std::min<size_t>(max_bytes, e.uncomp_size);
    if (want_out == 0) return true;
    if (e.method == 0) {
        out.resize(want_out);
        return std::fread(out.data(), 1, out.size(), fp_) == out.size();
    }
    if (e.method != 8) return false;

    out.resize(want_out);
    z_stream zs{};
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
        out.clear();
        return false;
    }
    zs.next_out = out.data();
    zs.avail_out = static_cast<uInt>(out.size());
    uint8_t inbuf[2048];
    uint32_t rem = e.comp_size;
    int rc = Z_OK;
    while (rem > 0 && zs.avail_out > 0 && rc == Z_OK) {
        const uint32_t want = std::min<uint32_t>(rem, static_cast<uint32_t>(sizeof(inbuf)));
        if (std::fread(inbuf, 1, want, fp_) != want) {
            inflateEnd(&zs);
            out.clear();
            return false;
        }
        rem -= want;
        zs.next_in = inbuf;
        zs.avail_in = static_cast<uInt>(want);
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc == Z_BUF_ERROR && zs.avail_in == 0 && rem > 0) rc = Z_OK;
    }
    const uLong total_out = zs.total_out;
    inflateEnd(&zs);
    if (total_out == 0) {
        out.clear();
        return false;
    }
    out.resize(total_out);
    return true;
}

bool ZipReader::read_entry(const std::string& name, std::string& out) const {
    out.clear();
    if (!fp_) return false;
    auto it = entries_.find(name);
    if (it == entries_.end()) return false;
    const ZipEntry& e = it->second;
#ifdef AVOCADO_TARGET_ESP32S31
    constexpr uint32_t kMaxEntryBytes = 8u * 1024u * 1024u;
#else
    constexpr uint32_t kMaxEntryBytes = 32u * 1024u * 1024u;
#endif
    if (e.uncomp_size > kMaxEntryBytes || e.comp_size > kMaxEntryBytes) return false;

    const uint64_t lhdr_off = static_cast<uint64_t>(e.local_hdr_offset);
    if (lhdr_off > static_cast<uint64_t>(LONG_MAX) || lhdr_off + 30u > file_size_) return false;
    uint8_t lhdr[30];
    if (std::fseek(fp_, static_cast<long>(lhdr_off), SEEK_SET) != 0 ||
        std::fread(lhdr, 1, sizeof(lhdr), fp_) != sizeof(lhdr) ||
        rd32(lhdr) != 0x04034b50u) {
        return false;
    }
    const uint16_t name_len = rd16(lhdr + 26);
    const uint16_t extra_len = rd16(lhdr + 28);
    if (lhdr_off + 30u + static_cast<uint64_t>(name_len) + static_cast<uint64_t>(extra_len) > file_size_) {
        return false;
    }
    if (std::fseek(fp_, name_len + extra_len, SEEK_CUR) != 0) return false;
    if (e.uncomp_size == 0) return true;
    out.resize(e.uncomp_size);
    if (e.method == 0) {
        if (std::fread(out.data(), 1, out.size(), fp_) != out.size()) {
            out.clear();
            return false;
        }
        return true;
    }
    if (e.method != 8) {
        out.clear();
        return false;
    }
    return read_entry_raw(name, &out, nullptr);
}

}  // namespace avocado
