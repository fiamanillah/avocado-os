#include <filesystem>
#include <fstream>
#include <string>

#include "avocado/engine/epub/book_progress.h"
#include "avocado/engine/epub/reader_settings.h"
#include "tests/test_common.h"

namespace fs = std::filesystem;

static void test_status_bar_config_and_estimate() {
    avocado::StatusBarConfig sb;
    TEST_CHECK(sb.has_top() && sb.has_footer());
    TEST_CHECK(sb.top[0] == avocado::StatusSlot::Clock);
    TEST_CHECK(sb.top[1] == avocado::StatusSlot::Title);
    TEST_CHECK(sb.top[2] == avocado::StatusSlot::WifiAndBat);

    auto next_s = avocado::StatusBarConfig::cycle_slot(sb.top[0], +1);
    TEST_CHECK(avocado::StatusBarConfig::cycle_slot(next_s, -1) == sb.top[0]);
    sb.top[0] = avocado::StatusSlot::Frontlight;
    std::string ser = avocado::StatusBarConfig::serialize_zones(sb.top);
    TEST_CHECK(avocado::StatusBarConfig::parse_zones(ser, sb.footer) == sb.top);
    TEST_CHECK(avocado::estimate_minutes_left(10) >= 1);
    TEST_CHECK(avocado::estimate_minutes_left(0) == 0);
}

static void test_highlights_clippings_and_sdr_roundtrip() {
    avocado::test::TempDir tmp("avocado_test_hl");
    avocado::BookProgressStore ps((tmp.path() / "settings").string());

    std::string fake_book = (tmp.path() / "books/Sample.epub").string();
    tmp.write_file("books/Sample.epub", "epub");
    avocado::BookProgress bp;
    bp.book_path = fake_book;
    bp.book_title = "Sample";
    bp.chapter_idx = 2; bp.page_idx = 4; bp.progress_pct = 96;
    bp.finished = true; bp.finish_prompted = true;
    bp.fmt.enabled = true; bp.fmt.reading_font = "Lora-Medium.ttf"; bp.fmt.font_size = 34;
    bp.fmt.line_spacing_pct = 150; bp.fmt.letter_spacing_px = 2; bp.fmt.word_spacing = 2;
    bp.fmt.margin_px = 44; bp.fmt.margin_y_px = 28;
    bp.fmt.weight_boost = 3; bp.fmt.text_align = 0;
    bp.fmt.first_line_indent = false; bp.fmt.paragraph_spacing = true; bp.fmt.para_spacing_px = 18;

    std::string long_quote(420, 'A');
    long_quote += " end-of-clipping.";
    bp.highlights.push_back({2, 4, 3, "Deep work is the ability to focus without distraction.", 4, 12, 0, "Focus note", 7, 1, 7, 9});
    bp.highlights.push_back({2, 4, 5, long_quote, 0, 40, 1735200000ull, ""});
    bp.bookmarks.push_back({1, 5, "Bookmark excerpt"});
    TEST_CHECK(ps.save(fake_book, bp));

    avocado::BookProgress bp2;
    TEST_CHECK(ps.load(fake_book, bp2));
    TEST_CHECK(bp2.highlights.size() == 2 && bp2.highlights[0].start_word == 4);
    TEST_CHECK(bp2.highlights[0].note == "Focus note");
    TEST_CHECK(bp2.highlights[0].start_para == 7 && bp2.highlights[0].start_para_word == 1 &&
               bp2.highlights[0].end_para == 7 && bp2.highlights[0].end_para_word == 9);
    TEST_CHECK(bp2.highlights[1].text == long_quote && bp2.highlights[1].created_ts == 1735200000ull);
    TEST_CHECK(bp2.finished && bp2.fmt.enabled && bp2.fmt.font_size == 34);
    TEST_CHECK(bp2.fmt.letter_spacing_px == 2 && bp2.fmt.word_spacing == 2);
    TEST_CHECK(!bp2.fmt.first_line_indent && bp2.fmt.paragraph_spacing && bp2.fmt.para_spacing_px == 18);

    // Cross-book list + remove_highlight
    avocado::BookProgress p2;
    p2.book_path = "/sdcard/books/Meditations.epub";
    p2.book_title = "Meditations";
    p2.updated_ts = 300;
    p2.highlights.push_back({0, 0, 0, "You have power over your mind.", 0, 5, 0, ""});
    TEST_CHECK(ps.save(p2.book_path, p2));
    TEST_CHECK(ps.list_all_highlights().size() == 3);
    TEST_CHECK(ps.remove_highlight(fake_book, 0));
    TEST_CHECK(ps.list_all_highlights().size() == 2);

    // My Clippings.txt & KOReader .sdr round-trip (note + anchors preserved!) + cleanup
    bp2.highlights[0].note = "Focus note";
    bp2.highlights[0].start_para = 7;
    bp2.highlights[0].start_para_word = 1;
    bp2.highlights[0].end_para = 7;
    bp2.highlights[0].end_para_word = 9;
    TEST_CHECK(ps.sync_book_clippings_files(tmp.str(), fake_book, bp2));
    std::string sdr_p = avocado::BookProgressStore::koreader_sdr_metadata_path(fake_book);
    TEST_CHECK(fs::exists(sdr_p));
    avocado::BookProgress imp;
    TEST_CHECK(avocado::BookProgressStore::import_koreader_sdr(fake_book, imp));
    TEST_CHECK(imp.highlights.size() >= 1);
    TEST_CHECK(imp.highlights[0].note == "Focus note");
    TEST_CHECK(imp.highlights[0].start_para == 7 && imp.highlights[0].end_para_word == 9);

    // Delete by chapter+text even when index shifted (bp2[1] moved to index 0 after line 63)
    TEST_CHECK(ps.remove_highlight_match(fake_book, 99, 2, long_quote));
    avocado::BookProgress after_del;
    TEST_CHECK(ps.load(fake_book, after_del) && after_del.highlights.empty());

    // Prefix fallback (>=48 normalized chars) deletes longer highlights when Companion sends truncated excerpts
    avocado::BookProgress p3;
    p3.book_path = fake_book;
    p3.bookmarks.push_back({1, 4, "Bookmark"});
    p3.highlights.push_back({1, 3, 0, "This is a fairly long highlighted sentence that continues past forty eight characters cleanly.", 0, 10, 0, ""});
    TEST_CHECK(ps.save(fake_book, p3));
    // Non-matching non-empty text must NOT fall back to erasing fallback_idx (0)
    TEST_CHECK(!ps.remove_highlight_match(fake_book, 0, 1, "Unrelated quote already deleted elsewhere"));
    TEST_CHECK(ps.load(fake_book, after_del) && after_del.highlights.size() == 1);
    TEST_CHECK(ps.remove_highlight_match(fake_book, 99, 1, "This is a fairly long highlighted sentence that continues"));
    TEST_CHECK(ps.load(fake_book, after_del) && after_del.highlights.empty());
    TEST_CHECK(ps.sync_book_clippings_files(tmp.str(), fake_book, after_del));
    avocado::BookProgress imp_after;
    TEST_CHECK(avocado::BookProgressStore::import_koreader_sdr(fake_book, imp_after));
    TEST_CHECK(imp_after.highlights.empty());

    TEST_CHECK(ps.remove_record_and_sdr(fake_book) && !fs::exists(sdr_p));

    // Legacy duplicate .pos regression (#10): direct_pos_path wins first & save() cleans matching legacy .pos
    const std::string sub_book = (tmp.path() / "books/SciFi/Dune.epub").string();
    tmp.write_file("books/SciFi/Dune.epub", "epub");
    const std::string legacy_key = avocado::BookProgressStore::hash_book_filename("Dune.epub");
    const std::string legacy_pos = (tmp.path() / "settings/books" / (legacy_key + ".pos")).string();
    tmp.write_file("settings/books/" + legacy_key + ".pos",
                   "version=1\npath=" + sub_book + "\ntitle=Dune\nhighlight=0|1|0|Fear is the mind killer.\n");
    TEST_CHECK(ps.remove_highlight_match(sub_book, 0, 0, "Fear is the mind killer.", legacy_pos));
    TEST_CHECK(!fs::exists(legacy_pos));
    avocado::BookProgress migrated;
    TEST_CHECK(ps.load(sub_book, migrated) && migrated.highlights.empty());
}

static void test_vocabulary_store_dedup_and_sm2_srs() {
    avocado::test::TempDir vtmp("avocado_test_vocab");
    vtmp.write_file("vocabulary.tsv",
                    "# avocado vocabulary v1\n"
                    "ephemeral\tক্ষণস্থায়ী / lasting for a very short time\n");
    avocado::VocabularyStore vs(vtmp.str());
    vs.load();
    const int64_t day0 = 20800;
    TEST_CHECK(vs.entries().size() == 1 && vs.due_count(day0) == 1 && vs.mastered_count() == 0);
    TEST_CHECK(vs.entries()[0].ease_x100 == 250);

    // Case-insensitive dedup
    TEST_CHECK(vs.add_word("EPHEMERAL", "dup"));
    TEST_CHECK(vs.entries().size() == 1);

    // SM-2 progression: Good -> Good -> Easy -> Again
    TEST_CHECK(avocado::VocabularyStore::preview_next_interval(vs.entries()[0], 1) == 1);
    TEST_CHECK(avocado::VocabularyStore::preview_next_interval(vs.entries()[0], 2) == 4);
    TEST_CHECK(vs.review_word("ephemeral", 1, day0));
    TEST_CHECK(vs.due_count(day0) == 0 && vs.due_count(day0 + 1) == 1);
    TEST_CHECK(vs.review_word("ephemeral", 1, day0 + 1));
    TEST_CHECK(vs.entries()[0].interval_days == 3);
    TEST_CHECK(vs.review_word("ephemeral", 2, day0 + 4));
    TEST_CHECK(vs.entries()[0].interval_days >= 10 && vs.entries()[0].ease_x100 == 265);
    TEST_CHECK(vs.review_word("ephemeral", 0, day0 + 20));
    TEST_CHECK(vs.entries()[0].reps == 0 && vs.entries()[0].interval_days == 0);
    TEST_CHECK(vs.entries()[0].due_serial == day0 + 20 && vs.entries()[0].ease_x100 == 245);

    avocado::VocabularyStore vs2(vtmp.str());
    vs2.load();
    TEST_CHECK(vs2.entries().size() == 1 && vs2.entries()[0].ease_x100 == 245);
    TEST_CHECK(vs2.add_word("lucid", "স্পষ্ট / expressed clearly"));
    TEST_CHECK(vs2.entries().size() == 2);
    TEST_CHECK(vs2.remove_word("lucid") && !vs2.contains("lucid"));
    TEST_CHECK(!vs2.review_word("missing_word", 1, day0));

    // Deferred persistence (#11): review_word(..., persist=false) defers disk write until save()
    TEST_CHECK(vs2.review_word("ephemeral", 1, day0 + 25, false));
    avocado::VocabularyStore vs_disk_before(vtmp.str());
    vs_disk_before.load();
    TEST_CHECK(vs_disk_before.entries()[0].due_serial == day0 + 20);
    TEST_CHECK(vs2.save());
    avocado::VocabularyStore vs_disk_after(vtmp.str());
    vs_disk_after.load();
    TEST_CHECK(vs_disk_after.entries()[0].due_serial == day0 + 26);
}

int main() {
    TEST_CASE("status_bar_config_and_estimate", test_status_bar_config_and_estimate);
    TEST_CASE("highlights_clippings_and_sdr_roundtrip", test_highlights_clippings_and_sdr_roundtrip);
    TEST_CASE("vocabulary_store_dedup_and_sm2_srs", test_vocabulary_store_dedup_and_sm2_srs);
    return avocado::test::finish("test_highlights_vocab");
}
