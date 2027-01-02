#include <cmath>
#include <cstring>
#include <filesystem>
#include <unordered_set>
#include <vector>

#include "avocado/engine/epub/epub_book.h"
#include "avocado/engine/epub/page_renderer.h"
#include "tests/test_common.h"

namespace fs = std::filesystem;

namespace {
size_t count_dark(const lv_image_dsc_t* img) {
    size_t c = 0;
    for (size_t i = 0; i < img->data_size; ++i) if (img->data[i] < 160) ++c;
    return c;
}
}  // namespace

static void test_embolden_contrast_align_and_frames() {
    avocado::PageRenderer pr;
    avocado::RenderStyle st;
    st.primary_font_path = "assets/fonts/NotoSerif-Regular.ttf";
    st.fallback_font_paths = {
        "assets/fonts/NotoSerifBengali-Regular.ttf",
        "assets/fonts/NotoNaskhArabic-Regular.ttf",
        "simulator/sim_sdcard/fonts/UnifiedReader-AllInOne.ttf",
    };
    st.width = 600; st.height = 800; st.margin_x = 12; st.margin_y = 8;
    st.font_size = 28; st.weight_level = 1; st.contrast = 1; st.text_align = 1;
    st.first_line_indent = true; st.paragraph_spacing = true; st.para_spacing_px = 28;
    st.page_frame = 2;
    TEST_CHECK(pr.configure(st));
    const int reloads_initial = pr.face_reload_count();
    TEST_CHECK(reloads_initial >= 1 && pr.effective_margin_x() >= 36 && pr.effective_margin_y() >= 36);

    std::vector<avocado::Paragraph> paras = {
        {"Chapter One", true, false, false, ""},
        {"It was the best of times, it was the worst of times, it was the age of wisdom, it was the age of foolishness, it was the epoch of belief, it was the epoch of incredulity.", false, false, false, ""},
        {"We had everything before us, we had nothing before us, we were all going direct to Heaven, we were all going direct the other way.", false, false, false, ""},
    };
    std::vector<avocado::RenderedPage> pages;
    pr.paginate(paras, pages);
    TEST_CHECK(!pages.empty());

    std::vector<avocado::WordBox> wboxes, wboxes2;
    const lv_image_dsc_t* reg_img = pr.render_page(pages[0], wboxes);
    TEST_CHECK(reg_img != nullptr && wboxes.size() >= 10);
    std::vector<uint8_t> first_pass(reg_img->data, reg_img->data + reg_img->data_size);
    const lv_image_dsc_t* reg_img2 = pr.render_page(pages[0], wboxes2);
    TEST_CHECK(reg_img2 != nullptr && std::memcmp(reg_img2->data, first_pass.data(), first_pass.size()) == 0);
    for (const auto& wb : wboxes) {
        TEST_CHECK(wb.x >= 20 && wb.x + wb.w <= st.width - 20);
        TEST_CHECK(wb.y >= 20 && wb.y + wb.h <= st.height - 20);
    }
    TEST_CHECK(pages[0].lines.size() >= 4 && pages[0].lines[1].x_start > pages[0].lines[2].x_start + 20);
    const size_t reg_ink = count_dark(reg_img);

    st.weight_level = 5;
    TEST_CHECK(pr.configure(st) && pr.face_reload_count() == reloads_initial);
    const size_t bold_ink = count_dark(pr.render_page(pages[0], wboxes));
    TEST_CHECK(bold_ink > reg_ink * 120 / 100);

    st.weight_level = 2; st.contrast = 3; st.anti_aliasing = false; st.letter_spacing_px = 2; st.ruled_lines = 1;
    TEST_CHECK(pr.configure(st) && pr.face_reload_count() == reloads_initial);
    std::unordered_set<int> hl_lines = {1};
    const lv_image_dsc_t* light_img = pr.render_page(pages[0], wboxes, &hl_lines, 2, 8);
    TEST_CHECK(light_img != nullptr && !wboxes.empty());

    st.text_align = 2; TEST_CHECK(pr.configure(st)); pr.paginate(paras, pages);
    TEST_CHECK(!pages[0].lines.empty() && pages[0].lines[0].x_start > pr.effective_margin_x() + 50);
    st.text_align = 3; TEST_CHECK(pr.configure(st)); pr.paginate(paras, pages);
    TEST_CHECK(!pages[0].lines.empty() && pages[0].lines[0].x_start > pr.effective_margin_x() + 100);

    st.text_align = 1; st.dark_mode = true; st.anti_aliasing = true; st.ruled_lines = 2; st.page_frame = 1;
    TEST_CHECK(pr.configure(st) && pr.face_reload_count() == reloads_initial);
    const lv_image_dsc_t* dark_img = pr.render_page(pages[0], wboxes, &hl_lines, 1, 5);
    size_t dark_bg = 0, dark_ink = 0;
    for (size_t i = 0; i < dark_img->data_size; ++i) {
        if (dark_img->data[i] < 40) ++dark_bg;
        else if (dark_img->data[i] > 200) ++dark_ink;
    }
    TEST_CHECK(dark_bg > 100000 && dark_ink > 500);
}

static void test_multiscript_images_and_prerender() {
    avocado::PageRenderer pr;
    avocado::RenderStyle st;
    st.primary_font_path = "assets/fonts/NotoSerif-Regular.ttf";
    st.fallback_font_paths = {
        "assets/fonts/NotoSansBengali-Regular.ttf",
        "assets/fonts/NotoNaskhArabic-Regular.ttf",
        "simulator/sim_sdcard/fonts/UnifiedReader-AllInOne.ttf",
    };
    st.width = 600; st.height = 800; st.font_size = 28;
    TEST_CHECK(pr.configure(st));

    std::vector<avocado::Paragraph> mix = {
        {"আমি রুমে ঢুকেই দেখি সাজিদ বললো,- 'কি রে, 1971-এর কাজ?' Allah (الله)", false, false, false, ""},
    };
    std::vector<avocado::RenderedPage> pages;
    std::vector<avocado::WordBox> wbs;
    pr.paginate(mix, pages);
    TEST_CHECK(count_dark(pr.render_page(pages[0], wbs)) > 1000);

    // Header-only EPUB image probe during paginate() + bounded image cache
    const std::string hp_path = "simulator/sim_sdcard/books/English/01 - Harry Potter and the Sorcerer's Stone.epub";
    if (fs::exists(hp_path)) {
        avocado::BookDocument hp;
        TEST_CHECK(hp.open(hp_path));
        pr.set_image_loader([&](const std::string& href, std::vector<uint8_t>& out) {
            return hp.read_resource(href, out);
        });
        std::vector<avocado::Paragraph> ch_paras;
        TEST_CHECK(hp.load_chapter(0, ch_paras));
        bool found_img = false;
        for (const auto& p : ch_paras) if (!p.image_href.empty()) found_img = true;
        TEST_CHECK(found_img);
        pr.paginate(ch_paras, pages);
        TEST_CHECK(!pages.empty() && pr.image_cache_count() == 0);
        TEST_CHECK(count_dark(pr.render_page(pages[0], wbs)) > 5000);
        TEST_CHECK(pr.image_cache_count() >= 1 && pr.image_cache_count() <= 6);
        pr.clear_image_cache();
        TEST_CHECK(pr.image_cache_count() == 0);
    }

    // Centered chapter headings under Justify + pre-rendered buffer exact match + release_buffer()
    avocado::RenderStyle rs;
    rs.primary_font_path = "assets/fonts/NotoSans-Regular.ttf";
    rs.width = 600; rs.height = 400; rs.margin_x = 30; rs.margin_y = 20; rs.font_size = 24; rs.text_align = 1;
    TEST_CHECK(pr.configure(rs));
    avocado::Paragraph h{"Chapter One", true, false, false, ""};
    avocado::Paragraph b{"This is a justified body paragraph with enough words to wrap across multiple lines on the rendered page.", false, false, false, ""};
    avocado::Paragraph ep{"Centered Epigraph", false, false, false, ""}; ep.align_center = true;
    pr.paginate({h, b, ep}, pages);
    TEST_CHECK(!pages.empty() && pages[0].lines.size() >= 3);
    TEST_CHECK(pages[0].lines[0].is_heading && !pages[0].lines[0].justify);
    const int expected_cx = rs.margin_x + (rs.width - rs.margin_x * 2 - pages[0].lines[0].total_width) / 2;
    TEST_CHECK(std::abs(pages[0].lines[0].x_start - expected_cx) <= 2);
    TEST_CHECK(pages[0].lines.back().align_center && !pages[0].lines.back().justify);

    std::vector<avocado::WordBox> wb_direct, wb_cached;
    const lv_image_dsc_t* d_direct = pr.render_page(pages[0], wb_direct);
    std::vector<uint8_t> ref_pixels(d_direct->data, d_direct->data + d_direct->data_size);
    std::vector<uint8_t> buf;
    TEST_CHECK(pr.render_page_to_buffer(pages[0], buf, wb_cached));
    TEST_CHECK(buf == ref_pixels && wb_cached.size() == wb_direct.size());
    const lv_image_dsc_t* d_inst = pr.swap_prerendered_buffer(buf);
    TEST_CHECK(d_inst && d_inst->data_size == ref_pixels.size());
    TEST_CHECK(std::memcmp(d_inst->data, ref_pixels.data(), ref_pixels.size()) == 0);

    // Highlighted pre-rendered buffer matches direct render_page() byte-for-byte
    if (!pages[0].lines.empty()) {
        std::unordered_set<int> hl_lines = {0};
        std::vector<std::pair<int, int>> hl_ranges = {{0, 1}};
        std::vector<avocado::WordBox> wb_hl_direct, wb_hl_cached;
        const lv_image_dsc_t* d_hl = pr.render_page(pages[0], wb_hl_direct, &hl_lines, -1, -1, &hl_ranges);
        TEST_CHECK(d_hl != nullptr);
        std::vector<uint8_t> hl_ref(d_hl->data, d_hl->data + d_hl->data_size);
        std::vector<uint8_t> hl_buf;
        TEST_CHECK(pr.render_page_to_buffer(pages[0], hl_buf, wb_hl_cached, &hl_lines, &hl_ranges));
        TEST_CHECK(hl_buf == hl_ref && wb_hl_cached.size() == wb_hl_direct.size());
    }
    pr.release_buffer();
    TEST_CHECK(pr.render_page(pages[0], wb_direct) != nullptr);

    // Bangla OpenType preference
    if (fs::exists("assets/fonts/NotoSansBengali-Regular.ttf")) {
        avocado::RenderStyle bs;
        bs.width = 684; bs.height = 800; bs.font_size = 28;
        bs.primary_font_path = fs::exists("simulator/sim_sdcard/fonts/UnifiedReader-AllInOne.ttf")
                                   ? "simulator/sim_sdcard/fonts/UnifiedReader-AllInOne.ttf"
                                   : "assets/fonts/NotoSans-Regular.ttf";
        bs.fallback_font_paths = {"assets/fonts/NotoSansBengali-Regular.ttf"};
        TEST_CHECK(pr.configure(bs));
        std::vector<avocado::Paragraph> bn_paras = {{"কি পথের ক্ষমা — বাংলা পরীক্ষা", false, false, false, ""}};
        pr.paginate(bn_paras, pages);
        TEST_CHECK(!pages.empty() && count_dark(pr.render_page(pages[0], wbs)) > 200);
    }
}

static void test_glyph_cache_eviction_under_load() {
    avocado::PageRenderer pr;
    avocado::RenderStyle st;
    st.primary_font_path = "assets/fonts/NotoSans-Regular.ttf";
    st.width = 600; st.height = 800; st.font_size = 22;
    TEST_CHECK(pr.configure(st));

    // Render 250 distinct words across multiple sizes to exercise incremental FIFO eviction cleanly
    std::string big;
    for (int i = 0; i < 250; ++i) big += "word_" + std::to_string(i) + " ";
    for (int sz : {18, 22, 26, 30}) {
        st.font_size = sz;
        TEST_CHECK(pr.configure(st));
        std::vector<avocado::RenderedPage> pages;
        pr.paginate({{big, false, false, false, ""}}, pages);
        std::vector<avocado::WordBox> wbs;
        TEST_CHECK(!pages.empty() && pr.render_page(pages[0], wbs) != nullptr);
    }

    // Overlong unspaced tokens (em-dash / hyphen / URL / CJK) must wrap inside margin and preserve para_word_idx
    st.font_size = 24;
    st.width = 400;
    st.margin_x = 30;
    TEST_CHECK(pr.configure(st));
    const std::string long_tok = "firstword superlong-hyphenated-clause—followedbyanotherlongpart https://example.com/very/long/path/segment endword";
    std::vector<avocado::RenderedPage> wrap_pages;
    pr.paginate({{long_tok, false, false, false, ""}}, wrap_pages);
    TEST_CHECK(!wrap_pages.empty() && wrap_pages[0].lines.size() >= 3);
    std::vector<avocado::WordBox> wboxes;
    TEST_CHECK(pr.render_page(wrap_pages[0], wboxes) != nullptr);
    for (const auto& wb : wboxes) {
        TEST_CHECK(wb.x + wb.w <= st.width - pr.effective_margin_x() + 6);
        TEST_CHECK(wb.para_idx == 0 && wb.para_word_idx >= 0);
    }
    TEST_CHECK(wboxes.front().word == "firstword" && wboxes.front().para_word_idx == 0);
    TEST_CHECK(wboxes.back().word == "endword" && wboxes.back().para_word_idx == 3);

    // Non-empty image-only chapter without resolvable images emits fallback page instead of empty pages
    std::vector<avocado::Paragraph> img_only_paras = {
        {"", false, false, true, "images/missing1.png"},
        {"", false, false, true, "images/missing2.png"},
    };
    std::vector<avocado::RenderedPage> img_pages;
    pr.paginate(img_only_paras, img_pages);
    TEST_CHECK(!img_pages.empty() && !img_pages[0].lines.empty());
}

int main() {
    TEST_CASE("embolden_contrast_align_and_frames", test_embolden_contrast_align_and_frames);
    TEST_CASE("multiscript_images_and_prerender", test_multiscript_images_and_prerender);
    TEST_CASE("glyph_cache_eviction_under_load", test_glyph_cache_eviction_under_load);
    return avocado::test::finish("test_page_renderer");
}
