#include "avocado/core/reading_stats.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <unistd.h>

namespace fs = std::filesystem;

namespace avocado {

ReadingStatsStore::ReadingStatsStore(std::string settings_dir)
    : file_path_(std::move(settings_dir) + "/reading_stats.tsv") {}

std::string ReadingStatsStore::date_key(int year, int month, int day) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d",
                  std::clamp(year, 1970, 2999), std::clamp(month, 1, 12), std::clamp(day, 1, 31));
    return buf;
}

// Howard Hinnant's civil-date algorithm (exact Gregorian days since 1970-01-01, zero tz/mktime issues)
int64_t ReadingStatsStore::date_to_serial(int year, int month, int day) {
    int y = year - (month <= 2 ? 1 : 0);
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = static_cast<unsigned>(y - era * 400);
    unsigned m = static_cast<unsigned>(month);
    unsigned d = static_cast<unsigned>(day);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

void ReadingStatsStore::serial_to_date(int64_t serial, int& year, int& month, int& day) {
    int64_t z = serial + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = static_cast<unsigned>(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = static_cast<int>(yoe) + static_cast<int>(era) * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp + (mp < 10 ? 3 : -9);
    year = y + (m <= 2 ? 1 : 0);
    month = static_cast<int>(m);
    day = static_cast<int>(d);
}

const char* ReadingStatsStore::weekday_short(int year, int month, int day) {
    // 1970-01-01 was Thursday (index 4 in Sun=0..Sat=6)
    static const char* kDays[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    int64_t s = date_to_serial(year, month, day);
    int wd = static_cast<int>(((s + 4) % 7 + 7) % 7);
    return kDays[wd];
}

void ReadingStatsStore::prune_old_days() {
    while (days_.size() > kMaxDays) {
        days_.erase(days_.begin());
        dirty_ = true;
    }
}

bool ReadingStatsStore::load(bool force) {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    if (loaded_ && !force && !load_failed_) return true;
    if (loaded_ && force && dirty_ && !load_failed_) return true;
    loaded_ = true;
    load_failed_ = false;
    days_.clear();
    finished_keys_.clear();
    carry_sec_ = 0;

    auto try_parse = [&](const std::string& p) -> bool {
        std::string raw;
        if (!read_file_str(p, raw) || raw.empty()) return false;
        std::map<std::string, DailyReadingRow> parsed_days;
        std::unordered_set<std::string> parsed_done;
        uint32_t parsed_carry = 0;
        bool saw_header = false;
        for_each_line(raw, [&](const std::string& line) {
            if (line.empty()) return;
            if (line[0] == '#') {
                if (line.rfind("# avocado reading_stats", 0) == 0) saw_header = true;
                else if (line.rfind("# carry_sec=", 0) == 0) {
                    parsed_carry = std::min<uint32_t>(
                        59u, static_cast<uint32_t>(std::strtoul(line.c_str() + 12, nullptr, 10)));
                }
                return;
            }
            if (line.rfind("DONE\t", 0) == 0) {
                std::string k = line.substr(5);
                if (!k.empty()) parsed_done.insert(std::move(k));
                return;
            }
            const size_t t1 = line.find('\t');
            const size_t t2 = (t1 == std::string::npos) ? std::string::npos : line.find('\t', t1 + 1);
            const size_t t3 = (t2 == std::string::npos) ? std::string::npos : line.find('\t', t2 + 1);
            if (t1 != 10 || t2 == std::string::npos) return;
            const size_t t4 = (t3 == std::string::npos) ? std::string::npos : line.find('\t', t3 + 1);
            DailyReadingRow row;
            row.minutes = static_cast<uint32_t>(std::strtoul(line.substr(t1 + 1, t2 - t1 - 1).c_str(), nullptr, 10));
            const size_t p_end = (t3 == std::string::npos) ? line.size() : t3;
            row.pages = static_cast<uint32_t>(std::strtoul(line.substr(t2 + 1, p_end - t2 - 1).c_str(), nullptr, 10));
            if (t3 != std::string::npos) {
                const size_t b_end = (t4 == std::string::npos) ? line.size() : t4;
                row.books_finished = static_cast<uint16_t>(std::strtoul(line.substr(t3 + 1, b_end - t3 - 1).c_str(), nullptr, 10));
            }
            parsed_days[line.substr(0, 10)] = row;
        });
        if (!saw_header && parsed_days.empty() && parsed_done.empty()) return false;
        days_ = std::move(parsed_days);
        finished_keys_ = std::move(parsed_done);
        carry_sec_ = parsed_carry;
        return true;
    };

    bool ok = try_parse(file_path_);
    if (!ok) {
        const std::string tmp = file_path_ + ".tmp";
        const std::string bak = file_path_ + ".bak";
        if (try_parse(tmp) || try_parse(bak)) {
            prune_old_days();
            dirty_ = true;
            (void)save();
            return true;
        } else {
            // Genuine fresh state if file simply doesn't exist; guard against clobbering
            // existing data if SD was temporarily unmounted or unreadable.
            std::error_code ec;
            const bool exists = fs::exists(file_path_, ec);
            if (ec || exists) {
                load_failed_ = true;
            }
            return false;
        }
    }
    prune_old_days();
    dirty_ = false;
    return ok;
}

bool ReadingStatsStore::save() {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    if (!dirty_) return true;
    if (load_failed_) {
        if (!load(true)) return false;
    }
    std::error_code ec;
    fs::create_directories(fs::path(file_path_).parent_path(), ec);
    std::string tmp = file_path_ + ".tmp";
    std::FILE* fp = std::fopen(tmp.c_str(), "wb");
    if (!fp) return false;

    bool write_ok = (std::fprintf(fp, "# avocado reading_stats v1\n") > 0);
    if (write_ok && carry_sec_ > 0) {
        write_ok = (std::fprintf(fp, "# carry_sec=%u\n", static_cast<unsigned>(carry_sec_)) > 0);
    }
    for (const auto& kv : days_) {
        if (!write_ok) break;
        write_ok = (std::fprintf(fp, "%s\t%u\t%u\t%u\n", kv.first.c_str(),
                                 static_cast<unsigned>(kv.second.minutes),
                                 static_cast<unsigned>(kv.second.pages),
                                 static_cast<unsigned>(kv.second.books_finished)) > 0);
    }
    for (const auto& fk : finished_keys_) {
        if (!write_ok) break;
        write_ok = (std::fprintf(fp, "DONE\t%s\n", fk.c_str()) > 0);
    }
    if (write_ok && std::fflush(fp) != 0) write_ok = false;
    if (write_ok) {
        ::fsync(fileno(fp));
    }
    if (std::fclose(fp) != 0) write_ok = false;
    if (!write_ok) {
        fs::remove(tmp, ec);
        return false;
    }
    if (!atomic_replace_file(tmp, file_path_)) {
        fs::remove(tmp, ec);
        return false;
    }
    dirty_ = false;
    return true;
}

void ReadingStatsStore::record_minutes(const RtcDateTime& dt, uint32_t minutes) {
    if (minutes == 0) return;
    std::lock_guard<std::recursive_mutex> lk(mu_);
    if ((!loaded_ || load_failed_) && !load() && load_failed_) return;
    std::string key = date_key(dt.year, dt.month, dt.day);
    days_[key].minutes += minutes;
    dirty_ = true;
    prune_old_days();
}

void ReadingStatsStore::record_seconds(const RtcDateTime& dt, uint32_t seconds) {
    if (seconds == 0) return;
    std::lock_guard<std::recursive_mutex> lk(mu_);
    if ((!loaded_ || load_failed_) && !load() && load_failed_) return;
    const uint32_t total = carry_sec_ + seconds;
    const uint32_t mins = total / 60u;
    carry_sec_ = total % 60u;
    if (mins > 0) {
        std::string key = date_key(dt.year, dt.month, dt.day);
        days_[key].minutes += mins;
    }
    dirty_ = true;
    prune_old_days();
}

void ReadingStatsStore::record_pages(const RtcDateTime& dt, uint32_t pages) {
    if (pages == 0) return;
    std::lock_guard<std::recursive_mutex> lk(mu_);
    if ((!loaded_ || load_failed_) && !load() && load_failed_) return;
    std::string key = date_key(dt.year, dt.month, dt.day);
    days_[key].pages += pages;
    dirty_ = true;
    prune_old_days();
}

bool ReadingStatsStore::record_book_finished(const RtcDateTime& dt, const std::string& book_key) {
    if (book_key.empty()) return false;
    std::lock_guard<std::recursive_mutex> lk(mu_);
    if ((!loaded_ || load_failed_) && !load() && load_failed_) return false;
    if (finished_keys_.count(book_key) > 0) return false;
    finished_keys_.insert(book_key);
    std::string key = date_key(dt.year, dt.month, dt.day);
    ++days_[key].books_finished;
    dirty_ = true;
    prune_old_days();
    return true;
}

bool ReadingStatsStore::reconcile_clock_shift(const RtcDateTime& today, bool clock_trusted) {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    if (!clock_trusted || today.year < 2024 || days_.empty() || load_failed_) return false;
    const int64_t today_serial = date_to_serial(today.year, today.month, today.day);
    int64_t max_serial = -1;
    for (const auto& kv : days_) {
        const auto& dk = kv.first;
        if (dk.size() != 10) continue;
        int y = std::atoi(dk.substr(0, 4).c_str());
        int m = std::atoi(dk.substr(5, 2).c_str());
        int d = std::atoi(dk.substr(8, 2).c_str());
        int64_t ser = date_to_serial(y, m, d);
        if (ser > max_serial) max_serial = ser;
    }
    if (max_serial <= today_serial) return false;
    const int64_t shift = max_serial - today_serial;
    // Ignore small backward timezone/date tweaks (<= 2 days); never collapse adjacent days.
    if (shift <= 2) return false;

    std::map<std::string, DailyReadingRow> rebuilt;
    std::unordered_set<std::string> base_keys;
    for (const auto& kv : days_) {
        const auto& dk = kv.first;
        if (dk.size() != 10) continue;
        int y = std::atoi(dk.substr(0, 4).c_str());
        int m = std::atoi(dk.substr(5, 2).c_str());
        int d = std::atoi(dk.substr(8, 2).c_str());
        int64_t ser = date_to_serial(y, m, d);
        if (ser <= today_serial) {
            base_keys.insert(dk);
            rebuilt[dk] = kv.second;
        }
    }
    for (const auto& kv : days_) {
        const auto& dk = kv.first;
        if (dk.size() != 10) continue;
        int y = std::atoi(dk.substr(0, 4).c_str());
        int m = std::atoi(dk.substr(5, 2).c_str());
        int d = std::atoi(dk.substr(8, 2).c_str());
        int64_t ser = date_to_serial(y, m, d);
        if (ser <= today_serial) continue;
        int ny = 0, nm = 0, nd = 0;
        serial_to_date(ser - shift, ny, nm, nd);
        std::string target_key = date_key(ny, nm, nd);
        // Never overwrite or merge future-dated entries onto existing earlier history.
        if (base_keys.count(target_key) > 0) return false;
        auto& dst = rebuilt[target_key];
        dst.minutes += kv.second.minutes;
        dst.pages += kv.second.pages;
        dst.books_finished += kv.second.books_finished;
    }
    days_ = std::move(rebuilt);
    dirty_ = true;
    prune_old_days();
    save();
    return true;
}

ReadingStatsSummary ReadingStatsStore::summarize(const RtcDateTime& today, uint16_t daily_goal_min) const {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    ReadingStatsSummary out;
    const uint32_t goal = std::max<uint16_t>(1, daily_goal_min);
    const std::string today_key = date_key(today.year, today.month, today.day);
    const std::string month_prefix = today_key.substr(0, 7);  // YYYY-MM
    const std::string year_prefix = today_key.substr(0, 4);   // YYYY
    const int64_t today_serial = date_to_serial(today.year, today.month, today.day);

    // Aggregate totals + compute longest streak in a single ordered pass over YYYY-MM-DD keys
    int64_t prev_active_serial = -1;
    uint32_t run_streak = 0;
    for (const auto& kv : days_) {
        const auto& dk = kv.first;
        const auto& r = kv.second;
        out.total_minutes += r.minutes;
        out.total_pages += r.pages;
        out.books_finished_total += r.books_finished;

        if (dk.rfind(month_prefix, 0) == 0) {
            out.month_minutes += r.minutes;
        }
        if (dk.rfind(year_prefix, 0) == 0) {
            out.books_finished_year += r.books_finished;
        }
        if (dk == today_key) {
            out.today_minutes = r.minutes;
            out.today_pages = r.pages;
        }
        if (r.minutes > 0 || r.pages > 0) {
            ++out.active_days;
            int y = std::atoi(dk.substr(0, 4).c_str());
            int m = std::atoi(dk.substr(5, 2).c_str());
            int d = std::atoi(dk.substr(8, 2).c_str());
            int64_t ser = date_to_serial(y, m, d);
            if (prev_active_serial >= 0 && ser == prev_active_serial + 1) {
                ++run_streak;
            } else {
                run_streak = 1;
            }
            prev_active_serial = ser;
            if (run_streak > out.longest_streak) out.longest_streak = run_streak;
        }
    }

    // Current streak: walk backwards from today (or yesterday if today not started yet)
    auto has_reading = [&](int64_t ser) -> bool {
        int y = 0, m = 0, d = 0;
        serial_to_date(ser, y, m, d);
        auto it = days_.find(date_key(y, m, d));
        return it != days_.end() && (it->second.minutes > 0 || it->second.pages > 0);
    };
    int64_t cur_ser = today_serial;
    if (!has_reading(cur_ser) && has_reading(cur_ser - 1)) {
        --cur_ser;
    }
    while (has_reading(cur_ser)) {
        ++out.current_streak;
        --cur_ser;
    }
    if (out.current_streak > out.longest_streak) out.longest_streak = out.current_streak;

    // Last 7 days bar chart data (oldest -> today)
    for (int i = 0; i < 7; ++i) {
        int64_t ser = today_serial - (6 - i);
        int y = 0, m = 0, d = 0;
        serial_to_date(ser, y, m, d);
        DayBar bar;
        bar.date_key = date_key(y, m, d);
        bar.short_day = weekday_short(y, m, d);
        bar.is_today = (i == 6);
        auto it = days_.find(bar.date_key);
        if (it != days_.end()) {
            bar.minutes = it->second.minutes;
            bar.pages = it->second.pages;
        }
        bar.met_goal = (bar.minutes >= goal);
        out.week_minutes += bar.minutes;
        out.last_7_days[static_cast<size_t>(i)] = std::move(bar);
    }
    out.avg_week_minutes = out.week_minutes / 7u;

    // 12-week (84-day) Mon..Sun calendar heat-map (week 11 = current week)
    static const char* kMonths[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    const int today_mon_dow = static_cast<int>(((today_serial + 3) % 7 + 7) % 7);  // 1970-01-01=Thu -> 3
    const int64_t start_serial = today_serial - today_mon_dow - 11 * 7;
    int prev_month = -1;
    std::array<int, 12> col_month{};
    for (int w = 0; w < 12; ++w) {
        int col_new_month = -1;
        for (int d = 0; d < 7; ++d) {
            int64_t ser = start_serial + w * 7 + d;
            int y = 0, m = 0, day = 0;
            serial_to_date(ser, y, m, day);
            if (d == 0) col_month[static_cast<size_t>(w)] = m;
            if (prev_month < 0) {
                prev_month = m;
            } else if (m != prev_month) {
                col_new_month = m;
                prev_month = m;
            }

            HeatmapCell& cell = out.heatmap_12w[static_cast<size_t>(w * 7 + d)];
            if (ser > today_serial) {
                cell.is_future = true;
                continue;
            }
            cell.is_today = (ser == today_serial);
            auto it = days_.find(date_key(y, m, day));
            if (it != days_.end()) {
                uint32_t mins = it->second.minutes;
                cell.minutes = static_cast<uint16_t>(std::min<uint32_t>(mins, 65535u));
                if (mins >= goal) {
                    cell.level = 3;
                    ++out.heatmap_goal_days;
                    ++out.heatmap_active_days;
                } else if (mins * 2u >= goal) {
                    cell.level = 2;
                    ++out.heatmap_active_days;
                } else if (mins > 0 || it->second.pages > 0) {
                    cell.level = 1;
                    ++out.heatmap_active_days;
                }
            }
        }
        if (col_new_month >= 1 && col_new_month <= 12) {
            out.heatmap_months[static_cast<size_t>(w)] = kMonths[col_new_month - 1];
        }
    }
    if (out.heatmap_months[0].empty() && out.heatmap_months[1].empty() &&
        col_month[0] >= 1 && col_month[0] <= 12) {
        out.heatmap_months[0] = kMonths[col_month[0] - 1];
    }
    return out;
}

}  // namespace avocado
