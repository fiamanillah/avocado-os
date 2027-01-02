#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <unordered_set>

#include "avocado/hal/avocado_hal.h"

namespace avocado {

struct DailyReadingRow {
    uint32_t minutes = 0;
    uint32_t pages = 0;
    uint16_t books_finished = 0;
};

struct DayBar {
    std::string date_key;    // YYYY-MM-DD
    std::string short_day;   // Mon..Sun
    uint32_t minutes = 0;
    uint32_t pages = 0;
    bool is_today = false;
    bool met_goal = false;
};

struct HeatmapCell {
    uint8_t level = 0;      // 0=none, 1=<50% goal, 2=50..99% goal, 3=>=goal
    uint16_t minutes = 0;
    bool is_today = false;
    bool is_future = false;
};

struct ReadingStatsSummary {
    uint32_t today_minutes = 0;
    uint32_t today_pages = 0;
    uint32_t week_minutes = 0;
    uint32_t month_minutes = 0;
    uint32_t total_minutes = 0;
    uint32_t total_pages = 0;
    uint32_t avg_week_minutes = 0;
    uint32_t current_streak = 0;
    uint32_t longest_streak = 0;
    uint32_t active_days = 0;
    uint32_t books_finished_year = 0;
    uint32_t books_finished_total = 0;
    std::array<DayBar, 7> last_7_days{};
    std::array<HeatmapCell, 84> heatmap_12w{};     // col-major: week*7 + dow (Mon=0..Sun=6)
    std::array<std::string, 12> heatmap_months{};  // 3-letter month name on cols starting a month
    uint16_t heatmap_active_days = 0;
    uint16_t heatmap_goal_days = 0;
};

// Bounded 365-day reading analytics store persisted atomically to settings/reading_stats.tsv.
class ReadingStatsStore {
public:
    static constexpr size_t kMaxDays = 365;

    explicit ReadingStatsStore(std::string settings_dir);

    bool load(bool force = false);
    bool save();

    void record_minutes(const RtcDateTime& dt, uint32_t minutes);
    void record_seconds(const RtcDateTime& dt, uint32_t seconds);
    void record_pages(const RtcDateTime& dt, uint32_t pages);
    // Records a book completion once per unique book_key (idempotent across re-opens).
    bool record_book_finished(const RtcDateTime& dt, const std::string& book_key);

    // Shifts any entries timestamped ahead of `today` (only when `clock_trusted` is true and
    // the shift does not collide onto existing historical dates) backward cleanly.
    bool reconcile_clock_shift(const RtcDateTime& today, bool clock_trusted = true);

    ReadingStatsSummary summarize(const RtcDateTime& today, uint16_t daily_goal_min) const;

    bool is_dirty() const { std::lock_guard<std::recursive_mutex> lk(mu_); return dirty_; }
    uint32_t carry_seconds() const { std::lock_guard<std::recursive_mutex> lk(mu_); return carry_sec_; }
    size_t day_count() const { std::lock_guard<std::recursive_mutex> lk(mu_); return days_.size(); }

    static std::string date_key(int year, int month, int day);
    static int64_t date_to_serial(int year, int month, int day);
    static void serial_to_date(int64_t serial, int& year, int& month, int& day);
    static const char* weekday_short(int year, int month, int day);

private:
    void prune_old_days();

    mutable std::recursive_mutex mu_;
    std::string file_path_;
    std::map<std::string, DailyReadingRow> days_;  // Sorted by YYYY-MM-DD
    std::unordered_set<std::string> finished_keys_;
    uint32_t carry_sec_ = 0;
    bool loaded_ = false;
    bool load_failed_ = false;
    bool dirty_ = false;
};

}  // namespace avocado
