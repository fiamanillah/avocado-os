#include "avocado/engine/epub/reader_settings.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>

namespace fs = std::filesystem;

namespace avocado {

namespace {

std::string to_lower_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string clean_tsv(std::string s) {
    for (char& c : s) {
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    }
    return s;
}

}  // namespace

const char* StatusBarConfig::slot_name(StatusSlot s) {
    switch (s) {
        case StatusSlot::None: return "Off";
        case StatusSlot::Title: return "Book title";
        case StatusSlot::Chapter: return "Chapter";
        case StatusSlot::Clock: return "Clock";
        case StatusSlot::Page: return "Page";
        case StatusSlot::Percent: return "Percent";
        case StatusSlot::TimeLeft: return "Time left";
        case StatusSlot::TimeAndPct: return "Time & %";
        case StatusSlot::Battery: return "Battery";
        case StatusSlot::WifiAndBat: return "Wi-Fi & Bat";
        case StatusSlot::Frontlight: return "Frontlight";
        case StatusSlot::Wifi: return "Wi-Fi";
        case StatusSlot::Bluetooth: return "Bluetooth";
        default: return "Off";
    }
}

StatusSlot StatusBarConfig::cycle_slot(StatusSlot cur, int delta) {
    constexpr int kN = static_cast<int>(StatusSlot::Count);
    int v = (static_cast<int>(cur) + delta) % kN;
    if (v < 0) v += kN;
    return static_cast<StatusSlot>(v);
}

std::string StatusBarConfig::serialize_zones(const std::array<StatusSlot, 3>& zones) {
    return std::to_string(static_cast<int>(zones[0])) + "," +
           std::to_string(static_cast<int>(zones[1])) + "," +
           std::to_string(static_cast<int>(zones[2]));
}

std::array<StatusSlot, 3> StatusBarConfig::parse_zones(const std::string& csv,
                                                       const std::array<StatusSlot, 3>& fallback) {
    if (csv.empty()) return fallback;
    std::array<StatusSlot, 3> out = fallback;
    int idx = 0;
    size_t pos = 0;
    while (pos <= csv.size() && idx < 3) {
        size_t comma = csv.find(',', pos);
        std::string tok = (comma == std::string::npos) ? csv.substr(pos) : csv.substr(pos, comma - pos);
        pos = (comma == std::string::npos) ? (csv.size() + 1u) : (comma + 1u);
        if (tok.empty()) continue;
        int v = std::atoi(tok.c_str());
        if (v >= 0 && v < static_cast<int>(StatusSlot::Count)) {
            out[static_cast<size_t>(idx)] = static_cast<StatusSlot>(v);
        }
        ++idx;
    }
    return (idx == 3) ? out : fallback;
}

int estimate_minutes_left(int remaining_pages, int words_per_page, int wpm) {
    if (remaining_pages <= 0) return 0;
    int words = remaining_pages * std::max(40, words_per_page);
    int rate = std::max(60, wpm);
    return std::max(1, (words + rate - 1) / rate);
}

VocabularyStore::VocabularyStore(std::string settings_dir)
    : settings_dir_(std::move(settings_dir)) {}

std::string VocabularyStore::file_path() const {
    return settings_dir_ + "/vocabulary.tsv";
}

void VocabularyStore::load() {
    if (loaded_) return;
    loaded_ = true;
    entries_.clear();

    std::string raw;
    if (!read_file_str(file_path(), raw)) return;
    for_each_line(raw, [&](const std::string& line) {
        if (line.empty() || line[0] == '#') return;
        std::vector<std::string> cols;
        size_t start = 0;
        while (start <= line.size()) {
            size_t tab = line.find('\t', start);
            if (tab == std::string::npos) {
                cols.push_back(line.substr(start));
                break;
            }
            cols.push_back(line.substr(start, tab - start));
            start = tab + 1;
        }
        if (cols.size() < 2 || cols[0].empty()) return;
        VocabEntry e;
        e.word = std::move(cols[0]);
        e.definition = std::move(cols[1]);
        if (cols.size() >= 6) {
            e.reps = static_cast<uint16_t>(std::min<unsigned long>(
                std::strtoul(cols[2].c_str(), nullptr, 10), 65535ul));
            e.interval_days = static_cast<uint16_t>(std::min<unsigned long>(
                std::strtoul(cols[3].c_str(), nullptr, 10), 365ul));
            e.due_serial = std::strtoll(cols[4].c_str(), nullptr, 10);
            unsigned long ease = std::strtoul(cols[5].c_str(), nullptr, 10);
            e.ease_x100 = static_cast<uint16_t>(std::clamp<unsigned long>(ease == 0 ? 250ul : ease, 130ul, 300ul));
        }
        entries_.push_back(std::move(e));
    });
}

bool VocabularyStore::contains(const std::string& word) const {
    std::string lw = to_lower_str(word);
    for (const auto& e : entries_) {
        if (to_lower_str(e.word) == lw) return true;
    }
    return false;
}

bool VocabularyStore::add_word(const std::string& word, const std::string& definition) {
    load();
    if (word.empty()) return false;
    if (contains(word)) return true;
    std::string short_def = clean_tsv(definition);
    if (short_def.size() > 420) {
        size_t cut = 420;
        while (cut > 0 && (static_cast<unsigned char>(short_def[cut]) & 0xC0) == 0x80) --cut;
        short_def.resize(cut);
    }
    entries_.push_back({clean_tsv(word), std::move(short_def)});
    return save();
}

uint16_t VocabularyStore::preview_next_interval(const VocabEntry& e, uint8_t quality) {
    if (quality == 0) return 0;
    const uint16_t ease = std::clamp<uint16_t>(e.ease_x100, 130, 300);
    if (quality == 1) {  // Good
        if (e.reps == 0) return 1;
        if (e.reps == 1) return 3;
        uint32_t next = (static_cast<uint32_t>(e.interval_days) * ease + 50u) / 100u;
        return static_cast<uint16_t>(std::clamp<uint32_t>(next, static_cast<uint32_t>(e.interval_days) + 1u, 365u));
    }
    // Easy (quality >= 2)
    if (e.reps == 0) return 4;
    uint32_t base = std::max<uint32_t>(e.interval_days, 1u);
    uint32_t next = (base * ease * 13u + 500u) / 1000u;
    return static_cast<uint16_t>(std::clamp<uint32_t>(next, base + 2u, 365u));
}

bool VocabularyStore::review_word(const std::string& word, uint8_t quality, int64_t today_serial, bool persist) {
    if (!loaded_) load();
    std::string lw = to_lower_str(word);
    for (auto& e : entries_) {
        if (to_lower_str(e.word) != lw) continue;
        uint16_t next_iv = preview_next_interval(e, quality);
        if (quality == 0) {
            e.reps = 0;
            e.interval_days = 0;
            e.due_serial = today_serial;
            e.ease_x100 = static_cast<uint16_t>(std::max(130, static_cast<int>(e.ease_x100) - 20));
        } else if (quality == 1) {
            e.reps = static_cast<uint16_t>(std::min<int>(e.reps + 1, 65535));
            e.interval_days = next_iv;
            e.due_serial = today_serial + next_iv;
        } else {
            e.reps = static_cast<uint16_t>(std::min<int>(e.reps + 1, 65535));
            e.interval_days = next_iv;
            e.ease_x100 = static_cast<uint16_t>(std::min(300, static_cast<int>(e.ease_x100) + 15));
            e.due_serial = today_serial + next_iv;
        }
        return persist ? save() : true;
    }
    return false;
}

size_t VocabularyStore::due_count(int64_t today_serial) const {
    size_t n = 0;
    for (const auto& e : entries_) {
        if (e.due_serial <= today_serial) ++n;
    }
    return n;
}

size_t VocabularyStore::mastered_count() const {
    size_t n = 0;
    for (const auto& e : entries_) {
        if (e.interval_days >= 14) ++n;
    }
    return n;
}

bool VocabularyStore::remove_word(const std::string& word) {
    load();
    std::string lw = to_lower_str(word);
    auto before = entries_.size();
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [&](const VocabEntry& e) { return to_lower_str(e.word) == lw; }),
                   entries_.end());
    if (entries_.size() == before) return false;
    return save();
}

bool VocabularyStore::save() const {
    std::error_code ec;
    fs::create_directories(settings_dir_, ec);
    std::string dst = file_path();
    std::string tmp = dst + ".tmp";
    StrBuf sb;
    sb.add("# avocado vocabulary v2\n");
    for (const auto& e : entries_) {
        sb.add(clean_tsv(e.word)).ch('\t').add(clean_tsv(e.definition)).ch('\t')
          .fmt("%u\t%u\t%lld\t%u\n", static_cast<unsigned>(e.reps),
               static_cast<unsigned>(e.interval_days),
               static_cast<long long>(e.due_serial),
               static_cast<unsigned>(e.ease_x100));
    }
    if (!write_file_str(tmp, sb.str())) return false;
    return atomic_replace_file(tmp, dst);
}

}  // namespace avocado
