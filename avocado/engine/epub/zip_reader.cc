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

void ZipReader::close_file_only() {
    if (fp_) {
        std::fclose(fp_);
        fp_ = nullptr;
    }
}

bool ZipReader::reopen_file_only(const std::string& path) {
    if (fp_) return true;
    if (entries_.empty()) return open(path);
    fp_ = std::fopen(path.c_str(), "rb");
    return fp_ != nullptr;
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

    entries_.reserve(std::min<size_t>(entry_count, cd.size() / 46u));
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
        std::replace(name.begin(), name.end(), '\\', '/');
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

const ZipEntry* ZipReader::find_entry_ptr(const std::string& name) const {
    if (name.empty()) return nullptr;
    auto it = entries_.find(name);
    if (it != entries_.end()) return &it->second;

    std::string norm = name;
    std::replace(norm.begin(), norm.end(), '\\', '/');
    while (norm.size() >= 2 && norm[0] == '.' && norm[1] == '/') norm.erase(0, 2);
    if (!norm.empty() && norm[0] == '/') norm.erase(0, 1);
    if (norm != name) {
        it = entries_.find(norm);
        if (it != entries_.end()) return &it->second;
    }

    auto ieq_ascii = [](const std::string& a, const std::string& b) -> bool {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            unsigned char ca = static_cast<unsigned char>(a[i]);
            unsigned char cb = static_cast<unsigned char>(b[i]);
            if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + 32);
            if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + 32);
            if (ca != cb) return false;
        }
        return true;
    };
    auto hex_dec = [](const std::string& s) -> std::string {
        std::string out;
        out.reserve(s.size());
        auto hv = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
            if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
            return -1;
        };
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '%' && i + 2 < s.size()) {
                int h1 = hv(s[i + 1]);
                int h2 = hv(s[i + 2]);
                if (h1 >= 0 && h2 >= 0) {
                    out.push_back(static_cast<char>((h1 << 4) | h2));
                    i += 2;
                    continue;
                }
            }
            out.push_back(s[i]);
        }
        return out;
    };

    for (const auto& kv : entries_) {
        if (ieq_ascii(kv.first, norm)) return &kv.second;
        if (kv.first.find('%') != std::string::npos && ieq_ascii(hex_dec(kv.first), norm)) {
            return &kv.second;
        }
    }
    return nullptr;
}

bool ZipReader::has_entry(const std::string& name) const {
    return find_entry_ptr(name) != nullptr;
}

bool ZipReader::get_entry(const std::string& name, ZipEntry& out) const {
    const ZipEntry* e = find_entry_ptr(name);
    if (!e) return false;
    out = *e;
    return true;
}

uint32_t ZipReader::entry_uncomp_size(const std::string& name) const {
    const ZipEntry* e = find_entry_ptr(name);
    return e ? e->uncomp_size : 0u;
}

std::vector<std::string> ZipReader::list_entries() const {
    std::vector<std::string> out;
    out.reserve(entries_.size());
    for (const auto& kv : entries_) out.push_back(kv.first);
    return out;
}

bool ZipReader::prepare_entry_read(const std::string& name, ZipEntry& out_entry) const {
    if (!fp_) return false;
    const ZipEntry* ep = find_entry_ptr(name);
    if (!ep) return false;

    const ZipEntry& e = *ep;
    // Sanity guard against corrupt entries & ZIP bombs (deflate max ~1032:1)
#ifdef AVOCADO_TARGET_ESP32S31
    constexpr uint32_t kMaxEntryBytes = 8u * 1024u * 1024u;
#else
    constexpr uint32_t kMaxEntryBytes = 32u * 1024u * 1024u;
#endif
    if (e.uncomp_size > kMaxEntryBytes || e.comp_size > kMaxEntryBytes) return false;
    if (e.method == 0) {
        if (e.uncomp_size != e.comp_size) return false;
    } else if (e.method == 8) {
        const uint64_t max_uncomp = static_cast<uint64_t>(std::max<uint32_t>(1u, e.comp_size)) * 1032ULL + 64ULL;
        if (static_cast<uint64_t>(e.uncomp_size) > max_uncomp) return false;
    } else {
        return false;
    }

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

    const uint16_t name_len = rd16(lhdr + 26);
    const uint16_t extra_len = rd16(lhdr + 28);
    const uint64_t data_off = lhdr_off + 30u + static_cast<uint64_t>(name_len) + static_cast<uint64_t>(extra_len);
    if (data_off > file_size_ || data_off + static_cast<uint64_t>(e.comp_size) > file_size_) {
        return false;
    }
    if (std::fseek(fp_, name_len + extra_len, SEEK_CUR) != 0) return false;
    out_entry = e;
    return true;
}

bool ZipReader::read_entry(const std::string& name, std::vector<uint8_t>& out) const {
    out.clear();
    ZipEntry e{};
    if (!prepare_entry_read(name, e)) return false;
    if (e.uncomp_size == 0) return true;
    out.resize(e.uncomp_size);
    if (e.method == 0) {
        if (std::fread(out.data(), 1, out.size(), fp_) != out.size()) {
            out.clear();
            return false;
        }
        return true;
    }
    return read_entry_raw(e, nullptr, &out);
}

bool ZipReader::read_entry_raw(const ZipEntry& e, std::string* dst_str, std::vector<uint8_t>* dst_vec) const {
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
    const ZipEntry* ep = find_entry_ptr(name);
    if (!ep) return false;
    const ZipEntry& e = *ep;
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
    ZipEntry e{};
    if (!prepare_entry_read(name, e)) return false;
    if (e.uncomp_size == 0) return true;
    out.resize(e.uncomp_size);
    if (e.method == 0) {
        if (std::fread(out.data(), 1, out.size(), fp_) != out.size()) {
            out.clear();
            return false;
        }
        return true;
    }
    return read_entry_raw(e, &out, nullptr);
}

}  // namespace avocado
