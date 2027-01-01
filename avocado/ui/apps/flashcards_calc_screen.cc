#include "avocado/ui/apps/apps_internal.h"

namespace avocado {

void AvocadoApp::open_flashcards_app(bool practice_all) {
    vocab_store_.load();
    flashcard_revealed_ = false;
    flashcard_def_page_ = 0;
    flashcard_def_total_pages_ = 1;
    flashcard_reviewed_session_ = 0;
    flashcard_queue_.clear();

    const auto today = hal_.get_time();
    const int64_t today_ser = ReadingStatsStore::date_to_serial(today.year, today.month, today.day);
    const auto& entries = vocab_store_.entries();
    for (size_t i = 0; i < entries.size(); ++i) {
        if (practice_all || entries[i].due_serial <= today_ser) {
            flashcard_queue_.push_back(i);
        }
    }
    // Sort: brand-new / most overdue first
    std::stable_sort(flashcard_queue_.begin(), flashcard_queue_.end(),
                     [&](size_t a, size_t b) {
                         return entries[a].due_serial < entries[b].due_serial;
                     });
    flashcard_total_session_ = static_cast<uint16_t>(flashcard_queue_.size());
    show_screen(ScreenId::Flashcards);
}

void AvocadoApp::flashcard_flip() {
    if (flashcard_queue_.empty()) return;
    flashcard_revealed_ = !flashcard_revealed_;
    flashcard_def_page_ = 0;
    flashcard_def_total_pages_ = 1;
    haptic(HapticEvent::Tap, HapticSource::Touch);
    if (screen_ == ScreenId::Flashcards) {
        if (flashcard_body_) {
            lv_obj_clean(flashcard_body_);
            render_flashcard_content(flashcard_body_);
        } else {
            lv_obj_clean(root_);
            render_flashcards_app();
        }
    }
}

void AvocadoApp::flashcard_rate(uint8_t quality) {
    if (flashcard_queue_.empty()) return;
    const auto& entries = vocab_store_.entries();
    const size_t idx = flashcard_queue_.front();
    flashcard_queue_.erase(flashcard_queue_.begin());
    if (idx < entries.size()) {
        const auto today = hal_.get_time();
        const int64_t today_ser = ReadingStatsStore::date_to_serial(today.year, today.month, today.day);
        const std::string word = entries[idx].word;
        if (vocab_store_.review_word(word, quality, today_ser, /*persist=*/false)) {
            if (!vocab_dirty_) vocab_dirty_ms_ = last_tick_ms_;
            vocab_dirty_ = true;
        }
        if (quality == 0) {
            // Re-queue "Again" cards at the back so they are retried in the same session
            flashcard_queue_.push_back(idx);
        } else {
            ++flashcard_reviewed_session_;
        }
    }
    flashcard_revealed_ = false;
    flashcard_def_page_ = 0;
    flashcard_def_total_pages_ = 1;
    haptic(quality == 0 ? HapticEvent::Tap : HapticEvent::Confirm, HapticSource::Touch);
    if (screen_ == ScreenId::Flashcards) {
        lv_obj_clean(root_);
        render_flashcards_app();
    }
}

void AvocadoApp::render_flashcards_app() {
    vocab_store_.load();
    const auto& entries = vocab_store_.entries();
    const size_t total = entries.size();

    char meta[32];
    if (total == 0) std::snprintf(meta, sizeof(meta), "0 cards");
    else if (flashcard_queue_.empty()) std::snprintf(meta, sizeof(meta), "Done");
    else std::snprintf(meta, sizeof(meta), "%zu due", flashcard_queue_.size());
    build_title_bar(root_, "Flashcards", meta);

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 44);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop + 6);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 22, 0);
    flashcard_body_ = body;
    lv_obj_add_event_cb(body, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (a->flashcard_body_ == static_cast<lv_obj_t*>(lv_event_get_target(e))) {
            a->flashcard_body_ = nullptr;
        }
    }, LV_EVENT_DELETE, this);
    render_flashcard_content(body);
}

void AvocadoApp::render_flashcard_content(lv_obj_t* body) {
    const auto today = hal_.get_time();
    const int64_t today_ser = ReadingStatsStore::date_to_serial(today.year, today.month, today.day);
    const auto& entries = vocab_store_.entries();
    const size_t total = entries.size();
    const size_t due_now = vocab_store_.due_count(today_ser);
    const size_t mastered = vocab_store_.mastered_count();

    // Case A: Empty vocabulary deck
    if (total == 0) {
        lv_obj_t* card = lv_obj_create(body);
        lv_obj_set_size(card, kContentW, 420);
        lv_obj_add_style(card, &st_card_, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(card, 32, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(card, 18, 0);
        if (font_icon_lg_) a_icon(card, icons::ICON_ZAP, font_icon_lg_, ac_ink());
        a_label(card, "No Flashcards Yet", f_lg(), ac_ink());
        lv_obj_t* hint = a_label(card,
                                 "Long-press any word while reading\nand tap + Vocab in the Dictionary\nto build your review deck.",
                                 f_sm(), ac_muted());
        lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);

        lv_obj_t* btn = lv_button_create(body);
        lv_obj_set_size(btn, kContentW, 68);
        lv_obj_add_style(btn, &st_btn_solid_, 0);
        lv_obj_set_style_radius(btn, 14, 0);
        lv_obj_set_style_pad_ver(btn, 0, 0);
        lv_obj_center(a_label(btn, "Open Dictionary", f_md(), ac_paper()));
        lv_obj_add_event_cb(btn, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_dictionary_app();
        }, LV_EVENT_CLICKED, this);
        return;
    }

    // Drop any stale indices (e.g. if a word was deleted externally)
    while (!flashcard_queue_.empty() && flashcard_queue_.front() >= total) {
        flashcard_queue_.erase(flashcard_queue_.begin());
    }

    // Case B: All caught up / session finished
    if (flashcard_queue_.empty()) {
        int64_t next_days = -1;
        for (const auto& e : entries) {
            int64_t diff = e.due_serial - today_ser;
            if (diff > 0 && (next_days < 0 || diff < next_days)) next_days = diff;
        }
        lv_obj_t* card = lv_obj_create(body);
        lv_obj_set_size(card, kContentW, 440);
        lv_obj_add_style(card, &st_card_, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(card, 32, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(card, 16, 0);
        if (font_icon_lg_) a_icon(card, icons::ICON_CIRCLE_CHECK, font_icon_lg_, ac_ink());
        a_label(card, "All Caught Up!", f_title(), ac_ink());

        char s1[96];
        std::snprintf(s1, sizeof(s1), "Reviewed this session: %u  ·  Mastered: %zu / %zu",
                      static_cast<unsigned>(flashcard_reviewed_session_), mastered, total);
        a_label(card, s1, f_sm(), ac_muted());

        char s2[64];
        if (next_days > 0) std::snprintf(s2, sizeof(s2), "Next review due in %lld day%s",
                                         static_cast<long long>(next_days), next_days == 1 ? "" : "s");
        else std::snprintf(s2, sizeof(s2), "Great work keeping your vocabulary sharp.");
        a_label(card, s2, f_xs(), ac_muted());

        lv_obj_t* btn = lv_button_create(body);
        lv_obj_set_size(btn, kContentW, 68);
        lv_obj_add_style(btn, &st_btn_solid_, 0);
        lv_obj_set_style_radius(btn, 14, 0);
        lv_obj_set_style_pad_ver(btn, 0, 0);
        lv_obj_center(a_label(btn, "Practice All Cards", f_md(), ac_paper()));
        lv_obj_add_event_cb(btn, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_flashcards_app(true);
        }, LV_EVENT_CLICKED, this);

        lv_obj_t* vbtn = lv_button_create(body);
        lv_obj_set_size(vbtn, kContentW, 60);
        lv_obj_add_style(vbtn, &st_row_, 0);
        lv_obj_set_style_border_width(vbtn, 2, 0);
        lv_obj_set_style_border_color(vbtn, ac_ink(), 0);
        lv_obj_set_style_radius(vbtn, 14, 0);
        lv_obj_set_style_pad_ver(vbtn, 0, 0);
        lv_obj_center(a_label(vbtn, "Browse Vocabulary List", f_sm(), ac_ink()));
        lv_obj_add_event_cb(vbtn, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_highlights_app(1);
        }, LV_EVENT_CLICKED, this);
        return;
    }

    // Case C: Active Flashcard Review
    const VocabEntry& entry = entries[flashcard_queue_.front()];
    const uint16_t sess_total = std::max<uint16_t>(1, flashcard_total_session_);
    const uint32_t pct = std::min<uint32_t>(100, (static_cast<uint32_t>(flashcard_reviewed_session_) * 100u) / sess_total);

    // 1. Progress Strip (62 px)
    lv_obj_t* pstrip = lv_obj_create(body);
    lv_obj_set_size(pstrip, kContentW, 62);
    lv_obj_add_style(pstrip, &st_flat_, 0);
    lv_obj_clear_flag(pstrip, LV_OBJ_FLAG_SCROLLABLE);

    char pleft[48];
    std::snprintf(pleft, sizeof(pleft), "Card %u of %u",
                  static_cast<unsigned>(std::min<uint16_t>(flashcard_reviewed_session_ + 1, sess_total)),
                  static_cast<unsigned>(sess_total));
    lv_obj_align(a_label(pstrip, pleft, f_sm(), ac_ink()), LV_ALIGN_TOP_LEFT, 0, 0);

    char pright[64];
    std::snprintf(pright, sizeof(pright), "Due: %zu  ·  Mastered: %zu", due_now, mastered);
    lv_obj_align(a_label(pstrip, pright, f_xs(), ac_muted()), LV_ALIGN_TOP_RIGHT, 0, 4);

    lv_obj_t* pbar = lv_bar_create(pstrip);
    lv_obj_set_size(pbar, kContentW, 12);
    lv_bar_set_range(pbar, 0, 100);
    lv_bar_set_value(pbar, static_cast<int32_t>(pct), LV_ANIM_OFF);
    lv_obj_align(pbar, LV_ALIGN_BOTTOM_MID, 0, -4);
    lv_obj_set_style_bg_color(pbar, lv_color_hex(0xDCDCDC), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(pbar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(pbar, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(pbar, lv_color_hex(0x888888), LV_PART_MAIN);
    lv_obj_set_style_border_opa(pbar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(pbar, ac_ink(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(pbar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(pbar, 6, LV_PART_MAIN);
    lv_obj_set_style_radius(pbar, 6, LV_PART_INDICATOR);

    // 2. Main Flashcard (680 px)
    lv_obj_t* card = lv_button_create(body);
    lv_obj_set_size(card, kContentW, 680);
    lv_obj_add_style(card, &st_card_, 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_style_border_color(card, ac_ink(), 0);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_pad_all(card, 24, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    // Status pill top-left
    const bool is_new = (entry.reps == 0);
    lv_obj_t* pill = lv_obj_create(card);
    lv_obj_set_size(pill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(pill, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_clear_flag(pill, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(pill, is_new ? ac_ink() : ac_paper(), 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pill, 2, 0);
    lv_obj_set_style_border_color(pill, ac_ink(), 0);
    lv_obj_set_style_radius(pill, 12, 0);
    lv_obj_set_style_pad_hor(pill, 12, 0);
    lv_obj_set_style_pad_ver(pill, 3, 0);
    char btxt[32];
    if (is_new) std::snprintf(btxt, sizeof(btxt), "NEW");
    else std::snprintf(btxt, sizeof(btxt), "REVIEW · %ud", static_cast<unsigned>(entry.interval_days));
    a_label(pill, btxt, f_xs(), is_new ? ac_paper() : ac_ink());

    if (!flashcard_revealed_) {
        // Front Face
        lv_obj_t* hw = make_ui_text(card, entry.word.c_str(), f_title(), ac_ink(),
                                    kContentW - 60, 2, LV_TEXT_ALIGN_CENTER);
        lv_obj_align(hw, LV_ALIGN_CENTER, 0, -16);
        lv_obj_clear_flag(hw, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t* tap_hint = a_label(card, "Tap card to reveal meaning", f_sm(), ac_muted());
        lv_obj_align(tap_hint, LV_ALIGN_BOTTOM_MID, 0, -12);
        lv_obj_clear_flag(tap_hint, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_add_event_cb(card, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->flashcard_flip();
        }, LV_EVENT_CLICKED, this);
    } else {
        // Back Face: Headword + Divider + Shaped Bangla/English Definition Canvas
        lv_obj_clear_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t* hw = make_ui_text(card, entry.word.c_str(), f_lg(), ac_ink(),
                                    kContentW - 60, 1, LV_TEXT_ALIGN_LEFT);
        lv_obj_align(hw, LV_ALIGN_TOP_LEFT, 0, 42);

        lv_obj_t* div = lv_obj_create(card);
        lv_obj_set_size(div, kContentW - 52, 2);
        lv_obj_align(div, LV_ALIGN_TOP_MID, 0, 90);
        lv_obj_set_style_bg_color(div, ac_rule(), 0);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(div, 0, 0);

        std::string def_txt = entry.definition;
        if (def_txt.empty() && ensure_dict_open()) {
            DictEntry de;
            if (dict_.lookup(entry.word, de)) def_txt = de.definition;
        }
        if (def_txt.empty()) def_txt = "No saved definition for this word.";

        lv_obj_t* cwrap = lv_obj_create(card);
        lv_obj_set_size(cwrap, kContentW - 52, 476);
        lv_obj_align(cwrap, LV_ALIGN_TOP_MID, 0, 108);
        lv_obj_add_style(cwrap, &st_flat_, 0);
        lv_obj_clear_flag(cwrap, LV_OBJ_FLAG_SCROLLABLE);
        flashcard_def_total_pages_ = 1;
        render_shaped_text_canvas(cwrap, def_txt, kContentW - 52, 472, 24,
                                  flashcard_def_page_, &flashcard_def_total_pages_);
        flashcard_def_page_ = std::clamp(flashcard_def_page_, 0, std::max(0, flashcard_def_total_pages_ - 1));
        if (flashcard_def_total_pages_ > 1) {
            lv_obj_t* df = lv_obj_create(card);
            lv_obj_set_size(df, kContentW - 52, 40);
            lv_obj_align(df, LV_ALIGN_BOTTOM_MID, 0, 4);
            lv_obj_add_style(df, &st_flat_, 0);
            lv_obj_clear_flag(df, LV_OBJ_FLAG_SCROLLABLE);
            auto mk_fp = [&](const char* lbl, int delta, lv_align_t al, bool en) {
                lv_obj_t* b = lv_button_create(df);
                lv_obj_set_size(b, 96, 36);
                lv_obj_align(b, al, 0, 0);
                lv_obj_add_style(b, en ? &st_btn_ : &st_row_, 0);
                lv_obj_set_style_border_color(b, en ? ac_ink() : ac_rule(), 0);
                lv_obj_set_style_pad_all(b, 0, 0);
                lv_obj_center(a_label(b, lbl, f_xs(), en ? ac_ink() : ac_muted()));
                if (en) {
                    lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
                    lv_obj_add_event_cb(b, [](lv_event_t* e) {
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        const int d = static_cast<int>(reinterpret_cast<intptr_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                        if (a->turn_list_page(a->flashcard_def_page_, a->flashcard_def_total_pages_, d) &&
                            a->flashcard_body_) {
                            lv_obj_clean(a->flashcard_body_);
                            a->render_flashcard_content(a->flashcard_body_);
                        }
                    }, LV_EVENT_CLICKED, this);
                } else {
                    lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
                }
            };
            mk_fp("< Prev", -1, LV_ALIGN_LEFT_MID, flashcard_def_page_ > 0);
            char fpb[24];
            std::snprintf(fpb, sizeof(fpb), "%d / %d", flashcard_def_page_ + 1, flashcard_def_total_pages_);
            lv_obj_align(a_label(df, fpb, f_xs(), ac_muted()), LV_ALIGN_CENTER, 0, 0);
            mk_fp("Next >", +1, LV_ALIGN_RIGHT_MID, flashcard_def_page_ + 1 < flashcard_def_total_pages_);
        }
    }

    // 3. Bottom Action Bar
    if (!flashcard_revealed_) {
        lv_obj_t* show_btn = lv_button_create(body);
        lv_obj_set_size(show_btn, kContentW, 74);
        lv_obj_add_style(show_btn, &st_btn_solid_, 0);
        lv_obj_set_style_radius(show_btn, 14, 0);
        lv_obj_set_style_pad_ver(show_btn, 0, 0);
        lv_obj_set_ext_click_area(show_btn, 8);
        lv_obj_center(a_label(show_btn, "Show Answer", f_md(), ac_paper()));
        lv_obj_add_event_cb(show_btn, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->flashcard_flip();
        }, LV_EVENT_CLICKED, this);
    } else {
        lv_obj_t* row = lv_obj_create(body);
        lv_obj_set_size(row, kContentW, 88);
        lv_obj_add_style(row, &st_flat_, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        const int bw = (kContentW - 24) / 3;
        const uint16_t iv_good = VocabularyStore::preview_next_interval(entry, 1);
        const uint16_t iv_easy = VocabularyStore::preview_next_interval(entry, 2);
        char sub_good[24], sub_easy[24];
        std::snprintf(sub_good, sizeof(sub_good), "%ud", static_cast<unsigned>(iv_good));
        std::snprintf(sub_easy, sizeof(sub_easy), "%ud", static_cast<unsigned>(iv_easy));

        auto add_rate_btn = [&](const char* title, const char* sub, uint8_t q, bool solid) {
            lv_obj_t* b = lv_button_create(row);
            lv_obj_set_size(b, bw, 84);
            lv_obj_add_style(b, solid ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_border_color(b, ac_ink(), 0);
            lv_obj_set_style_radius(b, 14, 0);
            lv_obj_set_style_pad_ver(b, 0, 0);
            lv_obj_set_ext_click_area(b, 8);
            lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(b, 2, 0);
            lv_color_t fg = solid ? ac_paper() : ac_ink();
            lv_color_t sfg = solid ? lv_color_hex(0xDCDCDC) : ac_muted();
            a_label(b, title, f_md(), fg);
            a_label(b, sub, f_xs(), sfg);
            lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(q)));
            lv_obj_add_event_cb(b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                uint8_t rq = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->flashcard_rate(rq);
            }, LV_EVENT_CLICKED, this);
        };

        add_rate_btn("Again", "Now", 0, false);
        add_rate_btn("Good", sub_good, 1, true);
        add_rate_btn("Easy", sub_easy, 2, false);
    }
}

namespace {

void on_plugin_install_click(lv_event_t* e) {
    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
    const size_t ri = reinterpret_cast<size_t>(
        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
    a->plugin_store_action(0, ri);
}

void on_plugin_open_click(lv_event_t* e) {
    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
    const size_t ii = reinterpret_cast<size_t>(
        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
    a->plugin_store_action(1, ii);
}

void on_plugin_delete_click(lv_event_t* e) {
    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
    const size_t ii = reinterpret_cast<size_t>(
        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
    a->plugin_store_action(2, ii);
}

}  // namespace

// ============================================================================
// SD-CARD PLUGIN HOST & GITHUB PLUGIN INSTALLER
// ============================================================================
void AvocadoApp::plugin_store_action(int act, size_t idx) {
    if (act == 0 && idx < remote_plugins_.size()) {
        start_plugin_install_async(remote_plugins_[idx]);
    } else if (act == 1 && idx < installed_plugins_.size()) {
        open_plugin_app(installed_plugins_[idx].id);
    } else if (act == 2 && idx < installed_plugins_.size()) {
        std::string removed;
        if (uninstall_plugin(installed_plugins_[idx].id, &removed)) {
            plugin_status_ = "Removed " + removed;
        }
        show_screen(ScreenId::Calculator, -1, false);
    }
}

bool AvocadoApp::uninstall_plugin(const std::string& id, std::string* removed_name) {
    std::string label = id;
    for (const auto& ip : installed_plugins_) {
        if (ip.id == id) {
            label = ip.name;
            break;
        }
    }
    if (active_plugin_id_ == id) {
        active_plugin_id_.clear();
        hal_.close_plugin();
    }
    const bool ok = PluginManager::remove_plugin(paths_.apps_dir(), id);
    if (ok && id == "prayer") home_prayer_cache_.valid = false;
    ensure_installed_plugins(true);
    if (ok && removed_name) *removed_name = label;
    return ok;
}

void AvocadoApp::render_plugin_host() {
    if (!active_plugin_id_.empty()) {
        render_active_plugin();
    } else {
        render_plugin_store();
    }
}

void AvocadoApp::render_active_plugin() {
    const PluginInfo* found = nullptr;
    for (const auto& p : installed_plugins_) {
        if (p.id == active_plugin_id_) {
            found = &p;
            break;
        }
    }
    if (!found) {
        active_plugin_id_.clear();
        render_plugin_store();
        return;
    }
    build_title_bar(root_, found->name.c_str(), ("v" + found->version).c_str());
    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 16);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);

    std::string err;
    hal_.set_plugin_fonts(f_xs(), f_sm(), f_md(), f_lg(), font_icon_sm_, f_title(),
                          font_icon_lg_ ? font_icon_lg_ : font_icon_back_, cfg_.clock_24h);
    hal_.set_plugin_prompt_handler([this](Hal::PluginTextPrompt p) {
        KeyboardConfig kc;
        kc.title = std::move(p.title);
        kc.placeholder = std::move(p.placeholder);
        kc.initial_text = std::move(p.initial);
        kc.submit_label = "Save";
        kc.max_length = static_cast<uint16_t>(std::clamp(p.max_len, 8, 128));
        kc.on_submit = std::move(p.on_submit);
        open_keyboard(kc);
    });
    if (!hal_.launch_plugin(found->elf_path, body, kContentW, kDisplayHeight - kBodyTop - 16, &err)) {
        const std::string plugin_name = found->name;
        active_plugin_id_.clear();
        if (err == "Plugin entry returned error") {
            err = "Plugin requires a newer Avocado OS version. Please update the OS or plugin.";
        }
        lv_obj_t* card = lv_obj_create(body);
        lv_obj_set_size(card, kContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(card, &st_card_, 0);
        lv_obj_set_style_pad_all(card, 20, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(card, 12, 0);
        a_label(card, plugin_name.c_str(), f_md(), ac_ink());
        lv_obj_t* msg = a_label(card, err.empty() ? "Failed to launch plugin." : err.c_str(), f_sm(), ac_muted());
        lv_label_set_long_mode(msg, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(msg, kContentW - 44);
        lv_obj_t* back_b = lv_button_create(card);
        lv_obj_set_size(back_b, kContentW - 40, 48);
        lv_obj_add_style(back_b, &st_btn_solid_, 0);
        lv_obj_set_style_pad_all(back_b, 0, 0);
        lv_obj_center(a_label(back_b, "Back to Store", f_sm(), ac_paper()));
        lv_obj_add_event_cb(back_b, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_plugin_store();
        }, LV_EVENT_CLICKED, this);
    }
}

void AvocadoApp::render_plugin_store() {

    // Plugin Store / Manager (merged app-card grid: catalog + installed SD plugins)
    build_title_bar(root_, "Plugin Store", (std::to_string(installed_plugins_.size()) + " installed").c_str());

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 16);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 12, 0);

    const bool job_busy = plugin_job_.active.load(std::memory_order_relaxed);
    lv_obj_t* fetch_b = lv_button_create(body);
    lv_obj_set_size(fetch_b, kContentW, 54);
    lv_obj_add_style(fetch_b, &st_btn_solid_, 0);
    lv_obj_set_style_pad_ver(fetch_b, 0, 0);
    const char* fetch_lbl = job_busy ? "Working…"
                                     : (is_power_saver() ? "Switch to Full Mode & Fetch" : "Fetch Plugins from GitHub");
    lv_obj_center(a_label(fetch_b, fetch_lbl, f_sm(), ac_paper()));
    if (!job_busy) {
        lv_obj_add_event_cb(fetch_b, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->start_plugin_catalog_fetch_async();
        }, LV_EVENT_CLICKED, this);
    } else {
        lv_obj_clear_flag(fetch_b, LV_OBJ_FLAG_CLICKABLE);
    }

    if (!plugin_status_.empty()) {
        lv_obj_t* st = a_label(body, plugin_status_.c_str(), f_xs(), ac_ink());
        lv_label_set_long_mode(st, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(st, kContentW);
    }

    struct StoreItem {
        std::string id;
        std::string name;
        std::string version;
        std::string installed_version;
        std::string description;
        std::string icon;
        bool installed = false;
        bool has_update = false;
        int remote_idx = -1;
        int installed_idx = -1;
    };
    std::vector<StoreItem> store_items;
    std::vector<bool> used_installed(installed_plugins_.size(), false);
    for (size_t ri = 0; ri < remote_plugins_.size(); ++ri) {
        const auto& rp = remote_plugins_[ri];
        StoreItem item;
        item.id = rp.id;
        item.name = rp.name;
        item.version = rp.version;
        item.description = rp.description;
        item.icon = rp.icon;
        item.remote_idx = static_cast<int>(ri);
        for (size_t ii = 0; ii < installed_plugins_.size(); ++ii) {
            if (installed_plugins_[ii].id == rp.id) {
                used_installed[ii] = true;
                item.installed = true;
                item.installed_idx = static_cast<int>(ii);
                item.installed_version = installed_plugins_[ii].version;
                if (item.icon.empty()) item.icon = installed_plugins_[ii].icon;
                if (item.description.empty()) item.description = installed_plugins_[ii].description;
                item.has_update = !rp.version.empty() &&
                                  PluginManager::compare_semver(rp.version, installed_plugins_[ii].version) > 0;
                break;
            }
        }
        store_items.push_back(std::move(item));
    }
    for (size_t ii = 0; ii < installed_plugins_.size(); ++ii) {
        if (used_installed[ii]) continue;
        const auto& ip = installed_plugins_[ii];
        StoreItem item;
        item.id = ip.id;
        item.name = ip.name;
        item.version = ip.version;
        item.installed_version = ip.version;
        item.description = ip.description;
        item.icon = ip.icon;
        item.installed = true;
        item.installed_idx = static_cast<int>(ii);
        store_items.push_back(std::move(item));
    }

    if (store_items.empty()) {
        lv_obj_t* empty = lv_obj_create(body);
        lv_obj_set_size(empty, kContentW, 180);
        lv_obj_add_style(empty, &st_card_, 0);
        lv_obj_clear_flag(empty, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(empty, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(empty, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(empty, 10, 0);
        if (font_icon_md_) a_icon(empty, icons::ICON_DOWNLOAD, font_icon_md_, ac_ink());
        a_label(empty, "No plugins installed yet", f_md(), ac_ink());
        a_label(empty, "Tap Fetch Plugins from GitHub above to browse apps.", f_xs(), ac_muted());
        return;
    }

    const int total_items = static_cast<int>(store_items.size());
    constexpr int kPerPage = 6;  // 2x3 app card grid
    plugins_total_pages_ = std::max(1, (total_items + kPerPage - 1) / kPerPage);
    plugins_page_ = std::clamp(plugins_page_, 0, plugins_total_pages_ - 1);
    const int start_idx = plugins_page_ * kPerPage;
    const int end_idx = std::min(total_items, start_idx + kPerPage);

    constexpr int kGap = 14;
    const int card_w = (kContentW - kGap) / 2;
    const int card_h = 248;
    lv_obj_t* grid = lv_obj_create(body);
    lv_obj_set_size(grid, kContentW, LV_SIZE_CONTENT);
    lv_obj_add_style(grid, &st_flat_, 0);
    lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, kGap, 0);
    lv_obj_set_style_pad_row(grid, kGap, 0);

    for (int idx = start_idx; idx < end_idx; ++idx) {
        const auto& item = store_items[static_cast<size_t>(idx)];
        lv_obj_t* card = lv_obj_create(grid);
        lv_obj_set_size(card, card_w, card_h);
        lv_obj_add_style(card, &st_card_, 0);
        lv_obj_set_style_border_width(card, 2, 0);
        lv_obj_set_style_border_color(card, ac_ink(), 0);
        lv_obj_set_style_radius(card, 14, 0);
        lv_obj_set_style_pad_all(card, 14, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

        const int inner_w = card_w - 28;
        lv_obj_t* top = lv_obj_create(card);
        lv_obj_set_size(top, inner_w, 56);
        lv_obj_add_style(top, &st_flat_, 0);
        lv_obj_clear_flag(top, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(top, 12, 0);

        lv_obj_t* badge = lv_obj_create(top);
        lv_obj_set_size(badge, 50, 50);
        lv_obj_add_style(badge, &st_row_, 0);
        lv_obj_set_style_bg_color(badge, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_border_color(badge, ac_ink(), 0);
        lv_obj_set_style_border_width(badge, 2, 0);
        lv_obj_set_style_radius(badge, 12, 0);
        lv_obj_set_style_pad_all(badge, 0, 0);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
        if (font_icon_md_) {
            lv_obj_center(a_icon(badge, plugin_icon_glyph(item.id, item.icon), font_icon_md_, ac_ink()));
        }

        lv_obj_t* hdr = lv_obj_create(top);
        lv_obj_set_size(hdr, inner_w - 64, 52);
        lv_obj_add_style(hdr, &st_flat_, 0);
        lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_row(hdr, 2, 0);

        lv_obj_t* nl = a_label(hdr, item.name.c_str(), f_sm(), ac_ink());
        lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
        lv_obj_set_width(nl, inner_w - 66);

        std::string ver_txt;
        if (item.installed && item.has_update) {
            ver_txt = "v" + item.installed_version + " -> v" + item.version;
        } else if (item.installed) {
            ver_txt = "v" + item.installed_version + " · Installed";
        } else {
            ver_txt = "v" + item.version;
        }
        lv_obj_t* vl = a_label(hdr, ver_txt.c_str(), f_xs(), ac_muted());
        lv_label_set_long_mode(vl, LV_LABEL_LONG_DOT);
        lv_obj_set_width(vl, inner_w - 66);

        const std::string desc_txt = item.description.empty() ? "MicroSD RISC-V plugin app" : item.description;
        lv_obj_t* dl = a_label(card, desc_txt.c_str(), f_xs(), ac_muted());
        lv_label_set_long_mode(dl, LV_LABEL_LONG_WRAP);
        lv_obj_set_size(dl, inner_w, 72);

        lv_obj_t* acts = lv_obj_create(card);
        lv_obj_set_size(acts, inner_w, 48);
        lv_obj_add_style(acts, &st_flat_, 0);
        lv_obj_clear_flag(acts, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(acts, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(acts, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(acts, 8, 0);

        auto add_action_btn = [&](const char* lbl, int bw, bool solid, bool enabled) -> lv_obj_t* {
            lv_obj_t* b = lv_button_create(acts);
            lv_obj_set_size(b, bw, 44);
            lv_obj_add_style(b, solid ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_color(b, ac_ink(), 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_radius(b, 10, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_center(a_label(b, lbl, f_xs(), solid ? ac_paper() : ac_ink()));
            if (!enabled) lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
            return b;
        };

        auto bind_btn = [&](const char* lbl, int bw, bool solid, int idx_val, lv_event_cb_t cb) {
            lv_obj_t* b = add_action_btn(lbl, bw, solid, !job_busy);
            lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(idx_val)));
            if (!job_busy) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
        };

        if (!item.installed && item.remote_idx >= 0) {
            bind_btn("Install", inner_w, true, item.remote_idx, on_plugin_install_click);
        } else if (item.installed && item.has_update && item.remote_idx >= 0) {
            bind_btn("Open", 90, false, item.installed_idx, on_plugin_open_click);
            bind_btn("Update", 98, true, item.remote_idx, on_plugin_install_click);
            bind_btn("Delete", inner_w - 90 - 98 - 16, false, item.installed_idx, on_plugin_delete_click);
        } else if (item.installed && item.installed_idx >= 0) {
            const int half_w = (inner_w - 8) / 2;
            bind_btn("Open", half_w, true, item.installed_idx, on_plugin_open_click);
            bind_btn("Delete", inner_w - half_w - 8, false, item.installed_idx, on_plugin_delete_click);
        }
    }
    if (plugins_total_pages_ > 1) {
        lv_obj_t* nav = lv_obj_create(body);
        lv_obj_set_size(nav, kContentW, 52);
        lv_obj_add_style(nav, &st_flat_, 0);
        lv_obj_clear_flag(nav, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t* prev = lv_button_create(nav);
        lv_obj_set_size(prev, 120, 44);
        lv_obj_align(prev, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_add_style(prev, &st_btn_, 0);
        lv_obj_center(a_label(prev, "< Prev", f_xs(), ac_ink()));
        lv_obj_add_event_cb(prev, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (a->turn_list_page(a->plugins_page_, a->plugins_total_pages_, -1)) a->show_screen(ScreenId::Calculator, -1, false);
        }, LV_EVENT_CLICKED, this);
        std::string pg = std::to_string(plugins_page_ + 1) + " / " + std::to_string(plugins_total_pages_);
        lv_obj_align(a_label(nav, pg.c_str(), f_xs(), ac_muted()), LV_ALIGN_CENTER, 0, 0);
        lv_obj_t* next = lv_button_create(nav);
        lv_obj_set_size(next, 120, 44);
        lv_obj_align(next, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_style(next, &st_btn_, 0);
        lv_obj_center(a_label(next, "Next >", f_xs(), ac_ink()));
        lv_obj_add_event_cb(next, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (a->turn_list_page(a->plugins_page_, a->plugins_total_pages_, +1)) a->show_screen(ScreenId::Calculator, -1, false);
        }, LV_EVENT_CLICKED, this);
    }
}

}  // namespace avocado
