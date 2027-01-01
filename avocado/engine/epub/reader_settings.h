#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace avocado {

enum class StatusSlot : uint8_t {
    None = 0,
    Title,
    Chapter,
    Clock,
    Page,
    Percent,
    TimeLeft,
    TimeAndPct,
    Battery,
    WifiAndBat,
    Frontlight,
    Wifi,
    Bluetooth,
    Count
};

// True 3-Zone (Left | Center | Right) customizable Reader Top & Footer status bars.
// Guarantees geometric centering of Center slots (Title / Chapter) with clean width budgets.
struct StatusBarConfig {
    bool show_all = true;
    std::array<StatusSlot, 3> top = {
        StatusSlot::Clock, StatusSlot::Title, StatusSlot::WifiAndBat
    };
    std::array<StatusSlot, 3> footer = {
        StatusSlot::Page, StatusSlot::Chapter, StatusSlot::TimeAndPct
    };
    bool progress_line = true;
    uint8_t style = 0;      // 0 = Icons and text, 1 = Icons only, 2 = Text only
    uint8_t font_size = 0;  // 0 = Small, 1 = Medium

    bool has_top() const {
        return show_all && (top[0] != StatusSlot::None || top[1] != StatusSlot::None || top[2] != StatusSlot::None);
    }
    bool has_footer() const {
        return show_all && (footer[0] != StatusSlot::None || footer[1] != StatusSlot::None || footer[2] != StatusSlot::None);
    }
    bool has_clock() const {
        if (!show_all) return false;
        for (int i = 0; i < 3; ++i) {
            if (top[i] == StatusSlot::Clock || footer[i] == StatusSlot::Clock) return true;
        }
        return false;
    }

    static const char* slot_name(StatusSlot s);
    static StatusSlot cycle_slot(StatusSlot cur, int delta);
    static std::string serialize_zones(const std::array<StatusSlot, 3>& zones);
    static std::array<StatusSlot, 3> parse_zones(const std::string& csv,
                                                 const std::array<StatusSlot, 3>& fallback);
};

// Estimate remaining reading minutes for the current book/chapter.
int estimate_minutes_left(int remaining_pages, int words_per_page = 180, int wpm = 220);

struct VocabEntry {
    std::string word;
    std::string definition;
    uint16_t reps = 0;
    uint16_t interval_days = 0;
    int64_t due_serial = 0;
    uint16_t ease_x100 = 250;
};

// Atomic personal vocabulary builder + lightweight SM-2 SRS (metalio/e-ink/settings/vocabulary.tsv).
class VocabularyStore {
public:
    explicit VocabularyStore(std::string settings_dir);

    void load();
    bool add_word(const std::string& word, const std::string& definition);
    bool remove_word(const std::string& word);
    bool contains(const std::string& word) const;
    const std::vector<VocabEntry>& entries() const { return entries_; }

    // Spaced-repetition review (quality: 0=Again, 1=Good, 2=Easy).
    static uint16_t preview_next_interval(const VocabEntry& e, uint8_t quality);
    bool review_word(const std::string& word, uint8_t quality, int64_t today_serial, bool persist = true);
    bool save() const;
    size_t due_count(int64_t today_serial) const;
    size_t mastered_count() const;

private:
    std::string file_path() const;

    std::string settings_dir_;
    std::vector<VocabEntry> entries_;
    bool loaded_ = false;
};

}  // namespace avocado
