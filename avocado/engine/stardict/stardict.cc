#include "avocado/engine/stardict/stardict.h"
#include "avocado/core/avocado_util.h"

#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace avocado {

namespace {

inline uint16_t rd16le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

inline uint32_t rd32be(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

inline uint64_t rd64be(const uint8_t* p) {
    return (static_cast<uint64_t>(rd32be(p)) << 32) | rd32be(p + 4);
}

inline unsigned char fast_ascii_lower(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c | 0x20u) : c;
}

// StarDict index ordering: zero-allocation case-insensitive ASCII compare against lowercased b.
int stardict_cmp_sv(std::string_view a, std::string_view lower_b) {
    const size_t n = std::min(a.size(), lower_b.size());
    for (size_t i = 0; i < n; ++i) {
        const unsigned char ca = fast_ascii_lower(static_cast<unsigned char>(a[i]));
        const unsigned char cb = static_cast<unsigned char>(lower_b[i]);
        if (ca < cb) return -1;
        if (ca > cb) return 1;
    }
    if (a.size() < lower_b.size()) return -1;
    if (a.size() > lower_b.size()) return 1;
    return 0;
}

}  // namespace

StarDict::~StarDict() { close(); }

void StarDict::close() {
    if (idx_fp_) {
        std::fclose(idx_fp_);
        idx_fp_ = nullptr;
    }
    if (dict_fp_) {
        std::fclose(dict_fp_);
        dict_fp_ = nullptr;
    }
    anchors_.clear();
    cached_blk_off_ = UINT64_MAX;
    cached_blk_.clear();
    for (size_t i = 0; i < kDzCacheSlots; ++i) {
        dz_cache_[i].idx = SIZE_MAX;
        dz_cache_[i].stamp = 0;
        dz_cache_[i].uncomp.clear();
    }
    dz_stamp_ = 0;
    cached_dz_comp_.clear();
    dz_chunk_offsets_.clear();
    dz_chunk_sizes_.clear();
    bookname_.clear();
    word_count_ = 0;
    idx_size_ = 0;
    offset_64bit_ = false;
    is_dictzip_ = false;
}

bool StarDict::open(const std::string& ifo_path) {
    close();
    std::string ifo_raw;
    if (!read_file_str(ifo_path, ifo_raw)) return false;

    for_each_line(ifo_raw, [&](const std::string& line) {
        auto eq = line.find('=');
        if (eq == std::string::npos) return;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (k == "bookname") bookname_ = v;
        else if (k == "wordcount") word_count_ = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10));
        else if (k == "idxfilesize") idx_size_ = std::strtoull(v.c_str(), nullptr, 10);
        else if (k == "idxoffsetbits" && v == "64") offset_64bit_ = true;
    });

    fs::path p(ifo_path);
    std::string stem = (p.parent_path() / p.stem()).string();
    if (bookname_.empty()) bookname_ = p.stem().string();

    idx_fp_ = std::fopen((stem + ".idx").c_str(), "rb");
    if (!idx_fp_) {
        close();
        return false;
    }

    std::error_code ec;
    if (fs::exists(stem + ".dict", ec)) {
        dict_fp_ = std::fopen((stem + ".dict").c_str(), "rb");
        is_dictzip_ = false;
        if (!dict_fp_) {
            close();
            return false;
        }
    } else if (fs::exists(stem + ".dict.dz", ec)) {
        dict_fp_ = std::fopen((stem + ".dict.dz").c_str(), "rb");
        is_dictzip_ = true;
        if (!dict_fp_ || !parse_dictzip_header()) {
            close();
            return false;
        }
    } else {
        close();
        return false;
    }

    // Build compact sparse index (every 64th word) in a single buffered streaming pass
    constexpr uint32_t kStride = 64;
    if (std::fseek(idx_fp_, 0, SEEK_END) != 0) {
        close();
        return false;
    }
    long idx_end = std::ftell(idx_fp_);
    if (idx_end <= 0) {
        close();
        return false;
    }
    idx_size_ = static_cast<uint64_t>(idx_end);
    std::fseek(idx_fp_, 0, SEEK_SET);

    std::vector<uint8_t> buf(65536);
    uint64_t file_pos = 0;
    size_t buf_len = 0;
    size_t buf_pos = 0;
    uint32_t count = 0;
    const size_t tail_bytes = offset_64bit_ ? 12 : 8;

    auto ensure_bytes = [&](size_t need) -> bool {
        if (buf_len - buf_pos >= need) return true;
        size_t rem = buf_len - buf_pos;
        if (rem > 0 && buf_pos > 0) std::memmove(buf.data(), buf.data() + buf_pos, rem);
        buf_pos = 0;
        buf_len = rem;
        size_t got = std::fread(buf.data() + buf_len, 1, buf.size() - buf_len, idx_fp_);
        buf_len += got;
        return buf_len >= need;
    };

    const uint64_t max_possible_entries = idx_size_ / (1u + tail_bytes);
    const uint64_t est_entries = (word_count_ > 0) ? std::min<uint64_t>(word_count_, max_possible_entries) : max_possible_entries;
    anchors_.reserve(static_cast<size_t>(std::min<uint64_t>((est_entries / kStride) + 16u, 131072u)));
    while (file_pos < idx_size_) {
        if (!ensure_bytes(256) && buf_len == buf_pos) break;
        const uint8_t* nul = static_cast<const uint8_t*>(
            std::memchr(buf.data() + buf_pos, 0, buf_len - buf_pos));
        if (!nul) {
            const size_t prev_rem = buf_len - buf_pos;
            (void)ensure_bytes(buf.size() / 2);
            if (buf_len - buf_pos <= prev_rem) break;
            nul = static_cast<const uint8_t*>(
                std::memchr(buf.data() + buf_pos, 0, buf_len - buf_pos));
            if (!nul) break;
        }
        size_t wlen = static_cast<size_t>(nul - (buf.data() + buf_pos));
        size_t entry_len = wlen + 1 + tail_bytes;
        if (!ensure_bytes(entry_len)) break;

        if ((count % kStride) == 0) {
            std::string w(reinterpret_cast<const char*>(buf.data() + buf_pos), wlen);
            for (char& ch : w) {
                if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
            }
            anchors_.push_back({std::move(w), file_pos});
        }
        buf_pos += entry_len;
        file_pos += entry_len;
        ++count;
    }

    if (word_count_ == 0) word_count_ = count;
    if (anchors_.empty()) {
        close();
        return false;
    }
    return true;
}

bool StarDict::parse_dictzip_header() {
    uint8_t hdr[10];
    if (std::fread(hdr, 1, 10, dict_fp_) != 10) return false;
    if (hdr[0] != 0x1F || hdr[1] != 0x8B || hdr[2] != 8) return false;
    uint8_t flg = hdr[3];
    if (!(flg & 0x04)) return false;  // Dictzip requires FEXTRA (RA subfield)

    uint8_t xlen_b[2];
    if (std::fread(xlen_b, 1, 2, dict_fp_) != 2) return false;
    uint16_t xlen = rd16le(xlen_b);
    std::vector<uint8_t> extra(xlen);
    if (std::fread(extra.data(), 1, xlen, dict_fp_) != xlen) return false;

    bool found_ra = false;
    size_t p = 0;
    while (p + 4 <= extra.size()) {
        uint8_t si1 = extra[p], si2 = extra[p + 1];
        uint16_t slen = rd16le(&extra[p + 2]);
        p += 4;
        if (si1 == 'R' && si2 == 'A' && p + slen <= extra.size() && slen >= 6) {
            dz_chunk_len_ = rd16le(&extra[p + 2]);
            uint16_t chcnt = rd16le(&extra[p + 4]);
            const uint16_t avail_ch = static_cast<uint16_t>((slen - 6) / 2);
            const uint16_t actual_ch = std::min(chcnt, avail_ch);
            dz_chunk_sizes_.resize(actual_ch);
            dz_chunk_offsets_.resize(actual_ch);
            uint32_t acc = 0;
            for (uint16_t i = 0; i < actual_ch; ++i) {
                dz_chunk_sizes_[i] = rd16le(&extra[p + 6 + i * 2]);
                dz_chunk_offsets_[i] = acc;
                acc += dz_chunk_sizes_[i];
            }
            found_ra = (actual_ch > 0);
            break;
        }
        p += slen;
    }
    if (!found_ra || dz_chunk_len_ == 0) return false;

    // Skip optional FNAME, FCOMMENT, FHCRC
    auto skip_zstr = [&]() {
        int c;
        while ((c = std::fgetc(dict_fp_)) != EOF && c != 0) {}
    };
    if (flg & 0x08) skip_zstr();
    if (flg & 0x10) skip_zstr();
    if (flg & 0x02) std::fseek(dict_fp_, 2, SEEK_CUR);

    const long data_off = std::ftell(dict_fp_);
    if (data_off < 0) return false;
    dz_data_offset_ = static_cast<uint64_t>(data_off);
    return true;
}

bool StarDict::read_dictzip_range(uint64_t offset, uint32_t size, std::string& out) const {
    out.clear();
    if (size == 0 || dz_chunk_len_ == 0) return false;
    size_t first_chunk = static_cast<size_t>(offset / dz_chunk_len_);
    size_t last_chunk = static_cast<size_t>((offset + size - 1) / dz_chunk_len_);
    if (last_chunk >= dz_chunk_offsets_.size()) return false;

    std::string sliced;
    if (first_chunk != last_chunk) out.clear();
    for (size_t c = first_chunk; c <= last_chunk; ++c) {
        DzCacheSlot* slot = nullptr;
        for (size_t i = 0; i < kDzCacheSlots; ++i) {
            if (dz_cache_[i].idx == c) {
                slot = &dz_cache_[i];
                break;
            }
        }
        if (slot) {
            slot->stamp = ++dz_stamp_;
        } else {
            DzCacheSlot* victim = &dz_cache_[0];
            if (victim->idx != SIZE_MAX) {
                for (size_t i = 1; i < kDzCacheSlots; ++i) {
                    if (dz_cache_[i].idx == SIZE_MAX) {
                        victim = &dz_cache_[i];
                        break;
                    }
                    if (dz_cache_[i].stamp < victim->stamp) {
                        victim = &dz_cache_[i];
                    }
                }
            }
            victim->idx = SIZE_MAX;
            uint16_t csz = dz_chunk_sizes_[c];
            cached_dz_comp_.resize(csz);
            if (std::fseek(dict_fp_, static_cast<long>(dz_data_offset_ + dz_chunk_offsets_[c]), SEEK_SET) != 0 ||
                std::fread(cached_dz_comp_.data(), 1, csz, dict_fp_) != csz) {
                return false;
            }
            z_stream zs{};
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
                return false;
            }
            victim->uncomp.clear();
            uint8_t step_buf[4096];
            zs.next_in = cached_dz_comp_.data();
            zs.avail_in = csz;
            int zrc = Z_OK;
            for (;;) {
                zs.next_out = step_buf;
                zs.avail_out = static_cast<uInt>(sizeof(step_buf));
                zrc = inflate(&zs, Z_SYNC_FLUSH);
                const size_t have = sizeof(step_buf) - zs.avail_out;
                if (have > 0) victim->uncomp.append(reinterpret_cast<const char*>(step_buf), have);
                if (zrc != Z_OK || zs.avail_out != 0) break;
            }
            inflateEnd(&zs);
            if (zrc != Z_OK && zrc != Z_STREAM_END) {
                victim->uncomp.clear();
                return false;
            }
            victim->idx = c;
            victim->stamp = ++dz_stamp_;
            slot = victim;
        }
        const uint64_t chunk_base = static_cast<uint64_t>(c) * dz_chunk_len_;
        const size_t chunk_off = (offset > chunk_base) ? static_cast<size_t>(offset - chunk_base) : 0;
        const size_t want_rem = size - sliced.size();
        if (chunk_off >= slot->uncomp.size()) {
            out.clear();
            return false;
        }
        const size_t take = std::min(want_rem, slot->uncomp.size() - chunk_off);
        if (first_chunk == last_chunk) {
            if (take < size) return false;
            out.assign(slot->uncomp, chunk_off, size);
            return true;
        }
        if (sliced.capacity() < size) sliced.reserve(size);
        sliced.append(slot->uncomp, chunk_off, take);
    }

    if (sliced.size() != size) return false;
    out = std::move(sliced);
    return true;
}

bool StarDict::read_definition(uint64_t offset, uint32_t size, std::string& out) const {
    if (size == 0 || size > 65536) return false;
    if (is_dictzip_) return read_dictzip_range(offset, size, out);

    out.resize(size);
    if (std::fseek(dict_fp_, static_cast<long>(offset), SEEK_SET) != 0 ||
        std::fread(out.data(), 1, size, dict_fp_) != size) {
        out.clear();
        return false;
    }
    return true;
}

bool StarDict::lookup_exact(const std::string& lower_key, DictEntry& out) const {
    if (!is_open() || anchors_.empty() || lower_key.empty()) return false;

    // Binary search sparse anchors; include preceding block if anchor matches lower_key
    // so duplicate/case-variant headwords right before an anchor are never skipped.
    size_t lo = 0, hi = anchors_.size();
    while (lo + 1 < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (anchors_[mid].key_lower < lower_key) lo = mid;
        else hi = mid;
    }
    const size_t scan_lo = (lo > 0 && hi < anchors_.size() && anchors_[hi].key_lower == lower_key)
                               ? lo
                               : ((lo > 0 && anchors_[lo].key_lower == lower_key) ? lo - 1 : lo);
    size_t scan_hi = scan_lo + 1;
    while (scan_hi < anchors_.size() && anchors_[scan_hi].key_lower <= lower_key) ++scan_hi;

    uint64_t start_off = anchors_[scan_lo].idx_offset;
    uint64_t end_off = (scan_hi < anchors_.size()) ? anchors_[scan_hi].idx_offset : idx_size_;
    if (end_off <= start_off || end_off - start_off > 262144u) {
        end_off = std::min(idx_size_, start_off + 65536u);
    }

    if (cached_blk_off_ != start_off) {
        const size_t blk_sz = static_cast<size_t>(end_off - start_off);
        cached_blk_.resize(blk_sz);
        if (std::fseek(idx_fp_, static_cast<long>(start_off), SEEK_SET) != 0 ||
            std::fread(cached_blk_.data(), 1, blk_sz, idx_fp_) != blk_sz) {
            cached_blk_off_ = UINT64_MAX;
            cached_blk_.clear();
            return false;
        }
        cached_blk_off_ = start_off;
    }
    const auto& block = cached_blk_;

    const size_t tail_bytes = offset_64bit_ ? 12 : 8;
    size_t p = 0;
    while (p < block.size()) {
        const uint8_t* nul = static_cast<const uint8_t*>(
            std::memchr(block.data() + p, 0, block.size() - p));
        if (!nul) break;
        size_t wlen = static_cast<size_t>(nul - (block.data() + p));
        if (p + wlen + 1 + tail_bytes > block.size()) break;

        std::string_view w(reinterpret_cast<const char*>(block.data() + p), wlen);
        const uint8_t* meta = block.data() + p + wlen + 1;
        uint64_t off = offset_64bit_ ? rd64be(meta) : rd32be(meta);
        uint32_t sz = offset_64bit_ ? rd32be(meta + 8) : rd32be(meta + 4);
        p += wlen + 1 + tail_bytes;

        int cmp = stardict_cmp_sv(w, lower_key);
        if (cmp == 0) {
            out.headword = std::string(w);
            out.dict_name = bookname_;
            return read_definition(off, sz, out.definition);
        }
        if (cmp > 0) break;
    }
    return false;
}

std::string StarDict::clean_word(const std::string& raw) {
    std::string s = raw;
    auto is_trim = [](unsigned char c) {
        return std::isspace(c) || std::ispunct(c);
    };
    auto strip_edge = [&](const char* tok) -> bool {
        size_t len = std::strlen(tok);
        bool did = false;
        if (s.size() >= len && s.compare(0, len, tok) == 0) { s.erase(0, len); did = true; }
        if (s.size() >= len && s.compare(s.size() - len, len, tok) == 0) { s.erase(s.size() - len); did = true; }
        return did;
    };
    bool changed = true;
    while (changed && !s.empty()) {
        changed = false;
        size_t a = 0, b = s.size();
        while (a < b && is_trim(static_cast<unsigned char>(s[a]))) ++a;
        while (b > a && is_trim(static_cast<unsigned char>(s[b - 1]))) --b;
        if (a > 0 || b < s.size()) {
            s = s.substr(a, b - a);
            changed = true;
        }
        for (const char* t : {"\xe2\x80\x9c", "\xe2\x80\x9d", "\xe2\x80\x98", "\xe2\x80\x99", "\xe2\x80\x94", "\xe2\x80\x93"}) {
            if (strip_edge(t)) changed = true;
        }
    }
    // Strip possessive 's
    if (s.size() > 2 && s.substr(s.size() - 2) == "'s") s.resize(s.size() - 2);
    return lower_ascii(s);
}

bool StarDict::lookup(const std::string& raw_word, DictEntry& out) const {
    std::string w = clean_word(raw_word);
    if (w.empty()) return false;
    if (lookup_exact(w, out)) return true;

    // Lightweight English inflection fallback reusing one scratch candidate buffer.
    std::string cand;
    cand.reserve(w.size() + 2);
    auto try_stem = [&](size_t prefix_len, const char* suffix) {
        cand.assign(w, 0, prefix_len);
        if (suffix) cand.append(suffix);
        return cand.size() >= 2 && lookup_exact(cand, out);
    };
    auto ends_with = [&](const char* suf, size_t n) {
        return w.size() > n && w.compare(w.size() - n, n, suf, n) == 0;
    };
    if (w.size() > 4 && ends_with("ies", 3) && try_stem(w.size() - 3, "y")) return true;
    if (w.size() > 4 && ends_with("ied", 3) && try_stem(w.size() - 3, "y")) return true;
    if (w.size() > 4 && ends_with("ing", 3)) {
        const size_t bl = w.size() - 3;
        if (try_stem(bl, nullptr) || try_stem(bl, "e")) return true;
        if (bl >= 2 && w[bl - 1] == w[bl - 2] && try_stem(bl - 1, nullptr)) return true;
    }
    if (w.size() > 3 && ends_with("ed", 2)) {
        const size_t bl = w.size() - 2;
        if (try_stem(bl, nullptr) || try_stem(bl, "e")) return true;
        if (bl >= 2 && w[bl - 1] == w[bl - 2] && try_stem(bl - 1, nullptr)) return true;
    }
    if (w.size() > 3 && ends_with("es", 2) && try_stem(w.size() - 2, nullptr)) return true;
    if (w.size() > 2 && w.back() == 's' && try_stem(w.size() - 1, nullptr)) return true;
    if (w.size() > 4 && ends_with("ly", 2) && try_stem(w.size() - 2, nullptr)) return true;
    return false;
}

}  // namespace avocado
