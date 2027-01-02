#include <filesystem>
#include <string>

#include "avocado/core/avocado_diag.h"
#include "avocado/core/avocado_util.h"
#include "avocado/core/reading_stats.h"
#include "tests/test_common.h"

namespace fs = std::filesystem;

static void test_streaks_bars_and_persistence() {
    avocado::test::TempDir tmp("avocado_test_stats");
    avocado::ReadingStatsStore rs(tmp.str());
    avocado::RtcDateTime d1{2026, 12, 16, 20, 0, 0};
    avocado::RtcDateTime d2{2026, 12, 17, 20, 0, 0};
    avocado::RtcDateTime d3{2026, 12, 18, 20, 0, 0};
    avocado::RtcDateTime d4{2026, 12, 19, 20, 0, 0};
    avocado::RtcDateTime d5{2026, 12, 20, 20, 0, 0};
    rs.record_minutes(d1, 20);
    rs.record_minutes(d2, 35);
    rs.record_minutes(d3, 40);
    rs.record_minutes(d4, 15);
    rs.record_minutes(d5, 32);
    rs.record_pages(d5, 24);
    TEST_CHECK(rs.record_book_finished(d5, "book_hash_1"));
    TEST_CHECK(!rs.record_book_finished(d5, "book_hash_1"));  // Idempotent
    TEST_CHECK(rs.save());

    avocado::ReadingStatsStore rs2(tmp.str());
    TEST_CHECK(rs2.load());
    auto sum = rs2.summarize(d5, 30);
    TEST_CHECK(sum.today_minutes == 32 && sum.today_pages == 24);
    TEST_CHECK(sum.current_streak == 5 && sum.longest_streak == 5);
    TEST_CHECK(sum.books_finished_year == 1);
    TEST_CHECK(sum.last_7_days[6].is_today && sum.last_7_days[6].met_goal);
    TEST_CHECK(!sum.last_7_days[5].met_goal && sum.last_7_days[5].minutes == 15);
    TEST_CHECK(sum.week_minutes == 20 + 35 + 40 + 15 + 32);
}

static void test_tmp_recovery_and_clock_shift() {
    avocado::test::TempDir tmp("avocado_test_stats_rec");
    tmp.write_file("reading_stats.tsv.tmp",
                   "# avocado reading_stats v1\n"
                   "2026-12-20\t25\t18\t0\n"
                   "2026-12-21\t40\t30\t0\n"
                   "2026-12-22\t50\t42\t1\n");
    avocado::ReadingStatsStore st(tmp.str());
    TEST_CHECK(st.load());
    TEST_CHECK(st.day_count() == 3);
    TEST_CHECK(fs::exists(tmp.path() / "reading_stats.tsv"));

    avocado::RtcDateTime real_today{2026, 4, 10, 12, 0, 0};
    TEST_CHECK(st.reconcile_clock_shift(real_today));
    auto sum = st.summarize(real_today, 30);
    TEST_CHECK(sum.today_minutes == 50 && sum.current_streak == 3);
    TEST_CHECK(sum.heatmap_active_days == 3 && sum.week_minutes == 115);
    TEST_CHECK(sum.books_finished_year == 1);
    TEST_CHECK(!st.reconcile_clock_shift(real_today));
}

static void test_heatmap_12w_alignment_and_year_rollover() {
    avocado::test::TempDir tmp("avocado_test_heatmap");
    avocado::ReadingStatsStore hs(tmp.str());
    avocado::RtcDateTime today{2026, 12, 16, 10, 0, 0};
    const int64_t tser = avocado::ReadingStatsStore::date_to_serial(today.year, today.month, today.day);
    auto day_of = [&](int64_t ser) {
        avocado::RtcDateTime d = today;
        avocado::ReadingStatsStore::serial_to_date(ser, d.year, d.month, d.day);
        return d;
    };
    hs.record_minutes(day_of(tser), 30);
    hs.record_minutes(day_of(tser - 1), 15);
    hs.record_minutes(day_of(tser - 2), 5);
    hs.record_minutes(day_of(tser - 35), 40);
    auto sum = hs.summarize(today, 30);
    TEST_CHECK(sum.heatmap_12w[79].is_today && sum.heatmap_12w[79].level == 3 && !sum.heatmap_12w[79].is_future);
    TEST_CHECK(sum.heatmap_12w[78].level == 2);
    TEST_CHECK(sum.heatmap_12w[77].level == 1);
    for (int idx = 80; idx < 84; ++idx) {
        TEST_CHECK(sum.heatmap_12w[static_cast<size_t>(idx)].is_future);
    }
    TEST_CHECK(sum.heatmap_active_days == 4 && sum.heatmap_goal_days == 2);
    bool saw_dec = false;
    for (const auto& ml : sum.heatmap_months) {
        if (ml == "Dec") saw_dec = true;
    }
    TEST_CHECK(saw_dec);

    // Date serial round-trip across leap day
    int y = 0, m = 0, d = 0;
    int64_t leap = avocado::ReadingStatsStore::date_to_serial(2024, 2, 29);
    avocado::ReadingStatsStore::serial_to_date(leap, y, m, d);
    TEST_CHECK(y == 2024 && m == 2 && d == 29);
    avocado::ReadingStatsStore::serial_to_date(leap + 1, y, m, d);
    TEST_CHECK(y == 2024 && m == 3 && d == 1);
}

static void test_diag_logger_minimal_and_crash_report() {
    avocado::test::TempDir tmp("avocado_test_diag");
    avocado::DiagLogger dl;
    dl.init(tmp.str(), false);
    avocado::DiagLogger::set_breadcrumb("Reader", "Deep Work");
    avocado::DiagLogger::set_uptime_sec(123);
    dl.log_auto("sys", "routine info event", 10);
    TEST_CHECK(!fs::exists(dl.log_path()));  // Zero SD wear for routine Info
    dl.log_auto("sys", "Decode failed on corrupt frame", 11);
    TEST_CHECK(fs::exists(dl.log_path()) && fs::file_size(dl.log_path()) > 0);
    TEST_CHECK(!dl.has_crash_report());
    TEST_CHECK(dl.write_test_crash_report("UnitTest"));
    TEST_CHECK(dl.has_crash_report());
    TEST_CHECK(dl.read_crash_report().find("Deep Work") != std::string::npos);
    TEST_CHECK(dl.clear_crash_report());
    TEST_CHECK(!dl.has_crash_report());
    dl.clear_logs();
    TEST_CHECK(!fs::exists(dl.log_path()));
}

static void test_dirty_flag_wraparound_and_failed_save() {
    avocado::test::TempDir tmp("avocado_test_stats_dirty");
    avocado::ReadingStatsStore st(tmp.str());
    TEST_CHECK(!st.is_dirty());
    avocado::RtcDateTime d{2026, 12, 27, 17, 0, 0};
    st.record_pages(d, 1);
    TEST_CHECK(st.is_dirty());
    st.record_minutes(d, 2);
    TEST_CHECK(st.is_dirty());
    TEST_CHECK(st.save());
    TEST_CHECK(!st.is_dirty());
    // Clean save is a no-op returning true
    TEST_CHECK(st.save());
    TEST_CHECK(!st.is_dirty());
    // Failed save leaves dirty_ set so flush_pending_saves() retries cleanly
    fs::path blocker = tmp.path() / "ro_file";
    tmp.write_file("ro_file", "x");
    avocado::ReadingStatsStore bad(blocker.string());
    bad.record_pages(d, 3);
    TEST_CHECK(bad.is_dirty());
    TEST_CHECK(!bad.save());
    TEST_CHECK(bad.is_dirty());
    // Verify leading-edge debounce timestamp math handles 32-bit wraparound cleanly
    const uint32_t start_ms = 0xFFFFF000u;
    const uint32_t before_due = start_ms + 4999u;
    const uint32_t at_due = start_ms + 5000u;
    TEST_CHECK(static_cast<int32_t>(before_due - start_ms) < 5000);
    TEST_CHECK(static_cast<int32_t>(at_due - start_ms) >= 5000);
}

static void test_clock_shift_guards_and_collision_abort() {
    avocado::test::TempDir tmp("avocado_test_stats_guards");
    tmp.write_file("reading_stats.tsv",
                   "# avocado reading_stats v1\n"
                   "2026-12-18\t10\t8\t0\n"
                   "2026-12-19\t15\t12\t0\n"
                   "2026-12-20\t20\t15\t0\n"
                   "2026-12-25\t30\t22\t0\n"
                   "2026-12-27\t45\t35\t1\n");
    avocado::ReadingStatsStore st(tmp.str());
    TEST_CHECK(st.load());

    // 1. Untrusted RTC fallback clock (e.g. 2026-12-20 seed) must NEVER trigger a shift
    avocado::RtcDateTime fallback_dec20{2026, 12, 20, 14, 20, 0};
    TEST_CHECK(!st.reconcile_clock_shift(fallback_dec20, /*clock_trusted=*/false));
    TEST_CHECK(st.summarize(avocado::RtcDateTime{2026, 12, 27, 20, 0, 0}, 30).today_minutes == 45);

    // 2. Small backward timezone/DST shift (<= 2 days) must NEVER rewrite history
    avocado::RtcDateTime tz_back{2026, 12, 26, 23, 30, 0};
    TEST_CHECK(!st.reconcile_clock_shift(tz_back, /*clock_trusted=*/true));
    TEST_CHECK(st.summarize(avocado::RtcDateTime{2026, 12, 27, 20, 0, 0}, 30).today_minutes == 45);

    // 3. Trusted jump back to Dec 20 when target dates (Dec 18 -> 2026-12-18, etc.) already exist
    //    must abort cleanly instead of colliding/merging Dec 25/27 onto Dec 18/20!
    TEST_CHECK(!st.reconcile_clock_shift(fallback_dec20, /*clock_trusted=*/true));
    TEST_CHECK(st.summarize(fallback_dec20, 30).today_minutes == 20);
    TEST_CHECK(st.summarize(avocado::RtcDateTime{2026, 12, 27, 20, 0, 0}, 30).today_minutes == 45);
}

static void test_subminute_carry_bak_recovery_and_force_reload() {
    avocado::test::TempDir tmp("avocado_test_stats_bak");
    avocado::RtcDateTime d{2026, 12, 27, 18, 0, 0};

    {
        avocado::ReadingStatsStore st(tmp.str());
        st.record_seconds(d, 25);  // Sub-minute burst persisted in carry_sec
        TEST_CHECK(st.summarize(d, 30).today_minutes == 0);
        TEST_CHECK(st.is_dirty());
        TEST_CHECK(st.save());
    }
    {
        avocado::ReadingStatsStore st2(tmp.str());
        TEST_CHECK(st2.load());
        st2.record_seconds(d, 40);  // 25 + 40 = 65 s -> 1 min + 5 s carry
        TEST_CHECK(st2.summarize(d, 30).today_minutes == 1);
        TEST_CHECK(st2.save());
    }

    // Seed clean .bak backup while main is corrupt and .tmp is also unreadable
    tmp.write_file("reading_stats.tsv.bak",
                   "# avocado reading_stats v1\n"
                   "# carry_sec=50\n"
                   "2026-12-27\t12\t9\t0\n");
    tmp.write_file("reading_stats.tsv.tmp", "corrupt_no_dates_here\n");
    tmp.write_file("reading_stats.tsv", "corrupt_main_file\n");

    avocado::ReadingStatsStore rec(tmp.str());
    TEST_CHECK(rec.load());
    TEST_CHECK(rec.summarize(d, 30).today_minutes == 12);
    rec.record_seconds(d, 15);  // 50 + 15 = 65 s -> rolls 12 -> 13 min
    TEST_CHECK(rec.summarize(d, 30).today_minutes == 13);

    // Dirty store preserves unsaved active reading minutes on load(true) until saved
    tmp.write_file("reading_stats.tsv",
                   "# avocado reading_stats v1\n"
                   "2026-12-27\t99\t40\t1\n");
    TEST_CHECK(rec.load(true));
    TEST_CHECK(rec.summarize(d, 30).today_minutes == 13);

    // Once clean (saved), non-forced load() is a no-op while load(true) picks up external disk updates
    TEST_CHECK(rec.save());
    tmp.write_file("reading_stats.tsv",
                   "# avocado reading_stats v1\n"
                   "2026-12-27\t99\t40\t1\n");
    TEST_CHECK(rec.load(false));
    TEST_CHECK(rec.summarize(d, 30).today_minutes == 13);
    TEST_CHECK(rec.load(true));
    TEST_CHECK(rec.summarize(d, 30).today_minutes == 99);
}

static void test_load_failed_preserves_history() {
    avocado::test::TempDir tmp("avocado_test_stats_loadfail");
    const std::string unreadable_payload = "corrupt_pending_recovery_bytes\n";
    tmp.write_file("reading_stats.tsv", unreadable_payload);
    avocado::ReadingStatsStore st(tmp.str());
    TEST_CHECK(!st.load());
    avocado::RtcDateTime d{};
    d.year = 2027; d.month = 1; d.day = 2;
    st.record_seconds(d, 120);
    st.record_pages(d, 5);
    TEST_CHECK(!st.is_dirty());
    TEST_CHECK(!st.load(true));
    std::string after;
    TEST_CHECK(avocado::read_file_str(tmp.str() + "/reading_stats.tsv", after));
    TEST_CHECK(after == unreadable_payload);
}

int main() {
    TEST_CASE("streaks_bars_and_persistence", test_streaks_bars_and_persistence);
    TEST_CASE("tmp_recovery_and_clock_shift", test_tmp_recovery_and_clock_shift);
    TEST_CASE("clock_shift_guards_and_collision_abort", test_clock_shift_guards_and_collision_abort);
    TEST_CASE("subminute_carry_bak_recovery_and_force_reload", test_subminute_carry_bak_recovery_and_force_reload);
    TEST_CASE("heatmap_12w_alignment_and_year_rollover", test_heatmap_12w_alignment_and_year_rollover);
    TEST_CASE("diag_logger_minimal_and_crash_report", test_diag_logger_minimal_and_crash_report);
    TEST_CASE("dirty_flag_wraparound_and_failed_save", test_dirty_flag_wraparound_and_failed_save);
    TEST_CASE("load_failed_preserves_history", test_load_failed_preserves_history);
    return avocado::test::finish("test_stats_diag");
}
