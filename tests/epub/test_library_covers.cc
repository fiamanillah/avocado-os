#include <png.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "avocado/core/avocado_paths.h"
#include "avocado/engine/epub/book_progress.h"
#include "avocado/engine/epub/cover_cache.h"
#include "avocado/engine/epub/epub_book.h"
#include "avocado/engine/epub/library_model.h"
#include "tests/test_common.h"

namespace fs = std::filesystem;

namespace {
bool make_test_png_wh(const std::string& path, int w, int h, uint8_t shade) {
    std::vector<uint8_t> bmp(static_cast<size_t>(w) * static_cast<size_t>(h), shade);
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png_create_info_struct(png);
    if (!png || !info || setjmp(png_jmpbuf(png))) {
        if (png) png_destroy_write_struct(&png, &info);
        std::fclose(fp);
        return false;
    }
    png_init_io(png, fp);
    png_set_IHDR(png, info, static_cast<png_uint_32>(w), static_cast<png_uint_32>(h),
                 8, PNG_COLOR_TYPE_GRAY, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    for (int y = 0; y < h; ++y) png_write_row(png, bmp.data() + static_cast<size_t>(y) * static_cast<size_t>(w));
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    std::fclose(fp);
    return true;
}

bool make_test_png(const std::string& path, uint8_t shade) {
    return make_test_png_wh(path, 64, 64, shade);
}

bool make_test_png_trns_palette(const std::string& path) {
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png_create_info_struct(png);
    if (!png || !info || setjmp(png_jmpbuf(png))) {
        if (png) png_destroy_write_struct(&png, &info);
        std::fclose(fp);
        return false;
    }
    png_init_io(png, fp);
    png_set_IHDR(png, info, 16, 16, 4, PNG_COLOR_TYPE_PALETTE, PNG_INTERLACE_ADAM7,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_color pal[4] = {{0, 0, 0}, {80, 80, 80}, {160, 160, 160}, {240, 240, 240}};
    png_set_PLTE(png, info, pal, 4);
    png_byte trans[2] = {0, 128};
    png_set_tRNS(png, info, trans, 2, nullptr);
    png_write_info(png, info);
    std::vector<uint8_t> rows(16 * 8, 0x01);  // 2 pixels per byte at 4-bit palette
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 8; ++x) rows[static_cast<size_t>(y) * 8 + x] = static_cast<uint8_t>(((x + y) & 1) ? 0x01 : 0x23);
    }
    std::vector<png_bytep> row_ptrs(16);
    for (int y = 0; y < 16; ++y) row_ptrs[static_cast<size_t>(y)] = rows.data() + static_cast<size_t>(y) * 8;
    png_write_image(png, row_ptrs.data());
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    std::fclose(fp);
    return true;
}
}  // namespace

static void test_cover_cache_lru_pins_corrupt_and_large_cap() {
    avocado::test::TempDir ctmp("avocado_test_covers");
    avocado::CoverCache cc(ctmp.str(), 3);
    std::vector<std::string> cover_books;
    if (fs::exists("simulator/sim_sdcard/books")) {
        for (const auto& ent : fs::recursive_directory_iterator("simulator/sim_sdcard/books")) {
            if (ent.is_regular_file() && ent.path().extension() == ".epub") {
                cover_books.push_back(ent.path().string());
            }
        }
        std::sort(cover_books.begin(), cover_books.end());
    }
    int decoded = 0;
    std::vector<std::string> used_books;
    for (const std::string& bp : cover_books) {
        TEST_CHECK(cc.get_cached_only(bp, 192, 288) == nullptr);
        if (!cc.warm_cover(bp, 192, 288)) continue;
        TEST_CHECK(cc.cached_count() == static_cast<size_t>(decoded));
        const lv_image_dsc_t* d = cc.get_cached_only(bp, 192, 288);
        TEST_CHECK(d != nullptr && d->header.w == 192 && d->header.h == 288);
        used_books.push_back(bp);
        if (++decoded == 5) break;
    }
    if (decoded >= 5) {
        TEST_CHECK(cc.pinned_count() == static_cast<size_t>(decoded));
        cc.clear_pins();
        TEST_CHECK(cc.pinned_count() == 0 && cc.cached_count() == 3);

        for (const auto& ent : fs::directory_iterator(ctmp.path())) {
            std::ofstream bad(ent.path(), std::ios::binary | std::ios::trunc);
            bad << "BAD!";
            break;
        }
        avocado::CoverCache cc2(ctmp.str(), 3);
        int ok2 = 0;
        for (const std::string& bp : used_books) {
            if (cc2.get_cached_only(bp, 192, 288) != nullptr) ++ok2;
        }
        TEST_CHECK(ok2 == decoded - 1);
    }

    // Direct PNG large-image cap (max 2 unpinned >200k px)
    avocado::test::TempDir ltmp("avocado_test_cc_large");
    fs::create_directories(ltmp.path() / "imgs");
    std::vector<std::string> imgs;
    for (int i = 0; i < 3; ++i) {
        std::string p = (ltmp.path() / "imgs" / ("w" + std::to_string(i) + ".png")).string();
        TEST_CHECK(make_test_png(p, static_cast<uint8_t>(40 + i * 60)));
        imgs.push_back(p);
    }
    avocado::CoverCache lcc((ltmp.path() / "cache").string(), 48);
    for (int i = 0; i < 3; ++i) {
        const lv_image_dsc_t* d = lcc.get_cover(imgs[i], 680, 1212);
        TEST_CHECK(d && d->header.w == 680 && d->header.h == 1212);
        TEST_CHECK(lcc.has_disk_cache(imgs[i], 680, 1212));
        lcc.clear_pins();
    }
    TEST_CHECK(lcc.cached_count() == 2);

    // MP3 ID3v2 APIC extraction + contrast-keyed wallpaper caching
    const std::string mp3_path =
        "simulator/sim_sdcard/music/Quran - Mishari Rashid al-Afasy (Murattal)/001 - Al-Fatihah.mp3";
    if (fs::exists(mp3_path)) {
        std::vector<uint8_t> raw_art;
        TEST_CHECK(avocado::CoverCache::extract_mp3_artwork(mp3_path, raw_art) && raw_art.size() > 1024);
        avocado::CoverCache mcc((ltmp.path() / "mp3_cache").string(), 4);
        TEST_CHECK(mcc.warm_cover(mp3_path, 192, 192));
        TEST_CHECK(mcc.get_cached_only(mp3_path, 192, 192) != nullptr);
        mcc.clear_pins();
    }
    const std::string jpg_wp = "simulator/sim_sdcard/wallpapers/islamic_arch_lantern.jpg";
    if (fs::exists(jpg_wp)) {
        avocado::CoverCache wcc((ltmp.path() / "wp_cache").string(), 4);
        TEST_CHECK(wcc.warm_cover(jpg_wp, 180, 260));
        wcc.set_contrast_level(9);
        TEST_CHECK(wcc.contrast_level() == 9 && wcc.get_cover(jpg_wp, 180, 260) != nullptr);
        wcc.clear_pins();
    }
}

static void test_library_model_index_filters_sorts_and_folders() {
    avocado::test::TempDir sd("avocado_test_libmodel");
    avocado::PathResolver pr(sd.str());
    pr.ensure_directories();

    sd.write_file("books/Alpha - Author One.txt", "Body text alpha.");
    sd.write_file("books/Bravo - Author Two.txt", "Body text bravo with more words here.");
    sd.write_file("books/Charlie - Author One.txt", "Body text charlie.");
    sd.write_file("books/SciFi/Delta - Author Three.txt", "Body text delta.");
    sd.write_file("books/SciFi/Echo - Author Two.txt", "Body text echo.");
    sd.write_file("books/History/Foxtrot - Author Four.txt", "Body text foxtrot.");
    if (fs::exists("simulator/sim_sdcard/books/English/Deep Work.epub")) {
        fs::copy_file("simulator/sim_sdcard/books/English/Deep Work.epub",
                      sd.path() / "books/Deep Work.epub", fs::copy_options::overwrite_existing);
    } else {
        sd.write_file("books/Golf.txt", "Golf\nAuthor Five\n\nBody text golf.");
    }

    avocado::BookProgressStore ps(pr.settings_dir());
    avocado::BookProgress p_read;
    p_read.chapter_idx = 1; p_read.progress_pct = 45; p_read.updated_ts = 2000;
    p_read.bookmarks.push_back({1, 2, "Note"});
    TEST_CHECK(ps.save((sd.path() / "books/Bravo - Author Two.txt").string(), p_read));

    avocado::BookProgress p_done;
    p_done.chapter_idx = 5; p_done.progress_pct = 100; p_done.updated_ts = 3000;
    TEST_CHECK(ps.save((sd.path() / "books/Alpha - Author One.txt").string(), p_done));

    std::string idx_path = (sd.path() / "metalio/e-ink/temp/books/library_index.tsv").string();
    avocado::LibraryIndex idx(idx_path);
    avocado::LibraryQuery q;
    q.tab = avocado::LibraryTab::Books; q.page = 0; q.page_size = 6;
    std::vector<std::string> next_covers;
    auto pg0 = avocado::build_library_page(pr, ps, idx, q, nullptr, &next_covers);
    TEST_CHECK(pg0.total_items == 7 && pg0.total_pages == 2 && pg0.items.size() == 6);
    TEST_CHECK(next_covers.size() == 1 && idx.last_probe_count() == 7);

    // Zero re-probing on reload
    avocado::LibraryIndex idx2(idx_path);
    q.page = 1;
    auto pg1 = avocado::build_library_page(pr, ps, idx2, q);
    TEST_CHECK(pg1.items.size() == 1 && idx2.last_probe_count() == 0);
    q.page = 99;
    TEST_CHECK(avocado::build_library_page(pr, ps, idx2, q).page == 1);

    // Filters & sorts
    q.page = 0; q.status = avocado::LibraryStatusFilter::Reading;
    auto rr = avocado::build_library_page(pr, ps, idx2, q);
    TEST_CHECK(rr.total_items == 1 && rr.items[0].progress == 45 && rr.items[0].bookmark_count == 1);
    q.status = avocado::LibraryStatusFilter::Finished;
    TEST_CHECK(avocado::build_library_page(pr, ps, idx2, q).total_items == 1);
    q.status = avocado::LibraryStatusFilter::Unread;
    TEST_CHECK(avocado::build_library_page(pr, ps, idx2, q).total_items == 5);
    q.status = avocado::LibraryStatusFilter::All; q.format = avocado::LibraryFormatFilter::Txt;
    TEST_CHECK(avocado::build_library_page(pr, ps, idx2, q).total_items >= 6);
    q.format = avocado::LibraryFormatFilter::Any; q.sort = avocado::LibrarySort::Progress; q.sort_asc = true;
    auto sp = avocado::build_library_page(pr, ps, idx2, q);
    TEST_CHECK(sp.items[0].progress == 100 && sp.items[1].progress == 45);

    // Categories, folders, search, sync, rename/remove
    avocado::CategoryStore cats(pr.settings_dir());
    cats.set_entry({"SciFi/Delta - Author Three.txt", "Dune", "Dune", 1.0f, "Sci-Fi"});
    cats.set_entry({"History/Foxtrot - Author Four.txt", "Islamic History", "", 0.0f, "History"});
    TEST_CHECK(cats.save());
    cats.load(true);
    q.sort = avocado::LibrarySort::Title; q.sort_asc = true;
    q.tab = avocado::LibraryTab::Categories; q.active_category = "Dune";
    TEST_CHECK(avocado::build_library_page(pr, ps, idx2, q, nullptr, nullptr, nullptr, &cats).total_items == 1);

    q.active_category.clear(); q.tab = avocado::LibraryTab::Folders; q.active_subdir.clear();
    TEST_CHECK(avocado::build_library_page(pr, ps, idx2, q).total_items == 3);
    q.active_subdir = "SciFi";
    TEST_CHECK(avocado::build_library_page(pr, ps, idx2, q).total_items == 2);
    q.active_subdir = "__root__";
    TEST_CHECK(avocado::build_library_page(pr, ps, idx2, q).total_items == 4);

    sd.write_file("books/Poetry/Ode.txt", "Author: Rabindranath Tagore\n\nWhere the mind is without fear.");
    TEST_CHECK(idx2.sync(pr) == 1 && idx2.sync(pr) == 0);
    q.tab = avocado::LibraryTab::Books; q.active_subdir.clear(); q.search = "tagore";
    TEST_CHECK(avocado::build_library_page(pr, ps, idx2, q).total_items == 1);
    q.search = "nonexistent_xyz";
    auto empty_res = avocado::build_library_page(pr, ps, idx2, q);
    TEST_CHECK(empty_res.total_items == 0 && empty_res.total_pages == 1);

    // Reverse Categories sort strict weak ordering regression (12 duplicate titles)
    std::vector<avocado::MediaEntry> dup_books;
    for (int i = 0; i < 12; ++i) {
        std::string rel = "A/dup" + std::to_string(i) + ".txt";
        sd.write_file("books/" + rel, "Same");
        avocado::MediaEntry me;
        me.name = "Same.txt"; me.rel_path = rel; me.full_path = (sd.path() / "books" / rel).string();
        me.size_bytes = 4; me.mtime_sec = 100;
        dup_books.push_back(me);
        cats.set_entry({rel, "DupCat", "", 0.0f, ""});
    }
    avocado::LibraryQuery qd;
    qd.tab = avocado::LibraryTab::Categories; qd.active_category = "DupCat";
    qd.sort = avocado::LibrarySort::Title; qd.sort_asc = false; qd.page_size = 20;
    TEST_CHECK(avocado::build_library_page(pr, ps, idx2, qd, &dup_books, nullptr, nullptr, &cats).total_items == 12);

    // Series find_next_in_series + sync_from zero-dirty reuse
    sd.write_file("books/Dune 1.txt", "book one");
    sd.write_file("books/Dune 2.txt", "book two");
    avocado::MediaEntry m1{"Dune 1.txt", (sd.path() / "books/Dune 1.txt").string(), "Dune 1.txt", false, 8, 100};
    avocado::MediaEntry m2{"Dune 2.txt", (sd.path() / "books/Dune 2.txt").string(), "Dune 2.txt", false, 8, 100};
    avocado::LibraryIndex sidx((sd.path() / "sidx.tsv").string());
    TEST_CHECK(sidx.sync_from({m1, m2}) == 2 && sidx.save());
    TEST_CHECK(sidx.find_next_in_series(m1.full_path) == m2.full_path);
    avocado::LibraryIndex sidx2((sd.path() / "sidx.tsv").string());
    TEST_CHECK(sidx2.sync_from({m1, m2}) == 0);
}

static void test_cover_preserve_aspect_fit() {
    avocado::test::TempDir tmp("avocado_test_cover_aspect");
    const std::string tall = (tmp.path() / "tall.png").string();
    const std::string wide = (tmp.path() / "wide.png").string();
    const std::string sq = (tmp.path() / "sq.png").string();
    TEST_CHECK(make_test_png_wh(tall, 100, 200, 90));
    TEST_CHECK(make_test_png_wh(wide, 200, 100, 120));
    TEST_CHECK(make_test_png_wh(sq, 120, 120, 150));

    avocado::CoverCache cc((tmp.path() / "cache").string(), 8);
    const lv_image_dsc_t* d_tall = cc.get_cover(tall, 300, 300, true);
    TEST_CHECK(d_tall && d_tall->header.w == 150 && d_tall->header.h == 300);
    const lv_image_dsc_t* d_wide = cc.get_cover(wide, 300, 200, true);
    TEST_CHECK(d_wide && d_wide->header.w == 300 && d_wide->header.h == 150);
    const lv_image_dsc_t* d_sq = cc.get_cover(sq, 240, 240, true);
    TEST_CHECK(d_sq && d_sq->header.w == 240 && d_sq->header.h == 240);
    TEST_CHECK(cc.has_disk_cache(tall, 300, 300, true));
    TEST_CHECK(!cc.has_disk_cache(tall, 300, 300, false));
    // Re-read from disk cache preserves exact fitted dimensions
    avocado::CoverCache cc2((tmp.path() / "cache").string(), 8);
    const lv_image_dsc_t* d_tall2 = cc2.get_cached_only(tall, 300, 300, true);
    TEST_CHECK(d_tall2 && d_tall2->header.w == 150 && d_tall2->header.h == 300);
}

void test_cover_nocov_orphans_extract_and_slice() {
    avocado::test::TempDir tmp("avocado_cover_nocov");
    avocado::PathResolver paths(tmp.str());
    paths.ensure_directories();

    const std::string cov_a = (tmp.path() / "books" / "SubA" / "Active.png").string();
    const std::string cov_orphan = (tmp.path() / "books" / "SubB" / "Orphan.png").string();
    const std::string nocov_book = (tmp.path() / "books" / "SubB" / "NoCover.txt").string();
    tmp.write_file("books/SubA/Active.txt", "Active book text.\n");
    tmp.write_file("books/SubB/Orphan.txt", "Orphan book text.\n");
    tmp.write_file("books/SubB/NoCover.txt", "Coverless plain text book.\n");

    TEST_CHECK(make_test_png_wh(cov_a, 160, 240, 120));
    TEST_CHECK(make_test_png_wh(cov_orphan, 160, 240, 180));

    {
        avocado::CoverCache cc(paths.cache_dir(), 8);
        TEST_CHECK(cc.warm_cover(cov_a, 96, 144, true));
        TEST_CHECK(cc.warm_cover(cov_orphan, 96, 144, true));
        TEST_CHECK(!cc.warm_cover(nocov_book, 96, 144, true));
        TEST_CHECK(cc.is_known_missing(nocov_book));

        // clear_memory_cache keeps persisted .nocov negative markers intact
        cc.clear_memory_cache();
        TEST_CHECK(cc.is_known_missing(nocov_book));
    }

    // Fresh CoverCache loads .nocov filenames from disk into memory index
    avocado::CoverCache cc_reloaded(paths.cache_dir(), 8);
    TEST_CHECK(cc_reloaded.is_known_missing(nocov_book));

    // prune_orphans removes stale .athm and .nocov while preserving active entries
    std::unordered_set<std::string> active{cov_a};
    const size_t pruned = cc_reloaded.prune_orphans(active);
    TEST_CHECK(pruned >= 2);
    TEST_CHECK(cc_reloaded.get_cached_only(cov_a, 96, 144, true) != nullptr);
    TEST_CHECK(cc_reloaded.get_cached_only(cov_orphan, 96, 144, true) == nullptr);
    TEST_CHECK(!cc_reloaded.is_known_missing(nocov_book));

    // clear_thumbnail_cache cleans both .athm and .nocov
    TEST_CHECK(!cc_reloaded.warm_cover(nocov_book, 96, 144, true));
    TEST_CHECK(cc_reloaded.is_known_missing(nocov_book));
    (void)paths.clear_thumbnail_cache();
    avocado::CoverCache cc_clean(paths.cache_dir(), 8);
    TEST_CHECK(!cc_clean.is_known_missing(nocov_book));

    // Fast ZIP-only cover byte extraction works without opening full spine/CSS
    const std::string sample_epub = "simulator/sim_sdcard/books/English/Deep Work.epub";
    if (fs::exists(sample_epub)) {
        std::vector<uint8_t> cover_bytes;
        TEST_CHECK(avocado::BookDocument::extract_cover_bytes(sample_epub, cover_bytes));
        TEST_CHECK(!cover_bytes.empty());
    }

    // Pre-scanned RAM subfolder derivation + pagination slicing
    avocado::LibraryIndex idx((tmp.path() / "lib_index.tsv").string());
    avocado::BookProgressStore prog(paths.settings_dir());
    avocado::CategoryStore cats((tmp.path() / "cats.tsv").string());
    std::vector<avocado::MediaEntry> scanned = paths.list_books_recursive();
    TEST_CHECK(scanned.size() == 3);

    avocado::LibraryQuery q;
    q.tab = avocado::LibraryTab::Folders;
    std::vector<avocado::LibraryItem> all_folders =
        avocado::build_library_all(paths, prog, idx, q, &scanned, nullptr, &cats, true);
    TEST_CHECK(all_folders.size() == 2);
    TEST_CHECK(all_folders[0].kind == avocado::LibraryItemKind::Folder &&
               all_folders[1].kind == avocado::LibraryItemKind::Folder);

    avocado::LibraryQuery qb;
    qb.tab = avocado::LibraryTab::Books;
    qb.sort = avocado::LibrarySort::Title;
    std::vector<avocado::LibraryItem> all_books =
        avocado::build_library_all(paths, prog, idx, qb, &scanned, nullptr, &cats, true);
    TEST_CHECK(all_books.size() == 3);
    std::vector<std::string> next_covers;
    auto page0 = avocado::slice_library_page(all_books, 0, 2, &next_covers);
    TEST_CHECK(page0.total_pages == 2);
    TEST_CHECK(page0.items.size() == 2);
    TEST_CHECK(next_covers.size() == 1 &&
               next_covers[0] == (tmp.path() / "books" / "SubB" / "Orphan.txt").string());
}

static void test_cover_trns_png_and_concurrent_contrast() {
    avocado::test::TempDir tmp("avocado_test_trns");
    const std::string trns_png = (tmp.path() / "trns_pal.png").string();
    TEST_CHECK(make_test_png_trns_palette(trns_png));

    avocado::CoverCache cc((tmp.path() / "cache").string(), 4);
    cc.set_contrast_level(7);
    std::vector<std::thread> workers;
    for (int t = 0; t < 4; ++t) {
        workers.emplace_back([&]() {
            const lv_image_dsc_t* img = cc.get_cover(trns_png, 48, 48, true);
            TEST_CHECK(img != nullptr);
            TEST_CHECK(img->header.w > 0 && img->header.h > 0);
        });
    }
    for (auto& th : workers) th.join();

    // Index-0 transparent pixels composite onto white background instead of reading OOB/garbage
    const lv_image_dsc_t* out = cc.get_cached_only(trns_png, 48, 48, true);
    TEST_CHECK(out != nullptr && out->header.w > 0);
    TEST_CHECK(cc.warm_cover(trns_png, 48, 48, true));
}

int main() {
    TEST_CASE("cover_cache_lru_pins_corrupt_and_large_cap", test_cover_cache_lru_pins_corrupt_and_large_cap);
    TEST_CASE("cover_preserve_aspect_fit", test_cover_preserve_aspect_fit);
    TEST_CASE("library_model_index_filters_sorts_and_folders", test_library_model_index_filters_sorts_and_folders);
    TEST_CASE("cover_nocov_orphans_extract_and_slice", test_cover_nocov_orphans_extract_and_slice);
    TEST_CASE("cover_trns_png_and_concurrent_contrast", test_cover_trns_png_and_concurrent_contrast);
    return avocado::test::finish("test_library_covers");
}
