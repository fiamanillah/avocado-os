#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace avocado {

struct DictEntry {
    std::string headword;
    std::string definition;
    std::string dict_name;
};

// Memory-bounded offline StarDict (.ifo + .idx + .dict / .dict.dz) engine.
// Keeps only every 64th word in RAM (~60 KB for 175k words) for <2 ms SD lookups.
class StarDict {
public:
    StarDict() = default;
    ~StarDict();

    StarDict(const StarDict&) = delete;
    StarDict& operator=(const StarDict&) = delete;

    bool open(const std::string& ifo_path);
    void close();
    bool is_open() const { return idx_fp_ != nullptr && dict_fp_ != nullptr; }

    const std::string& name() const { return bookname_; }
    uint32_t word_count() const { return word_count_; }

    // Looks up word with automatic punctuation stripping + English inflection fallback.
    bool lookup(const std::string& raw_word, DictEntry& out) const;

    static std::string clean_word(const std::string& raw);

private:
    struct SparseAnchor {
        std::string key_lower;
        uint64_t idx_offset = 0;
    };

    bool lookup_exact(const std::string& lower_key, DictEntry& out) const;
    bool read_definition(uint64_t offset, uint32_t size, std::string& out) const;
    bool parse_dictzip_header();
    bool read_dictzip_range(uint64_t offset, uint32_t size, std::string& out) const;

    FILE* idx_fp_ = nullptr;
    FILE* dict_fp_ = nullptr;
    std::string bookname_;
    uint32_t word_count_ = 0;
    uint64_t idx_size_ = 0;
    bool offset_64bit_ = false;
    bool is_dictzip_ = false;

    // Dictzip chunk table (empty for plain .dict)
    uint16_t dz_chunk_len_ = 0;
    uint64_t dz_data_offset_ = 0;
    std::vector<uint32_t> dz_chunk_offsets_;
    std::vector<uint16_t> dz_chunk_sizes_;

    // Bounded LRU caches eliminate repeated SD reads & zlib setup across stem/inflection retries in lookup().
    mutable uint64_t cached_blk_off_ = UINT64_MAX;
    mutable std::vector<uint8_t> cached_blk_;
    static constexpr size_t kDzCacheSlots = 4;
    struct DzCacheSlot {
        size_t idx = SIZE_MAX;
        uint64_t stamp = 0;
        std::string uncomp;
    };
    mutable DzCacheSlot dz_cache_[kDzCacheSlots]{};
    mutable uint64_t dz_stamp_ = 0;
    mutable std::vector<uint8_t> cached_dz_comp_;

    std::vector<SparseAnchor> anchors_;
};

}  // namespace avocado
