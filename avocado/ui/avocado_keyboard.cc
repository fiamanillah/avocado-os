#include "avocado/ui/avocado_keyboard.h"

#include "avocado/hal/avocado_hal.h"
#include "avocado/ui/theme/avocado_icons.h"

namespace avocado {

namespace {

inline constexpr int kStatusBarH = 62;

inline lv_color_t kb_paper() { return lv_color_hex(0xFFFFFF); }
inline lv_color_t kb_card() { return lv_color_hex(0xFFFFFF); }
inline lv_color_t kb_rule() { return lv_color_hex(0x888888); }
inline lv_color_t kb_muted() { return lv_color_hex(0x555555); }
inline lv_color_t kb_ink() { return lv_color_hex(0x000000); }

}  // namespace

void AvocadoKeyboard::close() {
    if (!backdrop_) return;
    lv_obj_delete(backdrop_);
    backdrop_ = nullptr;
    textarea_ = nullptr;
    btnm_ = nullptr;
    eye_icon_ = nullptr;
    cfg_.on_submit = nullptr;
    cfg_.on_cancel = nullptr;
}

void AvocadoKeyboard::open(const KeyboardConfig& cfg, const KeyboardFonts& fonts) {
    close();
    cfg_ = cfg;
    if (cfg_.submit_label.empty()) cfg_.submit_label = "Done";
    fonts_ = fonts;
    text_ = cfg_.initial_text;
    if (text_.size() > cfg_.max_length) {
        size_t cut = cfg_.max_length;
        while (cut > 0 && (static_cast<unsigned char>(text_[cut]) & 0xC0) == 0x80) --cut;
        text_.resize(cut);
    }
    layer_ = KbLayer::Lower;
    show_password_ = false;

#if LV_FONT_MONTSERRAT_20
    const lv_font_t* fsm = fonts_.ui_sm ? fonts_.ui_sm : &lv_font_montserrat_20;
#else
    const lv_font_t* fsm = fonts_.ui_sm ? fonts_.ui_sm : lv_font_get_default();
#endif
#if LV_FONT_MONTSERRAT_24
    const lv_font_t* fmd = fonts_.ui_md ? fonts_.ui_md : &lv_font_montserrat_24;
#elif LV_FONT_MONTSERRAT_28
    const lv_font_t* fmd = fonts_.ui_md ? fonts_.ui_md : lv_font_get_default();
#else
    const lv_font_t* fmd = fonts_.ui_md ? fonts_.ui_md : lv_font_get_default();
#endif

    backdrop_ = lv_obj_create(lv_layer_top());
    lv_obj_set_size(backdrop_, LV_PCT(100), kDisplayHeight - kStatusBarH);
    lv_obj_align(backdrop_, LV_ALIGN_TOP_MID, 0, kStatusBarH);
    lv_obj_clear_flag(backdrop_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(backdrop_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(backdrop_, 0, 0);
    lv_obj_set_style_pad_all(backdrop_, 0, 0);
    lv_obj_set_style_radius(backdrop_, 0, 0);
    lv_obj_add_event_cb(backdrop_, [](lv_event_t* e) {
        auto* kb = static_cast<AvocadoKeyboard*>(lv_event_get_user_data(e));
        kb->backdrop_ = nullptr;
        kb->textarea_ = nullptr;
        kb->btnm_ = nullptr;
        kb->eye_icon_ = nullptr;
    }, LV_EVENT_DELETE, this);
    lv_obj_add_event_cb(backdrop_, [](lv_event_t* e) {
        if (lv_event_get_target(e) == lv_event_get_current_target(e)) {
            static_cast<AvocadoKeyboard*>(lv_event_get_user_data(e))->cancel();
        }
    }, LV_EVENT_CLICKED, this);

    // Full-width flat-edged docked bottom panel (matches Reader Command Hub popup)
    lv_obj_t* panel = lv_obj_create(backdrop_);
    lv_obj_set_size(panel, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_align(panel, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(panel, kb_paper(), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(panel, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_border_color(panel, kb_ink(), 0);
    lv_obj_set_style_radius(panel, 0, 0);
    lv_obj_set_style_shadow_width(panel, 0, 0);
    lv_obj_set_style_pad_hor(panel, 16, 0);
    lv_obj_set_style_pad_top(panel, 14, 0);
    lv_obj_set_style_pad_bottom(panel, 18, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 10, 0);

    // Header row: Prompt title + borderless Close (x)
    lv_obj_t* hdr = lv_obj_create(panel);
    lv_obj_set_size(hdr, LV_PCT(100), 50);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(hdr, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(hdr, 0, 0);
    lv_obj_set_style_pad_all(hdr, 0, 0);

    lv_obj_t* t = lv_label_create(hdr);
    lv_label_set_text(t, cfg_.title.empty() ? "Input" : cfg_.title.c_str());
    lv_obj_set_style_text_font(t, fmd, 0);
    lv_obj_set_style_text_color(t, kb_ink(), 0);
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 4, 0);

    lv_obj_t* xbtn = lv_button_create(hdr);
    lv_obj_set_size(xbtn, 48, 46);
    lv_obj_align(xbtn, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_bg_opa(xbtn, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(xbtn, 0, 0);
    lv_obj_set_style_shadow_width(xbtn, 0, 0);
    lv_obj_set_style_radius(xbtn, 8, 0);
    lv_obj_set_style_pad_all(xbtn, 0, 0);
    lv_obj_set_ext_click_area(xbtn, 14);
    lv_obj_clear_flag(xbtn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_t* xl = lv_label_create(xbtn);
    lv_label_set_text(xl, fonts_.icon_sm ? icons::ICON_CLOSE : "X");
    lv_obj_set_style_text_font(xl, fonts_.icon_sm ? fonts_.icon_sm : fsm, 0);
    lv_obj_set_style_text_color(xl, kb_ink(), 0);
    lv_obj_center(xl);
    lv_obj_add_event_cb(xbtn, [](lv_event_t* e) {
        static_cast<AvocadoKeyboard*>(lv_event_get_user_data(e))->cancel();
    }, LV_EVENT_CLICKED, this);

    // Input bar: single-line textarea + optional Eye toggle + Clear button
    lv_obj_t* in_row = lv_obj_create(panel);
    lv_obj_set_size(in_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_clear_flag(in_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(in_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(in_row, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_style_bg_opa(in_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(in_row, 0, 0);
    lv_obj_set_style_pad_hor(in_row, 0, 0);
    lv_obj_set_style_pad_ver(in_row, 4, 0);
    lv_obj_set_flex_flow(in_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(in_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(in_row, 8, 0);

    textarea_ = lv_textarea_create(in_row);
    lv_textarea_set_one_line(textarea_, true);
    lv_obj_set_size(textarea_, 0, 56);
    lv_obj_set_flex_grow(textarea_, 1);
    lv_textarea_set_max_length(textarea_, cfg_.max_length);
    lv_textarea_set_password_mode(textarea_, cfg_.password_mode);
    lv_textarea_set_password_show_time(textarea_, 0);
    if (!cfg_.placeholder.empty()) lv_textarea_set_placeholder_text(textarea_, cfg_.placeholder.c_str());
    lv_textarea_set_text(textarea_, text_.c_str());
    lv_obj_set_style_bg_color(textarea_, kb_paper(), 0);
    lv_obj_set_style_bg_opa(textarea_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(textarea_, kb_ink(), 0);
    lv_obj_set_style_border_width(textarea_, 2, 0);
    lv_obj_set_style_radius(textarea_, 10, 0);
    lv_obj_set_style_text_font(textarea_, fmd, 0);
    lv_obj_set_style_text_color(textarea_, kb_ink(), 0);
    lv_obj_set_style_text_color(textarea_, kb_muted(), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_pad_hor(textarea_, 14, 0);
    lv_obj_set_style_pad_ver(textarea_, 10, 0);
    lv_obj_set_style_shadow_width(textarea_, 0, 0);

    if (cfg_.password_mode) {
        lv_obj_t* eb = lv_button_create(in_row);
        lv_obj_set_size(eb, 48, 56);
        lv_obj_set_style_bg_color(eb, kb_paper(), 0);
        lv_obj_set_style_bg_opa(eb, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(eb, kb_rule(), 0);
        lv_obj_set_style_border_width(eb, 1, 0);
        lv_obj_set_style_radius(eb, 10, 0);
        lv_obj_set_style_shadow_width(eb, 0, 0);
        lv_obj_set_style_pad_all(eb, 0, 0);
        lv_obj_set_ext_click_area(eb, 8);
        lv_obj_clear_flag(eb, LV_OBJ_FLAG_GESTURE_BUBBLE);
        eye_icon_ = lv_label_create(eb);
        lv_label_set_text(eye_icon_, fonts_.icon_sm ? icons::ICON_EYE : "Show");
        lv_obj_set_style_text_font(eye_icon_, fonts_.icon_sm ? fonts_.icon_sm : fsm, 0);
        lv_obj_set_style_text_color(eye_icon_, kb_ink(), 0);
        lv_obj_center(eye_icon_);
        lv_obj_add_event_cb(eb, [](lv_event_t* e) {
            auto* kb = static_cast<AvocadoKeyboard*>(lv_event_get_user_data(e));
            kb->show_password_ = !kb->show_password_;
            if (kb->textarea_) lv_textarea_set_password_mode(kb->textarea_, !kb->show_password_);
            if (kb->eye_icon_ && kb->fonts_.icon_sm) {
                lv_label_set_text(kb->eye_icon_, kb->show_password_ ? icons::ICON_EYE_OFF : icons::ICON_EYE);
            }
        }, LV_EVENT_CLICKED, this);
    }

    lv_obj_t* clr = lv_button_create(in_row);
    lv_obj_set_size(clr, 48, 56);
    lv_obj_set_style_bg_color(clr, kb_paper(), 0);
    lv_obj_set_style_bg_opa(clr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(clr, kb_ink(), 0);
    lv_obj_set_style_border_width(clr, 2, 0);
    lv_obj_set_style_radius(clr, 10, 0);
    lv_obj_set_style_shadow_width(clr, 0, 0);
    lv_obj_set_style_pad_all(clr, 0, 0);
    lv_obj_set_ext_click_area(clr, 8);
    lv_obj_clear_flag(clr, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_t* cl = lv_label_create(clr);
    lv_label_set_text(cl, fonts_.icon_sm ? icons::ICON_CLEAR_CIRCLE : "C");
    lv_obj_set_style_text_font(cl, fonts_.icon_sm ? fonts_.icon_sm : fsm, 0);
    lv_obj_set_style_text_color(cl, kb_ink(), 0);
    lv_obj_center(cl);
    lv_obj_add_event_cb(clr, [](lv_event_t* e) {
        auto* kb = static_cast<AvocadoKeyboard*>(lv_event_get_user_data(e));
        kb->text_.clear();
        kb->sync_textarea();
    }, LV_EVENT_CLICKED, this);

    // Single lv_buttonmatrix for the entire keyboard (1 LVGL object, 5 crisp rows incl. 1-0 number row)
    btnm_ = lv_buttonmatrix_create(panel);
    lv_obj_set_size(btnm_, LV_PCT(100), 354);
    lv_obj_clear_flag(btnm_, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_opa(btnm_, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(btnm_, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(btnm_, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(btnm_, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_column(btnm_, 4, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(btnm_, 0, LV_PART_MAIN);

    lv_obj_set_style_bg_color(btnm_, kb_paper(), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(btnm_, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_border_color(btnm_, kb_ink(), LV_PART_ITEMS);
    lv_obj_set_style_border_width(btnm_, 2, LV_PART_ITEMS);
    lv_obj_set_style_radius(btnm_, 9, LV_PART_ITEMS);
    lv_obj_set_style_text_font(btnm_, fmd, LV_PART_ITEMS);
    lv_obj_set_style_text_color(btnm_, kb_ink(), LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(btnm_, 0, LV_PART_ITEMS);

    // Only checked keys (Shift / Caps / Submit) invert; zero finger-down pressed redraws on E-Ink!
    lv_obj_set_style_bg_color(btnm_, kb_ink(), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_border_color(btnm_, kb_ink(), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(btnm_, kb_paper(), LV_PART_ITEMS | LV_STATE_CHECKED);

    // Render Shift / Caps / Backspace buttons using Lucide icon font cleanly inside the single buttonmatrix
    if (fonts_.icon_sm) {
        lv_obj_add_flag(btnm_, LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS);
        lv_obj_add_event_cb(btnm_, [](lv_event_t* e) {
            auto* kb = static_cast<AvocadoKeyboard*>(lv_event_get_user_data(e));
            if (!kb->fonts_.icon_sm) return;
            auto* task = static_cast<lv_draw_task_t*>(lv_event_get_param(e));
            if (!task) return;
            lv_draw_label_dsc_t* ldsc = lv_draw_task_get_label_dsc(task);
            if (!ldsc || !ldsc->text) return;
            if (std::strcmp(ldsc->text, icons::ICON_SHIFT) == 0 ||
                std::strcmp(ldsc->text, icons::ICON_CAPS) == 0 ||
                std::strcmp(ldsc->text, icons::ICON_BACKSPACE) == 0) {
                ldsc->font = kb->fonts_.icon_sm;
            }
        }, LV_EVENT_DRAW_TASK_ADDED, this);
    }

    lv_obj_add_event_cb(btnm_, [](lv_event_t* e) {
        auto* kb = static_cast<AvocadoKeyboard*>(lv_event_get_user_data(e));
        auto* bm = static_cast<lv_obj_t*>(lv_event_get_target(e));
        uint32_t id = lv_buttonmatrix_get_selected_button(bm);
        if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
        const char* txt = lv_buttonmatrix_get_button_text(bm, id);
        KbKeyResult res = apply_keyboard_key(kb->text_, kb->layer_, txt,
                                             kb->cfg_.submit_label.c_str(), kb->cfg_.max_length);
        if (res == KbKeyResult::Submit) {
            kb->submit();
            return;
        }
        if (res == KbKeyResult::TextChanged || res == KbKeyResult::LayerChanged) {
            kb->sync_textarea();
        }
        if (res == KbKeyResult::LayerChanged) {
            kb->rebuild_matrix();
        }
    }, LV_EVENT_VALUE_CHANGED, this);

    rebuild_matrix();
}

void AvocadoKeyboard::rebuild_matrix() {
    if (!btnm_) return;

    const bool has_ic = (fonts_.icon_sm != nullptr);
    const char* shift_txt = has_ic ? icons::ICON_SHIFT : "Shift";
    bool shift_checked = false;
    if (layer_ == KbLayer::ShiftOnce) {
        shift_txt = has_ic ? icons::ICON_SHIFT : "SHIFT";
        shift_checked = true;
    } else if (layer_ == KbLayer::CapsLock) {
        shift_txt = has_ic ? icons::ICON_CAPS : "CAPS";
        shift_checked = true;
    }
    const char* del_txt = has_ic ? icons::ICON_BACKSPACE : "Del";

    size_t m = 0;
    size_t c = 0;
    auto put = [&](const char* label, uint32_t ctrl) {
        map_[m++] = label;
        // Fire cleanly on finger release (CLICK_TRIG) and prevent accidental double-triggers
        // on slight holds (NO_REPEAT), while keeping smooth hold-to-delete on Backspace.
        uint32_t flags = ctrl | LV_BUTTONMATRIX_CTRL_CLICK_TRIG;
        if (label != del_txt) flags |= LV_BUTTONMATRIX_CTRL_NO_REPEAT;
        ctrl_[c++] = static_cast<lv_buttonmatrix_ctrl_t>(flags);
    };
    auto nl = [&]() { map_[m++] = "\n"; };

    if (layer_ == KbLayer::Symbols) {
        const char* r0[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};
        const char* r1[] = {"@", "#", "$", "%", "&", "-", "_", "+", "(", ")"};
        const char* r2[] = {"=", "*", "\"", "'", ":", ";", "!", "?", "/"};
        const char* r3[] = {"~", "^", "[", "]", "{", "}", "\\", "|"};
        for (const char* k : r0) put(k, 1);
        nl();
        for (const char* k : r1) put(k, 1);
        nl();
        for (const char* k : r2) put(k, 1);
        nl();
        for (const char* k : r3) put(k, 1);
        put(del_txt, 2);
        nl();
        put("ABC", 2);
        put("Space", 4);
        put(".", 1);
        put(cfg_.submit_label.c_str(), 3 | LV_BUTTONMATRIX_CTRL_CHECKED);
    } else {
        const bool up = (layer_ == KbLayer::ShiftOnce || layer_ == KbLayer::CapsLock);
        // Dedicated quick number row on top (1-0, no long-press hold needed!)
        const char* r0_num[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};
        const char* r1_lo[] = {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p"};
        const char* r1_hi[] = {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P"};
        const char* r2_lo[] = {"a", "s", "d", "f", "g", "h", "j", "k", "l"};
        const char* r2_hi[] = {"A", "S", "D", "F", "G", "H", "J", "K", "L"};
        const char* r3_lo[] = {"z", "x", "c", "v", "b", "n", "m"};
        const char* r3_hi[] = {"Z", "X", "C", "V", "B", "N", "M"};

        for (int i = 0; i < 10; ++i) put(r0_num[i], 1);
        nl();
        for (int i = 0; i < 10; ++i) put(up ? r1_hi[i] : r1_lo[i], 1);
        nl();
        for (int i = 0; i < 9; ++i) put(up ? r2_hi[i] : r2_lo[i], 1);
        nl();
        put(shift_txt, static_cast<lv_buttonmatrix_ctrl_t>(2 | (shift_checked ? LV_BUTTONMATRIX_CTRL_CHECKED : 0)));
        for (int i = 0; i < 7; ++i) put(up ? r3_hi[i] : r3_lo[i], 1);
        put(del_txt, 2);
        nl();
        put("123", 2);
        put("Space", 4);
        put(".", 1);
        put(cfg_.submit_label.c_str(), 3 | LV_BUTTONMATRIX_CTRL_CHECKED);
    }
    map_[m] = "";

    lv_buttonmatrix_set_map(btnm_, map_.data());
    lv_buttonmatrix_set_ctrl_map(btnm_, ctrl_.data());
}

void AvocadoKeyboard::sync_textarea() {
    if (textarea_) {
        lv_textarea_set_text(textarea_, text_.c_str());
    }
}

void AvocadoKeyboard::submit() {
    auto cb = std::move(cfg_.on_submit);
    std::string result = text_;
    close();
    if (cb) cb(result);
}

void AvocadoKeyboard::cancel() {
    auto cb = std::move(cfg_.on_cancel);
    close();
    if (cb) cb();
}

void AvocadoKeyboard::handle_text_input(const std::string& utf8) {
    if (!is_open() || utf8.empty()) return;
    if (text_.size() + utf8.size() <= cfg_.max_length) {
        text_.append(utf8);
        sync_textarea();
    }
}

void AvocadoKeyboard::handle_backspace() {
    if (!is_open()) return;
    if (apply_keyboard_key(text_, layer_, "Del", cfg_.submit_label.c_str(), cfg_.max_length) ==
        KbKeyResult::TextChanged) {
        sync_textarea();
    }
}

void AvocadoKeyboard::handle_enter() {
    if (is_open()) submit();
}

void AvocadoKeyboard::handle_escape() {
    if (is_open()) cancel();
}

}  // namespace avocado
