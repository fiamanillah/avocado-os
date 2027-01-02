#include <zlib.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "avocado/engine/epub/book_cache.h"
#include "avocado/engine/epub/book_progress.h"
#include "avocado/engine/epub/epub_book.h"
#include "avocado/engine/epub/epub_internal.h"
#include "avocado/engine/epub/page_renderer.h"
#include "avocado/engine/epub/zip_reader.h"
#include "tests/test_common.h"

namespace fs = std::filesystem;

static void test_progress_store_and_subfolder_hashes() {
    avocado::test::TempDir tmp("avocado_test_prog");
    avocado::BookProgressStore store(tmp.str());

    avocado::BookProgress w;
    w.chapter_idx = 3;
    w.page_idx = 7;
    w.progress_pct = 42;
    w.reading_seconds = 900;
    w.bookmarks.push_back({3, 7, "Waste no more time arguing"});
    TEST_CHECK(store.save("/sdcard/books/Meditations.epub", w));

    avocado::BookProgress r;
    TEST_CHECK(store.load("/sdcard/books/Meditations.epub", r));
    TEST_CHECK(r.chapter_idx == 3 && r.page_idx == 7 && r.progress_pct == 42);
    TEST_CHECK(r.bookmarks.size() == 1 && r.bookmarks[0].excerpt == "Waste no more time arguing");

    // Preload + invalidate_cache
    avocado::BookProgressStore ps2(tmp.str());
    ps2.preload_dir();
    uint8_t pct = 0;
    uint64_t ts = 0;
    bool started = false;
    int ch_idx = -1;
    int pg_idx = -1;
    TEST_CHECK(ps2.get_summary("/sdcard/books/Meditations.epub", pct, ts, nullptr, &started, nullptr, nullptr, nullptr, &ch_idx, &pg_idx));
    TEST_CHECK(pct == 42 && started && ch_idx == 3 && pg_idx == 7);
    TEST_CHECK(!ps2.get_summary("/sdcard/books/never_opened.epub", pct, ts, nullptr, &started));
    TEST_CHECK(store.remove_record("/sdcard/books/Meditations.epub"));
    ps2.invalidate_cache();
    ps2.preload_dir();
    TEST_CHECK(!ps2.get_summary("/sdcard/books/Meditations.epub", pct, ts, nullptr, &started));

    // Subfolder hash separation + reset updated_ts == 0 persistence
    std::string pa = (tmp.path() / "books/A/01.txt").string();
    std::string pb = (tmp.path() / "books/B/01.txt").string();
    TEST_CHECK(avocado::BookProgressStore::hash_book_filename(pa) !=
               avocado::BookProgressStore::hash_book_filename(pb));
    avocado::BookProgress prog_a, prog_b;
    prog_a.book_path = pa; prog_a.progress_pct = 55;
    prog_b.book_path = pb; prog_b.progress_pct = 0; prog_b.updated_ts = 0;
    TEST_CHECK(store.save(pa, prog_a) && store.save(pb, prog_b));
    store.invalidate_cache();
    avocado::BookProgress la, lb;
    TEST_CHECK(store.load(pa, la) && la.progress_pct == 55 && la.updated_ts > 0);
    TEST_CHECK(store.load(pb, lb) && lb.progress_pct == 0 && lb.updated_ts == 0);
}

static void test_real_epubs_and_corrupt_resilience() {
    avocado::test::TempDir tmp("avocado_test_bad_epub");
    tmp.write_file("corrupt.epub", "PK\x03\x04TRUNCATED_GARBAGE");
    tmp.write_file("empty.txt", "");
    avocado::BookDocument bad;
    TEST_CHECK(!bad.open((tmp.path() / "corrupt.epub").string()));
    TEST_CHECK(!bad.open((tmp.path() / "missing.epub").string()));

    avocado::BookDocument empty_txt;
    if (empty_txt.open((tmp.path() / "empty.txt").string())) {
        std::vector<avocado::Paragraph> p;
        empty_txt.load_chapter(0, p);
    }

    avocado::PageRenderer renderer;
    avocado::RenderStyle style;
    style.primary_font_path = "simulator/sim_sdcard/fonts/UnifiedReader-AllInOne.ttf";
    style.fallback_font_paths = {"assets/fonts/NotoSerif-Regular.ttf"};
    TEST_CHECK(renderer.configure(style));

    const char* epubs[] = {
        "simulator/sim_sdcard/books/English/Deep Work.epub",
        "simulator/sim_sdcard/books/Bangla/Paradoxical Sajid.epub",
        "simulator/sim_sdcard/books/Islamic/The Clear Quran - A Thematic English Translation_ English with Arabic Text _ Side By Side.epub",
    };

    for (const char* path : epubs) {
        if (!fs::exists(path)) continue;
        avocado::BookDocument doc;
        TEST_CHECK(doc.open(path));
        TEST_CHECK(doc.chapter_count() > 0 && !doc.toc().empty());

        std::vector<avocado::Paragraph> paras;
        int ch = std::min(2, doc.chapter_count() - 1);
        TEST_CHECK(doc.load_chapter(ch, paras) && !paras.empty());

        std::vector<avocado::RenderedPage> pages;
        renderer.paginate(paras, pages);
        TEST_CHECK(!pages.empty());

        std::vector<avocado::WordBox> boxes;
        const lv_image_dsc_t* dsc = renderer.render_page(pages[0], boxes);
        TEST_CHECK(dsc != nullptr && dsc->data != nullptr && !boxes.empty());

        size_t ink_pixels = 0;
        for (size_t i = 0; i < dsc->data_size; ++i) {
            if (dsc->data[i] < 200) ++ink_pixels;
        }
        TEST_CHECK(ink_pixels > 500);

        // Preload page-0 + O(1) adopt matches full paginate
        std::vector<avocado::RenderedPage> pre, adopted;
        TEST_CHECK(renderer.preload_chapter_first_page(paras, pre));
        TEST_CHECK(renderer.adopt_preloaded_chapter(paras, adopted, std::move(pre)));
        TEST_CHECK(!adopted.empty() && adopted[0].first_excerpt == pages[0].first_excerpt);
        renderer.paginate_to_end(adopted);
        TEST_CHECK(adopted.size() == pages.size());
    }

    // In-book search (valid + empty query)
    if (fs::exists("simulator/sim_sdcard/books/English/Deep Work.epub")) {
        avocado::BookDocument doc;
        TEST_CHECK(doc.open("simulator/sim_sdcard/books/English/Deep Work.epub"));
        std::vector<avocado::BookSearchHit> hits;
        doc.search_text("attention", hits, 10);
        TEST_CHECK(!hits.empty() && !hits[0].snippet.empty());
        hits.clear();
        doc.search_text("", hits, 10);
        TEST_CHECK(hits.empty());
    }
}

static void test_epub_links_footnotes_and_real_quran() {
    avocado::test::TempDir ftmp("avocado_test_links_fn");
    std::string epub_p = (ftmp.path() / "links.epub").string();
    {
        auto put_u16 = [](std::string& b, uint16_t v) {
            b.push_back(static_cast<char>(v & 0xFF));
            b.push_back(static_cast<char>((v >> 8) & 0xFF));
        };
        auto put_u32 = [](std::string& b, uint32_t v) {
            for (int s = 0; s < 32; s += 8) b.push_back(static_cast<char>((v >> s) & 0xFF));
        };
        std::vector<std::pair<std::string, std::string>> entries = {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\"><rootfiles>"
             "<rootfile full-path=\"OEBPS/content.opf\"/></rootfiles></container>"},
            {"OEBPS/content.opf",
             "<package><metadata><dc:title>Links Test</dc:title><dc:creator>Author</dc:creator></metadata>"
             "<manifest>"
             "<item id=\"toc\" href=\"toc.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"c1\" href=\"ch1.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"nt\" href=\"My%20Notes.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "</manifest><spine><itemref idref=\"toc\"/><itemref idref=\"c1\"/><itemref idref=\"nt\"/></spine></package>"},
            {"OEBPS/toc.xhtml",
             "<html><body><h1>Contents</h1><ul>"
             "<li><a href=\"ch1.xhtml\"><span>Chapter 1</span> — The Boy Who Lived</a></li>"
             "<li><a href=\"ch1.xhtml#filepos10016\">Anchor Jump</a></li>"
             "<li><a href=\"https://example.com\">External Ignored</a></li>"
             "</ul></body></html>"},
            {"OEBPS/ch1.xhtml",
             "<html><body>"
             "<p id=\"filepos10016\"></p><p>Chapter 1 starts here with a reference"
             " <sup class=\"n\"><a class=\"noteref\" href=\"My%20Notes.xhtml#note_1\">1</a></sup>"
             " and <a href=\"My%20Notes.xhtml#en_2\"><sup>2</sup></a>"
             " and <a href=\"#inline_fn\">[391]</a>.</p>"
             "<aside id=\"inline_fn\"><p>Inline footnote body text explaining the verse.</p></aside>"
             "</body></html>"},
            {"OEBPS/My Notes.xhtml",
             "<html><body>"
             "<p id=\"note_1\">First note with বাংলা ব্যাখ্যা included here.</p>"
             "<p id=\"en_2\">Second endnote explanation.</p>"
             "</body></html>"},
        };
        std::string body, cd;
        for (const auto& kv : entries) {
            const uint32_t off = static_cast<uint32_t>(body.size());
            const uint32_t crc = static_cast<uint32_t>(
                crc32(0L, reinterpret_cast<const Bytef*>(kv.second.data()),
                      static_cast<uInt>(kv.second.size())));
            const uint32_t sz = static_cast<uint32_t>(kv.second.size());
            const uint16_t nlen = static_cast<uint16_t>(kv.first.size());
            put_u32(body, 0x04034b50u); put_u16(body, 20); put_u16(body, 0); put_u16(body, 0);
            put_u16(body, 0); put_u16(body, 0); put_u32(body, crc); put_u32(body, sz); put_u32(body, sz);
            put_u16(body, nlen); put_u16(body, 0);
            body += kv.first; body += kv.second;
            put_u32(cd, 0x02014b50u); put_u16(cd, 20); put_u16(cd, 20); put_u16(cd, 0); put_u16(cd, 0);
            put_u16(cd, 0); put_u16(cd, 0); put_u32(cd, crc); put_u32(cd, sz); put_u32(cd, sz);
            put_u16(cd, nlen); put_u16(cd, 0); put_u16(cd, 0); put_u16(cd, 0); put_u16(cd, 0);
            put_u32(cd, 0); put_u32(cd, off);
            cd += kv.first;
        }
        const uint32_t cd_off = static_cast<uint32_t>(body.size());
        const uint32_t cd_sz = static_cast<uint32_t>(cd.size());
        const uint16_t n_ent = static_cast<uint16_t>(entries.size());
        body += cd;
        put_u32(body, 0x06054b50u); put_u16(body, 0); put_u16(body, 0);
        put_u16(body, n_ent); put_u16(body, n_ent);
        put_u32(body, cd_sz); put_u32(body, cd_off); put_u16(body, 0);
        std::ofstream zf(epub_p, std::ios::binary | std::ios::trunc);
        zf.write(body.data(), static_cast<std::streamsize>(body.size()));
    }

    avocado::BookDocument doc;
    TEST_CHECK(doc.open(epub_p));
    TEST_CHECK(doc.chapter_count() == 3);
    TEST_CHECK(doc.find_chapter_by_href("OEBPS/ch1.xhtml") == 1);
    TEST_CHECK(doc.find_chapter_by_href("OEBPS/My Notes.xhtml") == 2);
    TEST_CHECK(doc.find_chapter_by_href("OEBPS/missing.xhtml") == -1);

    std::vector<avocado::Paragraph> toc_paras, c1_paras;
    TEST_CHECK(doc.load_chapter(0, toc_paras) && toc_paras.size() >= 4);
    TEST_CHECK(toc_paras[1].links.size() == 1 && toc_paras[1].links[0].target_href == "OEBPS/ch1.xhtml");
    TEST_CHECK(!toc_paras[1].links[0].is_footnote);
    TEST_CHECK(toc_paras[2].links.size() == 1 && toc_paras[2].links[0].fragment == "filepos10016");
    TEST_CHECK(toc_paras[3].links.empty());

    TEST_CHECK(doc.load_chapter(1, c1_paras) && !c1_paras.empty());
    TEST_CHECK(std::find(c1_paras[0].anchor_ids.begin(), c1_paras[0].anchor_ids.end(), "filepos10016") !=
               c1_paras[0].anchor_ids.end());
    TEST_CHECK(c1_paras[0].links.size() == 3);

    std::string ftitle, fbody;
    int fch = -1, fpa = -1;
    TEST_CHECK(doc.resolve_footnote(1, "OEBPS/My Notes.xhtml", "note_1", ftitle, fbody, fch, fpa, &c1_paras));
    TEST_CHECK(fch == 2 && fpa == 0 && fbody.find("বাংলা") != std::string::npos);
    TEST_CHECK(doc.resolve_footnote(1, "", "inline_fn", ftitle, fbody, fch, fpa, &c1_paras));
    TEST_CHECK(fch == 1 && fpa == 1 && fbody.find("Inline footnote") != std::string::npos);

    avocado::PageRenderer pr;
    avocado::RenderStyle rs;
    rs.primary_font_path = "assets/fonts/NotoSans-Regular.ttf";
    if (fs::exists(rs.primary_font_path)) {
        pr.configure(rs);
        std::vector<avocado::RenderedPage> pages;
        pr.paginate(c1_paras, pages);
        TEST_CHECK(!pages.empty() && !pages[0].links.empty());
        std::vector<avocado::WordBox> wbs;
        pr.render_page(pages[0], wbs);
        int fn_words = 0;
        for (const auto& wb : wbs) {
            if (wb.link_idx >= 0 && pages[0].links[static_cast<size_t>(wb.link_idx)].is_footnote) ++fn_words;
        }
        TEST_CHECK(fn_words >= 3 && avocado::PageRenderer::find_page_for_para(pages, 1) >= 0);
    }

    const std::string qpath =
        "simulator/sim_sdcard/books/Islamic/The Clear Quran - A Thematic English Translation_ English with Arabic Text _ Side By Side.epub";
    if (fs::exists(qpath)) {
        avocado::BookDocument qdoc;
        TEST_CHECK(qdoc.open(qpath));
        bool found_fn = false, resolved_fn = false;
        std::vector<avocado::Paragraph> qparas;
        const int lim = std::min(qdoc.chapter_count(), 40);
        for (int ch = 0; ch < lim && !resolved_fn; ++ch) {
            if (!qdoc.load_chapter(ch, qparas)) continue;
            for (const auto& p : qparas) {
                for (const auto& il : p.links) {
                    if (!il.is_footnote || il.fragment.empty()) continue;
                    found_fn = true;
                    std::string ft, fb;
                    int tch = -1, tp = -1;
                    if (qdoc.resolve_footnote(ch, il.target_href, il.fragment, ft, fb, tch, tp, &qparas)) {
                        resolved_fn = true;
                        break;
                    }
                }
                if (resolved_fn) break;
            }
        }
        TEST_CHECK(found_fn && resolved_fn);
    }
}

static void test_eidx_pidx_and_page_progress() {
    avocado::test::TempDir v8tmp("avocado_test_eidx");
    std::string sname;
    float sidx = 0.0f;
    TEST_CHECK(avocado::parse_series_from_name("Harry Potter Book 1.epub", sname, sidx));
    TEST_CHECK(sidx == 1.0f && sname == "Harry Potter");
    TEST_CHECK(avocado::parse_series_from_name("Paradoxical Sajid 2.epub", sname, sidx));
    TEST_CHECK(sidx == 2.0f && sname == "Paradoxical Sajid");
    TEST_CHECK(avocado::parse_series_from_name("হিমু খণ্ড ২.epub", sname, sidx));
    TEST_CHECK(sidx == 2.0f && !sname.empty());

    v8tmp.write_file("books/cache_test.epub", "placeholder bytes for cache validation");
    const std::string fake_book = (v8tmp.path() / "books/cache_test.epub").string();
    const std::string cache_dir = (v8tmp.path() / "cache").string();
    fs::create_directories(cache_dir);

    avocado::EpubIndexData ei;
    ei.file_size = 1000; ei.mtime = 123456; ei.opf_dir = "OEBPS/";
    ei.title = "Cache Test"; ei.author = "Tester"; ei.series = "Saga"; ei.series_index = 1.0f;
    ei.spine_hrefs = {"OEBPS/ch1.xhtml"};
    ei.chapter_bytes = {4096};
    ei.zip_entries = {{"OEBPS/ch1.xhtml", {0, 4096, 4096, 0}}};
    TEST_CHECK(avocado::save_epub_index(cache_dir, fake_book, ei));
    avocado::EpubIndexData ei2;
    TEST_CHECK(avocado::load_epub_index(cache_dir, fake_book, 1000, 123456, ei2));
    TEST_CHECK(ei2.title == "Cache Test" && ei2.series == "Saga");
    TEST_CHECK(!avocado::load_epub_index(cache_dir, fake_book, 999, 123456, ei2));
    {
        std::ofstream cf(avocado::epub_index_path(cache_dir, fake_book), std::ios::binary | std::ios::trunc);
        cf << "BAD!";
    }
    TEST_CHECK(!avocado::load_epub_index(cache_dir, fake_book, 1000, 123456, ei2));

    avocado::PaginationIndexData pi;
    pi.file_size = 1000; pi.mtime = 123456; pi.layout_sig = 0xCAFEBABE12345678ULL;
    pi.chapter_count = 3; pi.total_pages = 42; pi.chapter_pages = {10, 12, 20};
    TEST_CHECK(avocado::save_pagination_index(cache_dir, fake_book, pi));
    avocado::PaginationIndexData pi2;
    TEST_CHECK(avocado::load_pagination_index(cache_dir, fake_book, 1000, 123456, pi.layout_sig, pi2));
    TEST_CHECK(pi2.total_pages == 42 && pi2.chapter_pages[2] == 20);
    TEST_CHECK(!avocado::load_pagination_index(cache_dir, fake_book, 1000, 123456, 0x1111ULL, pi2));
    uint32_t peek_tot = 0; bool peek_done = false;
    TEST_CHECK(avocado::peek_pagination_total_pages(cache_dir, fake_book, 1000, 123456, peek_tot, peek_done));
    TEST_CHECK(peek_tot == 42 && peek_done);

    // Weighted page progress & KoSync percentage mapping
    std::vector<uint32_t> bytes = {500u, 1800u, 18000u};
    std::vector<int> known;
    auto e0 = avocado::estimate_book_page_progress(bytes, known, 0, 0, 1);
    TEST_CHECK(e0.current_page == 1 && e0.total_pages == 12 && e0.percent == 8);
    known.assign(3, 0);
    known[1] = 1;
    auto e2 = avocado::estimate_book_page_progress(bytes, known, 2, 5, 10);
    TEST_CHECK(e2.current_page == 8 && e2.total_pages == 12 && e2.percent == 67);
    auto elast = avocado::estimate_book_page_progress(bytes, known, 2, 9, 10);
    TEST_CHECK(elast.current_page == 12 && elast.total_pages == 12 && elast.percent == 100);
    std::vector<uint32_t> one_ch = {5400u};
    auto es = avocado::estimate_book_page_progress(one_ch, {}, 0, 3, 10);
    TEST_CHECK(es.current_page == 4 && es.total_pages == 10 && es.percent == 40);

    int ch = -1; float ch_frac = -1.0f;
    avocado::map_percentage_to_chapter_page(bytes, 0.5f, ch, ch_frac);
    TEST_CHECK(ch == 2 && ch_frac > 0.35f && ch_frac < 0.55f);
    avocado::map_percentage_to_chapter_page(bytes, 0.0f, ch, ch_frac);
    TEST_CHECK(ch == 0 && ch_frac == 0.0f);
    avocado::map_percentage_to_chapter_page(bytes, 1.0f, ch, ch_frac);
    TEST_CHECK(ch == 2 && ch_frac >= 0.99f);
}

static void test_xhtml_css_xml_audit_fixes() {
    // 1. Quoted attr= trap in get_attr_sv
    TEST_CHECK(avocado::epub_internal::get_attr_sv("p data-x=\"foo align=left\" align=\"center\"", "align") == "center");
    // 2. HTML comments with '>', <script> with '<', self-closing block align isolation
    std::vector<avocado::Paragraph> paras;
    const std::string xhtml =
        "<html><head><title>T</title><script>if (a < b && c > d) x();</script></head>"
        "<body><!-- check a > b -->"
        "<div style=\"text-align:center\" />"
        "<p>Clean body text</p>"
        "</body></html>";
    std::unordered_set<std::string> empty_classes;
    avocado::epub_internal::parse_xhtml_to_paragraphs(xhtml, "", empty_classes, empty_classes, paras);
    TEST_CHECK(paras.size() == 1);
    TEST_CHECK(paras[0].text == "Clean body text");
    TEST_CHECK(!paras[0].align_center);

    // 2b. O(N) forward-pass XHTML link word-indexing across multiple links in one paragraph
    std::vector<avocado::Paragraph> lparas;
    const std::string link_xhtml =
        "<html><body><p>Alpha <a href=\"#n1\">two words</a> mid <a href=\"ch2.xhtml\">last</a> end.</p></body></html>";
    avocado::epub_internal::parse_xhtml_to_paragraphs(link_xhtml, "OEBPS/ch1.xhtml", empty_classes, empty_classes, lparas);
    TEST_CHECK(lparas.size() == 1 && lparas[0].links.size() == 2);
    TEST_CHECK(lparas[0].links[0].start_word == 1 && lparas[0].links[0].end_word == 2);
    TEST_CHECK(lparas[0].links[1].start_word == 4 && lparas[0].links[1].end_word == 4);
    // 3. CSS @media wrapper rules + comment stripping
    std::unordered_set<std::string> centered, right;
    avocado::epub_internal::parse_css_alignments(
        "@media screen { /* .ignored { text-align: right; } */ .cbox { text-align: center; } }"
        ".rbox { text-align: right; }",
        centered, right);
    TEST_CHECK(centered.count("cbox") == 1 && right.count("rbox") == 1 && right.count("ignored") == 0);
    // 4. UTF-8 safe 120-byte subject truncation (no split multi-byte Bangla chars)
    std::string opf = "<metadata>";
    for (int i = 0; i < 12; ++i) {
        opf += "<dc:subject>বাংলাদেশ" + std::to_string(i) + "</dc:subject>";
    }
    opf += "</metadata>";
    std::string subj = avocado::epub_internal::extract_subjects(opf);
    TEST_CHECK(subj.size() <= 120);
    // Verify trailing UTF-8 sequence is valid (no dangling continuation/lead byte)
    size_t i = 0;
    while (i < subj.size()) {
        unsigned char c = static_cast<unsigned char>(subj[i]);
        size_t len = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 4));
        TEST_CHECK(i + len <= subj.size());
        i += len;
    }

    // 5. ZipReader rejects deflate ratio bombs & forged comp_size before allocation
    avocado::test::TempDir ztmp("avocado_test_zip_bomb");
    const std::string bomb_zip = (ztmp.path() / "bomb.zip").string();
    {
        auto wr16 = [](std::vector<uint8_t>& b, uint16_t v) {
            b.push_back(static_cast<uint8_t>(v & 0xFF));
            b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        };
        auto wr32 = [](std::vector<uint8_t>& b, uint32_t v) {
            b.push_back(static_cast<uint8_t>(v & 0xFF));
            b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
            b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
            b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
        };
        std::vector<uint8_t> z;
        // Entry 1: deflate ratio bomb (comp=1, uncomp=2000000 > 1032*1)
        const uint32_t l1 = 0;
        wr32(z, 0x04034b50u); wr16(z, 20); wr16(z, 0); wr16(z, 8); wr16(z, 0); wr16(z, 0);
        wr32(z, 0); wr32(z, 1); wr32(z, 2000000u); wr16(z, 4); wr16(z, 0);
        z.insert(z.end(), {'b', 'o', 'm', 'b'});
        z.push_back(0x03);
        // Entry 2: STORE mismatch (comp=4, uncomp=8)
        const uint32_t l2 = static_cast<uint32_t>(z.size());
        wr32(z, 0x04034b50u); wr16(z, 20); wr16(z, 0); wr16(z, 0); wr16(z, 0); wr16(z, 0);
        wr32(z, 0); wr32(z, 4); wr32(z, 8); wr16(z, 5); wr16(z, 0);
        z.insert(z.end(), {'s', 't', 'o', 'r', 'e'});
        z.insert(z.end(), {1, 2, 3, 4});
        // Central directory
        const uint32_t cd_off = static_cast<uint32_t>(z.size());
        auto add_cd = [&](const char* nm, uint16_t meth, uint32_t cs, uint32_t us, uint32_t lho) {
            const uint16_t nlen = static_cast<uint16_t>(std::string_view(nm).size());
            wr32(z, 0x02014b50u); wr16(z, 20); wr16(z, 20); wr16(z, 0); wr16(z, meth);
            wr16(z, 0); wr16(z, 0); wr32(z, 0); wr32(z, cs); wr32(z, us);
            wr16(z, nlen); wr16(z, 0); wr16(z, 0); wr16(z, 0); wr16(z, 0);
            wr32(z, 0); wr32(z, lho);
            z.insert(z.end(), nm, nm + nlen);
        };
        add_cd("bomb", 8, 1, 2000000u, l1);
        add_cd("store", 0, 4, 8, l2);
        const uint32_t cd_sz = static_cast<uint32_t>(z.size()) - cd_off;
        wr32(z, 0x06054b50u); wr16(z, 0); wr16(z, 0); wr16(z, 2); wr16(z, 2);
        wr32(z, cd_sz); wr32(z, cd_off); wr16(z, 0);
        std::ofstream zf(bomb_zip, std::ios::binary);
        zf.write(reinterpret_cast<const char*>(z.data()), static_cast<std::streamsize>(z.size()));
    }
    avocado::ZipReader zr;
    TEST_CHECK(zr.open(bomb_zip));
    TEST_CHECK(zr.has_entry("bomb") && zr.has_entry("store"));
    zr.close_file_only();
    TEST_CHECK(!zr.is_open() && zr.has_entry("bomb"));
    TEST_CHECK(zr.reopen_file_only(bomb_zip) && zr.is_open());
    std::string sout;
    std::vector<uint8_t> vout;
    TEST_CHECK(!zr.read_entry("bomb", sout));
    TEST_CHECK(!zr.read_entry("bomb", vout));
    TEST_CHECK(!zr.read_entry("store", sout));
    TEST_CHECK(!zr.read_entry("store", vout));

    // TOC #fragment preservation + multi-hit per-chapter search with para_idx
    std::string frag_epub = (ztmp.path() / "frag_search.epub").string();
    {
        auto put_u16 = [](std::string& b, uint16_t v) {
            b.push_back(static_cast<char>(v & 0xFF));
            b.push_back(static_cast<char>((v >> 8) & 0xFF));
        };
        auto put_u32 = [](std::string& b, uint32_t v) {
            for (int s = 0; s < 32; s += 8) b.push_back(static_cast<char>((v >> s) & 0xFF));
        };
        std::vector<std::pair<std::string, std::string>> entries = {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\"><rootfiles>"
             "<rootfile full-path=\"OEBPS/content.opf\"/></rootfiles></container>"},
            {"OEBPS/content.opf",
             "<package><metadata><dc:title>Frag Search</dc:title></metadata>"
             "<manifest>"
             "<item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>"
             "<item id=\"c1\" href=\"book.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "</manifest><spine toc=\"ncx\"><itemref idref=\"c1\"/></spine></package>"},
            {"OEBPS/toc.ncx",
             "<ncx><navMap>"
             "<navPoint id=\"n1\"><navLabel><text>Part One</text></navLabel><content src=\"book.xhtml#sec1\"/></navPoint>"
             "<navPoint id=\"n2\"><navLabel><text>Part Two</text></navLabel><content src=\"book.xhtml#sec2\"/></navPoint>"
             "</navMap></ncx>"},
            {"OEBPS/book.xhtml",
             "<html><body>"
             "<h2 id=\"sec1\">Part One</h2><p>Alpha needle here.</p>"
             "<h2 id=\"sec2\">Part Two</h2><p>Another needle later in same file.</p>"
             "</body></html>"},
        };
        std::string zip_bytes, cd;
        uint16_t cnt = 0;
        for (const auto& [name, data] : entries) {
            uint32_t lho = static_cast<uint32_t>(zip_bytes.size());
            zip_bytes += "PK\x03\x04";
            put_u16(zip_bytes, 20); put_u16(zip_bytes, 0); put_u16(zip_bytes, 0);
            put_u16(zip_bytes, 0); put_u16(zip_bytes, 0);
            put_u32(zip_bytes, 0);
            put_u32(zip_bytes, static_cast<uint32_t>(data.size()));
            put_u32(zip_bytes, static_cast<uint32_t>(data.size()));
            put_u16(zip_bytes, static_cast<uint16_t>(name.size()));
            put_u16(zip_bytes, 0);
            zip_bytes += name + data;
            cd += "PK\x01\x02";
            put_u16(cd, 20); put_u16(cd, 20); put_u16(cd, 0); put_u16(cd, 0);
            put_u16(cd, 0); put_u16(cd, 0);
            put_u32(cd, 0);
            put_u32(cd, static_cast<uint32_t>(data.size()));
            put_u32(cd, static_cast<uint32_t>(data.size()));
            put_u16(cd, static_cast<uint16_t>(name.size()));
            put_u16(cd, 0); put_u16(cd, 0); put_u16(cd, 0); put_u16(cd, 0);
            put_u32(cd, 0); put_u32(cd, lho);
            cd += name;
            ++cnt;
        }
        uint32_t cd_off = static_cast<uint32_t>(zip_bytes.size());
        zip_bytes += cd + "PK\x05\x06";
        put_u16(zip_bytes, 0); put_u16(zip_bytes, 0); put_u16(zip_bytes, cnt); put_u16(zip_bytes, cnt);
        put_u32(zip_bytes, static_cast<uint32_t>(cd.size()));
        put_u32(zip_bytes, cd_off); put_u16(zip_bytes, 0);
        std::ofstream ef(frag_epub, std::ios::binary);
        ef.write(zip_bytes.data(), static_cast<std::streamsize>(zip_bytes.size()));
    }
    avocado::BookDocument fdoc;
    TEST_CHECK(fdoc.open(frag_epub, ztmp.str()));
    TEST_CHECK(fdoc.toc().size() == 2);
    TEST_CHECK(fdoc.toc()[0].fragment == "sec1" && fdoc.toc()[1].fragment == "sec2");
    std::vector<avocado::BookSearchHit> bhits;
    fdoc.search_text("needle", bhits, 10);
    TEST_CHECK(bhits.size() == 2 && bhits[0].para_idx != bhits[1].para_idx);

    // Audit fixes #2/#3: ZipReader path normalization (\, ./, case, %XX) + HTML comments before <body>
    std::string messy_zip = (ztmp.path() / "messy_paths.zip").string();
    {
        auto put_u16 = [](std::string& b, uint16_t v) {
            b.push_back(static_cast<char>(v & 0xFF));
            b.push_back(static_cast<char>((v >> 8) & 0xFF));
        };
        auto put_u32 = [](std::string& b, uint32_t v) {
            for (int s = 0; s < 32; s += 8) b.push_back(static_cast<char>((v >> s) & 0xFF));
        };
        std::vector<std::pair<std::string, std::string>> zentries = {
            {"OEBPS\\Text\\Chapter%20One.xhtml",
             "<!-- <body>fake comment body</body> --><style>body{color:black}</style>"
             "<html><body><article><p>Alpha chapter body</p></article></body></html>"},
        };
        std::string zb, cd;
        uint16_t cnt = 0;
        for (const auto& [name, data] : zentries) {
            uint32_t lho = static_cast<uint32_t>(zb.size());
            zb += "PK\x03\x04";
            put_u16(zb, 20); put_u16(zb, 0); put_u16(zb, 0); put_u16(zb, 0); put_u16(zb, 0);
            put_u32(zb, 0);
            put_u32(zb, static_cast<uint32_t>(data.size()));
            put_u32(zb, static_cast<uint32_t>(data.size()));
            put_u16(zb, static_cast<uint16_t>(name.size()));
            put_u16(zb, 0);
            zb += name + data;
            cd += "PK\x01\x02";
            put_u16(cd, 20); put_u16(cd, 20); put_u16(cd, 0); put_u16(cd, 0);
            put_u16(cd, 0); put_u16(cd, 0); put_u32(cd, 0);
            put_u32(cd, static_cast<uint32_t>(data.size()));
            put_u32(cd, static_cast<uint32_t>(data.size()));
            put_u16(cd, static_cast<uint16_t>(name.size()));
            put_u16(cd, 0); put_u16(cd, 0); put_u16(cd, 0); put_u16(cd, 0);
            put_u32(cd, 0); put_u32(cd, lho);
            cd += name;
            ++cnt;
        }
        uint32_t cd_off = static_cast<uint32_t>(zb.size());
        zb += cd + "PK\x05\x06";
        put_u16(zb, 0); put_u16(zb, 0); put_u16(zb, cnt); put_u16(zb, cnt);
        put_u32(zb, static_cast<uint32_t>(cd.size()));
        put_u32(zb, cd_off); put_u16(zb, 0);
        std::ofstream zf(messy_zip, std::ios::binary);
        zf.write(zb.data(), static_cast<std::streamsize>(zb.size()));
    }
    avocado::ZipReader mz;
    TEST_CHECK(mz.open(messy_zip));
    TEST_CHECK(mz.has_entry("OEBPS/Text/Chapter%20One.xhtml"));
    TEST_CHECK(mz.has_entry("./oebps/text/chapter%20one.xhtml"));
    std::string xhtml_data;
    TEST_CHECK(mz.read_entry("OEBPS/Text/Chapter One.xhtml", xhtml_data));
    avocado::ZipEntry ze{};
    TEST_CHECK(mz.get_entry("./OEBPS/TEXT/CHAPTER ONE.XHTML", ze));
    TEST_CHECK(mz.has_entry("OEBPS//Text/./Chapter%20One.xhtml"));
    TEST_CHECK(mz.has_entry(".//OEBPS\\Text/Chapter%20One.xhtml"));
    avocado::ZipReader mz_idx;
    TEST_CHECK(mz_idx.open_indexed(messy_zip, {{"OEBPS/Text/Chapter%20One.xhtml", ze}}));
    TEST_CHECK(mz_idx.has_entry("oebps/text/chapter one.xhtml"));
    std::string xhtml_idx;
    TEST_CHECK(mz_idx.read_entry("./OEBPS/TEXT/CHAPTER%20ONE.XHTML", xhtml_idx));
    TEST_CHECK(xhtml_idx == xhtml_data);
    std::vector<avocado::Paragraph> messy_paras;
    avocado::epub_internal::parse_xhtml_to_paragraphs(xhtml_data, "", empty_classes, empty_classes, messy_paras);
    TEST_CHECK(messy_paras.size() == 1 && messy_paras[0].text == "Alpha chapter body");

    // '+' in EPUB OPF/anchor hrefs must not be mangled into spaces
    TEST_CHECK(avocado::epub_internal::normalize_zip_path("OEBPS", "Text/C++_Guide+v1.xhtml#sec+2") ==
               "OEBPS/Text/C++_Guide+v1.xhtml");

    // Crash recovery on BookProgressStore restores .pos.bak when .pos is absent
    avocado::test::TempDir pos_tmp("avocado_test_pos_bak");
    avocado::BookProgressStore ps(pos_tmp.str());
    avocado::BookProgress bp;
    bp.book_path = pos_tmp.str() + "/books/C++.epub";
    bp.chapter_idx = 4;
    bp.page_idx = 12;
    bp.progress_pct = 55;
    TEST_CHECK(ps.save(bp.book_path, bp));
    const std::string ppath = pos_tmp.str() + "/books/" + avocado::BookProgressStore::hash_book_filename(bp.book_path) + ".pos";
    std::error_code ec;
    fs::rename(ppath, ppath + ".bak", ec);
    TEST_CHECK(!ec && !fs::exists(ppath));
    avocado::BookProgress bp_rec;
    TEST_CHECK(ps.load(bp.book_path, bp_rec));
    TEST_CHECK(bp_rec.chapter_idx == 4 && bp_rec.page_idx == 12 && bp_rec.progress_pct == 55);
    ps.cache_summary(bp.book_path, 60, 12345);
    auto snap = ps.cached_summaries();
    TEST_CHECK(!snap.empty());
}

int main() {
    TEST_CASE("progress_store_and_subfolder_hashes", test_progress_store_and_subfolder_hashes);
    TEST_CASE("real_epubs_and_corrupt_resilience", test_real_epubs_and_corrupt_resilience);
    TEST_CASE("epub_links_footnotes_and_real_quran", test_epub_links_footnotes_and_real_quran);
    TEST_CASE("eidx_pidx_and_page_progress", test_eidx_pidx_and_page_progress);
    TEST_CASE("xhtml_css_xml_audit_fixes", test_xhtml_css_xml_audit_fixes);
    return avocado::test::finish("test_epub_book");
}
