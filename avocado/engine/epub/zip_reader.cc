#include "avocado/engine/epub/zip_reader.h"

#include <zlib.h>

#include <algorithm>
#include <climits>
#include <cstring>
#include <string_view>

namespace avocado {

namespace {

inline uint16_t rd16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

inline uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t fnv1a_64(std::string_view sv) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : sv) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

// Normalizes a ZIP path ('\'->'/', collapses '//' and '/./', drops leading './' and '/',
// percent-decodes %XX, ASCII-lowercases) into dst without extra allocations when cap suffices.
size_t normalize_zip_key_buf(std::string_view s, char* dst, size_t dst_cap) {
    size_t out_n = 0;
    auto push = [&](char c) {
        if (out_n < dst_cap) dst[out_n] = c;
        ++out_n;
    };
    const size_t n = s.size();
    size_t i = 0;
    while (i < n) {
        char c = s[i];
        if (c == '\\') c = '/';
        if (c == '/') {
            if (out_n == 0 || (out_n <= dst_cap && dst[out_n - 1] == '/')) {
                ++i;
                continue;
            }
            push('/');
            ++i;
            continue;
        }
        if (c == '.' && (out_n == 0 || (out_n <= dst_cap && dst[out_n - 1] == '/'))) {
            const char next = (i + 1 < n) ? (s[i + 1] == '\\' ? '/' : s[i + 1]) : '\0';
            if (next == '/') {
                i += 2;
                continue;
            }
            if (next == '\0') {
                ++i;
                continue;
            }
        }
        if (c == '%' && i + 2 < n) {
            const int h1 = hex_val(s[i + 1]);
            const int h2 = hex_val(s[i + 2]);
            if (h1 >= 0 && h2 >= 0) {
                c = static_cast<char>((h1 << 4) | h2);
                i += 2;
            }
        }
        unsigned char uc = static_cast<unsigned char>(c);
        if (uc >= 'A' && uc <= 'Z') uc = static_cast<unsigned char>(uc + 32);
        push(static_cast<char>(uc));
        ++i;
    }
    if (out_n > 1 && out_n <= dst_cap && dst[out_n - 1] == '/') {
        // Keep trailing '/' only if original ended with '/'; no change needed
    }
    return out_n;
}

std::string_view normalize_zip_key_view(std::string_view s, char* stack_buf, size_t stack_cap,
                                         std::string& heap_buf) {
    const size_t need = normalize_zip_key_buf(s, stack_buf, stack_cap);
    if (need <= stack_cap) {
        return std::string_view(stack_buf, need);
    }
    heap_buf.resize(need);
    normalize_zip_key_buf(s, heap_buf.data(), need);
    return heap_buf;
}

}  // namespace

ZipReader::~ZipReader() { close(); }

void ZipReader::close() {
    if (fp_) {
        std::fclose(fp_);
        fp_ = nullptr;
    }
    file_size_ = 0;
    std::vector<ZipIndexEntry>().swap(entries_);
    std::vector<char>().swap(name_arena_);
    std::vector<uint8_t>().swap(scratch_inbuf_);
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
    // Release the 65 KB EOCD tail buffer before allocating Central Directory.
    {
        std::vector<uint8_t>().swap(tail);
    }

    std::vector<uint8_t> cd(cd_size);
    if (std::fseek(fp_, static_cast<long>(cd_offset), SEEK_SET) != 0 ||
        std::fread(cd.data(), 1, cd.size(), fp_) != cd.size()) {
        close();
        return false;
    }

    const size_t est = std::min<size_t>(entry_count, cd.size() / 46u);
    entries_.reserve(est);
    name_arena_.reserve(est * 48u);
    char stack_buf[512];
    std::string heap_buf;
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
        const char* raw_name = reinterpret_cast<const char*>(&cd[pos + 46]);
        const uint32_t exact_off = static_cast<uint32_t>(name_arena_.size());
        name_arena_.insert(name_arena_.end(), raw_name, raw_name + name_len);
        std::replace(name_arena_.begin() + exact_off, name_arena_.end(), '\\', '/');
        const std::string_view exact_sv(&name_arena_[exact_off], name_len);
        const std::string_view norm_sv = normalize_zip_key_view(exact_sv, stack_buf, sizeof(stack_buf), heap_buf);
        const uint32_t norm_off = static_cast<uint32_t>(name_arena_.size());
        name_arena_.insert(name_arena_.end(), norm_sv.begin(), norm_sv.end());

        ZipIndexEntry idx_e;
        idx_e.hash = fnv1a_64(norm_sv);
        idx_e.norm_off = norm_off;
        idx_e.exact_off = exact_off;
        idx_e.norm_len = static_cast<uint16_t>(std::min<size_t>(norm_sv.size(), UINT16_MAX));
        idx_e.exact_len = name_len;
        idx_e.entry = e;
        entries_.push_back(idx_e);
        pos += 46 + name_len + extra_len + cmt_len;
    }
    finalize_index();
    return !entries_.empty();
}

void ZipReader::finalize_index() {
    auto key_view = [&](const ZipIndexEntry& z) {
        return std::string_view(&name_arena_[z.norm_off], z.norm_len);
    };
    std::stable_sort(entries_.begin(), entries_.end(), [&](const ZipIndexEntry& a, const ZipIndexEntry& b) {
        if (a.hash != b.hash) return a.hash < b.hash;
        if (a.norm_len != b.norm_len) return a.norm_len < b.norm_len;
        return key_view(a) < key_view(b);
    });
    // Keep first occurrence on duplicate normalized keys, matching unordered_map::emplace.
    size_t write_i = 0;
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (write_i > 0 && entries_[i].hash == entries_[write_i - 1].hash &&
            entries_[i].norm_len == entries_[write_i - 1].norm_len &&
            key_view(entries_[i]) == key_view(entries_[write_i - 1])) {
            continue;
        }
        entries_[write_i++] = entries_[i];
    }
    entries_.resize(write_i);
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
    name_arena_.reserve(entries.size() * 48u);
    char stack_buf[512];
    std::string heap_buf;
    for (const auto& kv : entries) {
        if (kv.second.local_hdr_offset < file_size_) {
            const uint32_t exact_off = static_cast<uint32_t>(name_arena_.size());
            const uint16_t exact_len = static_cast<uint16_t>(std::min<size_t>(kv.first.size(), UINT16_MAX));
            name_arena_.insert(name_arena_.end(), kv.first.data(), kv.first.data() + exact_len);
            const std::string_view norm_sv =
                normalize_zip_key_view(kv.first, stack_buf, sizeof(stack_buf), heap_buf);
            const uint32_t norm_off = static_cast<uint32_t>(name_arena_.size());
            name_arena_.insert(name_arena_.end(), norm_sv.begin(), norm_sv.end());

            ZipIndexEntry idx_e;
            idx_e.hash = fnv1a_64(norm_sv);
            idx_e.norm_off = norm_off;
            idx_e.exact_off = exact_off;
            idx_e.norm_len = static_cast<uint16_t>(std::min<size_t>(norm_sv.size(), UINT16_MAX));
            idx_e.exact_len = exact_len;
            idx_e.entry = kv.second;
            entries_.push_back(idx_e);
        }
    }
    finalize_index();
    return !entries_.empty();
}

const ZipEntry* ZipReader::find_entry_ptr(const std::string& name) const {
    if (name.empty() || entries_.empty()) return nullptr;
    char stack_buf[512];
    std::string heap_buf;
    const std::string_view target = normalize_zip_key_view(name, stack_buf, sizeof(stack_buf), heap_buf);
    const uint64_t h = fnv1a_64(target);
    const uint16_t tlen = static_cast<uint16_t>(std::min<size_t>(target.size(), UINT16_MAX));
    auto it = std::lower_bound(entries_.begin(), entries_.end(), h,
                               [](const ZipIndexEntry& z, uint64_t hv) { return z.hash < hv; });
    while (it != entries_.end() && it->hash == h) {
        if (it->norm_len == tlen &&
            std::string_view(&name_arena_[it->norm_off], it->norm_len) == target) {
            return &it->entry;
        }
        ++it;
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
    for (const auto& z : entries_) {
        out.emplace_back(&name_arena_[z.exact_off], z.exact_len);
    }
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
    const size_t want_in = std::min<uint32_t>(std::max<uint32_t>(1u, e.comp_size), kChunkBytes);
    if (scratch_inbuf_.size() < want_in) scratch_inbuf_.resize(want_in);
    uint32_t rem = e.comp_size;
    int rc = Z_OK;
    bool read_ok = true;
    while (rem > 0 && rc == Z_OK) {
        const uint32_t want = std::min<uint32_t>(rem, static_cast<uint32_t>(want_in));
        if (std::fread(scratch_inbuf_.data(), 1, want, fp_) != want) {
            read_ok = false;
            break;
        }
        rem -= want;
        zs.next_in = scratch_inbuf_.data();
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
