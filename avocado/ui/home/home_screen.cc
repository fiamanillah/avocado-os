#include "avocado/ui/avocado_app.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/book_cache.h"
#include "avocado/hal/prayer_calc.h"
#include "avocado/hal/prayer_zilas.h"
#include "avocado/ui/avocado_ui_helpers.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "avocado/ui/theme/avocado_icons.h"
#include "avocado/ui/theme/avocado_logo_img.h"

namespace fs = std::filesystem;

namespace avocado {

namespace {

int64_t path_mtime_ns(const std::string& p) {
    std::error_code ec;
    const auto ft = fs::last_write_time(p, ec);
    if (ec) return -1;
    return static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(ft.time_since_epoch()).count());
}

struct HomeFileCtx {
    FILE* fp = nullptr;
    int pos = 0;
};

int file_chunk_read(void* vctx, int off, char* buf, int cap) {
    auto* c = static_cast<HomeFileCtx*>(vctx);
    if (off != c->pos) {
        if (std::fseek(c->fp, static_cast<long>(off), SEEK_SET) != 0) return -1;
        c->pos = off;
    }
    const size_t n = std::fread(buf, 1, static_cast<size_t>(cap - 1), c->fp);
    c->pos += static_cast<int>(n);
    return static_cast<int>(n);
}

int scan_csv_pair_file(const std::string& path, const BdZila& z,
                       int m1, int d1, int out1[6], int m2, int d2, int out2[6]) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return 0;
    HomeFileCtx ctx{fp, 0};
    const int found = pr_scan_csv_stream(file_chunk_read, &ctx, z.name, z.slug,
                                         m1, d1, out1, m2, d2, out2);
    std::fclose(fp);
    return found;
}

}  // namespace

bool AvocadoApp::refresh_home_prayer_cache(bool check_disk) {
    const auto dt = hal_.get_time();
    const bool rtc_synced = (dt.year >= 2024);
    const int cur_y = rtc_synced ? dt.year : 2027;
    const int cur_m = std::clamp<int>(dt.month, 1, 12);
    const int cur_d = std::clamp<int>(dt.day, 1, pr_days_in_month(cur_y, cur_m));

    if (!check_disk && home_prayer_cache_.valid &&
        home_prayer_cache_.y == cur_y &&
        home_prayer_cache_.m == cur_m &&
        home_prayer_cache_.d == cur_d) {
        return true;
    }

    std::string prayer_dir = paths_.apps_dir() + "/prayer";
    bool has_prayer = false;
    if (plugins_cache_valid_) {
        for (const auto& p : installed_plugins_) {
            if (p.id == "prayer") {
                has_prayer = true;
                if (!p.dir_path.empty()) prayer_dir = p.dir_path;
                break;
            }
        }
    } else {
        std::error_code ec;
        has_prayer = fs::exists(prayer_dir + "/manifest.json", ec) &&
                     fs::exists(prayer_dir + "/app.elf", ec);
    }
    if (!has_prayer) {
        home_prayer_cache_.valid = false;
        return false;
    }

    const std::string data_path = prayer_dir + "/data.tsv";
    const int today_key = cur_y * 10000 + cur_m * 100 + cur_d;
    PrayerState pst;
    {
        char buf[160]{};
        int n = 0;
        if (FILE* df = std::fopen(data_path.c_str(), "rb")) {
            n = static_cast<int>(std::fread(buf, 1, sizeof(buf) - 1, df));
            std::fclose(df);
        }
        pr_parse_state_tsv(buf, n, today_key, rtc_synced ? 1 : 0, &pst);
    }

    const std::string app_root_csv = paths_.sd_root() + "/apps/prayer/prayer_bd.csv";
    const std::string sd_root_csv = paths_.sd_root() + "/prayer_bd.csv";
    const std::string zcsv = prayer_dir + "/data/" + kBdZilas[pst.zila_idx].slug + ".csv";
    const int64_t root_mt = pst.use_csv
        ? static_cast<int64_t>(
              static_cast<uint64_t>(path_mtime_ns(app_root_csv)) ^
              (static_cast<uint64_t>(path_mtime_ns(sd_root_csv)) * 1315423911ULL))
        : -1;
    const int64_t csv_mt = pst.use_csv ? path_mtime_ns(zcsv) : -1;

    if (home_prayer_cache_.valid &&
        home_prayer_cache_.y == cur_y &&
        home_prayer_cache_.m == cur_m &&
        home_prayer_cache_.d == cur_d &&
        home_prayer_cache_.root_csv_mtime == root_mt &&
        home_prayer_cache_.csv_mtime == csv_mt &&
        pst.zila_idx == home_prayer_cache_.zila_idx &&
        pst.ifb_margin == home_prayer_cache_.ifb_margin &&
        pst.use_csv == home_prayer_cache_.use_csv) {
        home_prayer_cache_.clock_mode = pst.clock_mode;
        home_prayer_cache_.done_mask = pst.done_mask;
        for (int i = 0; i < 6; ++i) home_prayer_cache_.jamat_offs[i] = pst.jamat_offs[i];
        return true;
    }

    int ny = cur_y, nm = cur_m, nd = cur_d;
    pr_next_day_ymd(cur_y, cur_m, cur_d, &ny, &nm, &nd);

    const BdZila& z = kBdZilas[pst.zila_idx];

    int tom[6]{};
    int found = 0;
    if (pst.use_csv) {
        const std::string cand[3] = {zcsv, app_root_csv, sd_root_csv};
        for (const auto& cp : cand) {
            found = scan_csv_pair_file(cp, z, cur_m, cur_d, home_prayer_cache_.today_mins,
                                       nm, nd, tom);
            if (found & 1) break;
        }
    }
    if (!(found & 1)) {
        compute_hanafi_times(cur_y, cur_m, cur_d, z.lat_e4, z.lon_e4, 6.0,
                             pst.ifb_margin, home_prayer_cache_.today_mins);
    }
    if (found & 2) {
        home_prayer_cache_.tomorrow_fajr = tom[0];
    } else {
        compute_hanafi_times(ny, nm, nd, z.lat_e4, z.lon_e4, 6.0, pst.ifb_margin, tom);
        home_prayer_cache_.tomorrow_fajr = tom[0];
    }

    home_prayer_cache_.y = cur_y;
    home_prayer_cache_.m = cur_m;
    home_prayer_cache_.d = cur_d;
    home_prayer_cache_.csv_mtime = csv_mt;
    home_prayer_cache_.root_csv_mtime = root_mt;
    home_prayer_cache_.zila_idx = pst.zila_idx;
    home_prayer_cache_.clock_mode = pst.clock_mode;
    home_prayer_cache_.ifb_margin = pst.ifb_margin;
    home_prayer_cache_.use_csv = pst.use_csv;
    home_prayer_cache_.done_mask = pst.done_mask;
    for (int i = 0; i < 6; ++i) home_prayer_cache_.jamat_offs[i] = pst.jamat_offs[i];
    home_prayer_cache_.valid = true;
    return true;
}

void AvocadoApp::update_home_prayer_banner() {
    if (!home_prayer_left_lbl_ || !home_prayer_right_lbl_) return;
    if (!refresh_home_prayer_cache(false)) return;

    const auto dt = hal_.get_time();
    const bool rtc_synced = (dt.year >= 2024);
    const int cur_y = rtc_synced ? dt.year : 2027;
    const int cur_m = std::clamp<int>(dt.month, 1, 12);
    const int cur_d = std::clamp<int>(dt.day, 1, pr_days_in_month(cur_y, cur_m));
    const int now_min = rtc_synced
        ? (std::clamp<int>(dt.hour, 0, 23) * 60 + std::clamp<int>(dt.minute, 0, 59))
        : 0;
    const int is_fri = pr_is_friday(cur_y, cur_m, cur_d);
    int next_s = 0, rem = 0, is_jamat = 0, is_tom = 0;
    pr_compute_next_event_ex(now_min, home_prayer_cache_.today_mins,
                             home_prayer_cache_.tomorrow_fajr,
                             home_prayer_cache_.jamat_offs,
                             home_prayer_cache_.done_mask, is_fri,
                             &next_s, &rem, &is_jamat, &is_tom);

    const int adhan_min = is_tom ? home_prayer_cache_.tomorrow_fajr
                                 : pr_adhan_min(next_s, home_prayer_cache_.today_mins);
    const int jmin = is_tom
        ? ((adhan_min + home_prayer_cache_.jamat_offs[0]) % 1440)
        : pr_jamat_min_ex(next_s, home_prayer_cache_.today_mins, home_prayer_cache_.jamat_offs, is_fri);
    const char* sname = pr_slot_name(next_s, is_fri);

    const bool use_24h = (home_prayer_cache_.clock_mode == 0 || home_prayer_cache_.clock_mode == 1)
                             ? (home_prayer_cache_.clock_mode == 1)
                             : cfg_.clock_24h;
    auto fmt_clk = [&](int m, char* out, size_t cap) {
        const int hh = (m / 60) % 24;
        const int mm = m % 60;
        if (use_24h) {
            std::snprintf(out, cap, "%02d:%02d", hh, mm);
        } else {
            int h12 = hh % 12;
            if (h12 == 0) h12 = 12;
            std::snprintf(out, cap, "%d:%02d %s", h12, mm, (hh >= 12) ? "PM" : "AM");
        }
    };
    char abuf[16], jbuf[16];
    fmt_clk(adhan_min, abuf, sizeof(abuf));

    char left_s[64];
    if (!rtc_synced) {
        std::snprintf(left_s, sizeof(left_s), "%s  \xC2\xB7  Fajr %s",
                      kBdZilas[home_prayer_cache_.zila_idx].name, abuf);
    } else if (next_s == 1) {
        std::snprintf(left_s, sizeof(left_s), "Fajr ends  \xC2\xB7  Sunrise %s", abuf);
    } else if (is_jamat && jmin >= 0) {
        fmt_clk(jmin, jbuf, sizeof(jbuf));
        std::snprintf(left_s, sizeof(left_s), "%s Jamat  \xC2\xB7  %s", sname, jbuf);
    } else if (jmin >= 0) {
        fmt_clk(jmin, jbuf, sizeof(jbuf));
        std::snprintf(left_s, sizeof(left_s), "%s  \xC2\xB7  %s  \xC2\xB7  J %s",
                      sname, abuf, jbuf);
    } else {
        std::snprintf(left_s, sizeof(left_s), "%s  \xC2\xB7  %s", sname, abuf);
    }

    char right_s[32];
    if (!rtc_synced) {
        std::snprintf(right_s, sizeof(right_s), "Daily Salah");
    } else {
        const int hrs = rem / 60;
        const int mins = rem % 60;
        const char* pfx = (next_s == 1) ? "ends " : "in ";
        if (hrs > 0) std::snprintf(right_s, sizeof(right_s), "%s%dh %dm", pfx, hrs, mins);
        else std::snprintf(right_s, sizeof(right_s), "%s%dm", pfx, mins);
    }

    if (std::strcmp(lv_label_get_text(home_prayer_left_lbl_), left_s) != 0) {
        lv_label_set_text(home_prayer_left_lbl_, left_s);
    }
    if (std::strcmp(lv_label_get_text(home_prayer_right_lbl_), right_s) != 0) {
        lv_label_set_text(home_prayer_right_lbl_, right_s);
    }
}

void AvocadoApp::reset_home_hero_widgets() {
    home_recent_lbl_ = nullptr;
    home_hero_cov_btn_ = nullptr;
    home_dots_row_ = nullptr;
    home_hero_meta_ = nullptr;
    home_hero_prog_lbl_ = nullptr;
    home_hero_prog_bar_ = nullptr;
    home_hero_cont_lbl_ = nullptr;
}

void AvocadoApp::refresh_home_hero_in_place() {
    if (screen_ != ScreenId::Home || home_recents_.empty()) return;
    home_recent_count_ = static_cast<int>(home_recents_.size());
    home_recent_idx_ = std::clamp(home_recent_idx_, 0, home_recent_count_ - 1);
    const HomeRecentItem& active = home_recents_[static_cast<size_t>(home_recent_idx_)];
    home_selected_book_path_ = active.path;
    home_selected_title_ = active.title;
    home_selected_author_ = active.author;

    if (home_recent_lbl_) {
        char idx_b[16];
        std::snprintf(idx_b, sizeof(idx_b), "%d / %d", home_recent_idx_ + 1, home_recent_count_);
        lv_label_set_text(home_recent_lbl_, idx_b);
    }
    if (home_hero_cov_btn_) {
        pending_covers_.clear();
        ++library_render_gen_;
        lv_obj_clean(home_hero_cov_btn_);
        const lv_image_dsc_t* hero_cov =
            active.path.empty() ? nullptr : cover_cache_.get_cached_only(active.path, 302, 458);
        if (hero_cov) {
            lv_obj_t* img = lv_image_create(home_hero_cov_btn_);
            lv_image_set_src(img, hero_cov);
            lv_obj_center(img);
        } else {
            lv_obj_t* spine = lv_obj_create(home_hero_cov_btn_);
            lv_obj_set_size(spine, 20, 458);
            lv_obj_align(spine, LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_set_style_bg_color(spine, ui::ink(), 0);
            lv_obj_set_style_bg_opa(spine, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(spine, 0, 0);
            lv_obj_set_style_radius(spine, 0, 0);

            lv_obj_t* ct = make_ui_text(home_hero_cov_btn_, active.title.c_str(), f_lg(), ui::ink(),
                                        240, 3, LV_TEXT_ALIGN_CENTER);
            lv_obj_align(ct, LV_ALIGN_CENTER, 10, 0);
            if (!active.path.empty() && !cover_cache_.is_known_missing(active.path)) {
                pending_covers_.push_back({active.path, 302, 458, home_hero_cov_btn_, library_render_gen_});
            }
        }
    }
    if (home_dots_row_) {
        const uint32_t cnt = lv_obj_get_child_count(home_dots_row_);
        for (uint32_t di = 0; di < cnt; ++di) {
            lv_obj_t* d = lv_obj_get_child(home_dots_row_, di);
            if (!d) continue;
            const bool act = (static_cast<int>(di) == home_recent_idx_);
            lv_obj_set_size(d, act ? 28 : 9, 9);
            lv_obj_set_style_bg_color(d, act ? ui::ink() : ui::paper(), 0);
        }
    }
    if (home_hero_meta_) {
        lv_obj_clean(home_hero_meta_);
        lv_obj_t* ttl = make_ui_text(home_hero_meta_, active.title.c_str(), f_lg(), ui::ink(),
                                     560, 2, LV_TEXT_ALIGN_LEFT);
        lv_obj_set_style_max_height(ttl, 82, 0);
        make_ui_text(home_hero_meta_, active.author.c_str(), f_sm(), ui::muted(), 560, 1, LV_TEXT_ALIGN_LEFT);
    }
    if (home_hero_prog_lbl_) {
        char pstr[36];
        if (active.progress >= 98) std::snprintf(pstr, sizeof(pstr), "Finished · 100%%");
        else if (active.progress > 0) std::snprintf(pstr, sizeof(pstr), "%u%% complete", active.progress);
        else std::snprintf(pstr, sizeof(pstr), "Unread");
        lv_label_set_text(home_hero_prog_lbl_, pstr);
    }
    if (home_hero_prog_bar_) {
        lv_bar_set_value(home_hero_prog_bar_, active.progress, LV_ANIM_OFF);
    }
    if (home_hero_cont_lbl_) {
        lv_label_set_text(home_hero_cont_lbl_, active.progress > 0 ? "Continue Reading" : "Start Reading");
    }
}

void AvocadoApp::home_cycle_recent(int delta) {
    int count = std::max(1, home_recent_count_);
    if (count <= 1) return;
    home_recent_idx_ = ((home_recent_idx_ + delta) % count + count) % count;
    refresh_home_hero_in_place();
}

void AvocadoApp::render_boot() {
    lv_obj_t* img = lv_image_create(root_);
    lv_image_set_src(img, avocado_logo_dsc_ptr());
    lv_obj_align(img, LV_ALIGN_CENTER, 0, -90);
    lv_obj_align(ui::label(root_, "Avocado OS", f_title(), ui::ink()), LV_ALIGN_CENTER, 0, 22);
    lv_obj_align(ui::label(root_, "Calm, fast E-Ink reading", f_sm(), ui::muted()), LV_ALIGN_CENTER, 0, 68);
    const std::string ver_str = "v" + hal_.get_ota_info().running_version + "  ·  Metalio E-Ink 4 Plus";
    lv_obj_align(ui::label(root_, ver_str.c_str(), f_xs(), ui::muted()),
                 LV_ALIGN_BOTTOM_MID, 0, -68);
}

void AvocadoApp::render_home() {
    const auto stats = stats_store_.summarize(hal_.get_time(), cfg_.daily_goal_min);
    cfg_.reading_minutes_today = stats.today_minutes;
    const uint32_t daily_goal = std::max<uint16_t>(1, cfg_.daily_goal_min);
    const uint32_t daily_pct = std::min<uint32_t>(100, (stats.today_minutes * 100u) / daily_goal);

    // 1. Collect (and cache) up to 5 recent / currently-reading books (active book first, then in-progress)
    const uint32_t srev = sync_rev_.load(std::memory_order_relaxed);
    const bool cache_hit = !home_recents_.empty() &&
                           home_recents_lib_rev_ == library_data_rev_ &&
                           home_recents_sync_rev_ == srev &&
                           home_recents_cur_path_ == cfg_.current_book_path;
    if (!cache_hit) {
        std::lock_guard<std::mutex> clk(companion_mu_);
        home_recents_.clear();
        if (!cfg_.current_book_path.empty()) {
            HomeRecentItem cur;
            cur.path = cfg_.current_book_path;
            cur.title = cfg_.current_book_title;
            cur.author = cfg_.current_book_author;
            cur.progress = cfg_.current_book_progress;
            cur.is_current = true;
            auto it = library_index_.entries().find(cur.path);
            if (it != library_index_.entries().end()) {
                if (!it->second.title.empty()) cur.title = it->second.title;
                if (!it->second.author.empty()) cur.author = it->second.author;
            }
            uint8_t sum_pct = 0;
            uint64_t sum_ts = 0;
            if (progress_store_.get_summary(cur.path, sum_pct, sum_ts)) {
                cur.progress = sum_pct;
                cur.last_ts = sum_ts;
            } else {
                cur.progress = 0;
                cur.last_ts = 0;
            }
            cfg_.current_book_progress = cur.progress;
            home_recents_.push_back(std::move(cur));
        }

        using EntryPtr = decltype(&library_index_.entries().begin()->second);
        struct Cand {
            const std::string* path = nullptr;
            EntryPtr entry = nullptr;
            uint8_t progress = 0;
            uint64_t last_ts = 0;
        };
        std::vector<Cand> cands;
        cands.reserve(library_index_.entries().size());
        for (const auto& kv : library_index_.entries()) {
            if (kv.first == cfg_.current_book_path) continue;
            Cand c{&kv.first, &kv.second, 0, kv.second.mtime_sec};
            uint8_t sum_pct = 0;
            uint64_t sum_ts = 0;
            if (progress_store_.get_summary(kv.first, sum_pct, sum_ts)) {
                c.progress = sum_pct;
                if (sum_ts > 0) c.last_ts = sum_ts;
            }
            cands.push_back(c);
        }
        const size_t keep = std::min<size_t>(4, cands.size());
        std::partial_sort(cands.begin(), cands.begin() + static_cast<ptrdiff_t>(keep), cands.end(),
                          [](const Cand& a, const Cand& b) {
            const bool a_inprog = (a.progress > 0 && a.progress < 98);
            const bool b_inprog = (b.progress > 0 && b.progress < 98);
            if (a_inprog != b_inprog) return a_inprog > b_inprog;
            if (a.last_ts != b.last_ts) return a.last_ts > b.last_ts;
            if (a.progress != b.progress) return a.progress > b.progress;
            return *a.path < *b.path;
        });
        for (size_t i = 0; i < keep; ++i) {
            const auto& c = cands[i];
            HomeRecentItem hb;
            hb.path = *c.path;
            hb.title = c.entry->title.empty() ? fs::path(hb.path).stem().string() : c.entry->title;
            hb.author = c.entry->author.empty() ? "Unknown Author" : c.entry->author;
            hb.progress = c.progress;
            hb.last_ts = c.last_ts;
            home_recents_.push_back(std::move(hb));
        }
        if (home_recents_.empty()) {
            home_recents_.push_back({"", cfg_.current_book_title, cfg_.current_book_author,
                                     cfg_.current_book_progress, 0, true});
        }
        home_recents_lib_rev_ = library_data_rev_;
        home_recents_sync_rev_ = srev;
        home_recents_cur_path_ = cfg_.current_book_path;
    }
    const auto& recents = home_recents_;
    if (recents[0].is_current) {
        cfg_.current_book_progress = recents[0].progress;
    }

    home_recent_count_ = static_cast<int>(recents.size());
    home_recent_idx_ = std::clamp(home_recent_idx_, 0, home_recent_count_ - 1);
    const HomeRecentItem& active = recents[static_cast<size_t>(home_recent_idx_)];
    home_selected_book_path_ = active.path;
    home_selected_title_ = active.title;
    home_selected_author_ = active.author;

    // 2. Clean Editorial Brand Header: Avocado mini emblem + "Avocado." + sleek top-right recent switcher
    lv_obj_t* hdr = lv_obj_create(root_);
    lv_obj_set_size(hdr, ui::kShellContentW, 46);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, ui::kShellStatusH + 10);
    lv_obj_add_style(hdr, &st_flat_, 0);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* brand = lv_obj_create(hdr);
    lv_obj_set_size(brand, LV_SIZE_CONTENT, 46);
    lv_obj_align(brand, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_style(brand, &st_flat_, 0);
    lv_obj_clear_flag(brand, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(brand, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brand, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(brand, 10, 0);
    lv_obj_t* bico = lv_image_create(brand);
    lv_image_set_src(bico, avocado_mini_dsc_ptr());
    ui::label(brand, "Avocado.", f_title(), ui::ink());

    if (home_recent_count_ > 1) {
        lv_obj_t* sw = lv_obj_create(hdr);
        lv_obj_set_size(sw, LV_SIZE_CONTENT, 48);
        lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_style(sw, &st_flat_, 0);
        lv_obj_clear_flag(sw, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(sw, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(sw, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_set_flex_flow(sw, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(sw, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(sw, 8, 0);

        auto mk_sw = [&](const char* ic, int delta) {
            lv_obj_t* b = lv_button_create(sw);
            lv_obj_set_size(b, 44, 44);
            lv_obj_add_style(b, &st_row_, 0);
            lv_obj_set_style_border_color(b, ui::ink(), 0);
            lv_obj_set_style_radius(b, 22, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_set_ext_click_area(b, 10);
            lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
            if (font_icon_xs_) lv_obj_center(ui::icon(b, ic, font_icon_xs_, ui::ink()));
            lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
            lv_obj_add_event_cb(b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int d = static_cast<int>(reinterpret_cast<intptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->home_cycle_recent(d);
            }, LV_EVENT_CLICKED, this);
        };
        mk_sw(icons::ICON_CHEVRON_LEFT, -1);
        char idx_b[16];
        std::snprintf(idx_b, sizeof(idx_b), "%d / %d", home_recent_idx_ + 1, home_recent_count_);
        home_recent_lbl_ = ui::label(sw, idx_b, f_xs(), ui::muted());
        mk_sw(icons::ICON_CHEVRON_RIGHT, +1);
    }

    // 3. Top Split Row (608 x 468): Large Book Cover (Left) + Vertical Reading Stats Card (Right)
    lv_obj_t* split = lv_obj_create(root_);
    lv_obj_set_size(split, ui::kShellContentW, 468);
    lv_obj_align(split, LV_ALIGN_TOP_MID, 0, ui::kShellStatusH + 66);
    lv_obj_add_style(split, &st_flat_, 0);
    lv_obj_clear_flag(split, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(split, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(split, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(split, 16, 0);

    // 3a. Left Book Cover Showcase (312 x 468 container; 306x462 cover + +6,+6 shadow)
    lv_obj_t* cov_wrap = lv_obj_create(split);
    lv_obj_set_size(cov_wrap, 312, 468);
    lv_obj_add_style(cov_wrap, &st_flat_, 0);
    lv_obj_clear_flag(cov_wrap, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(cov_wrap, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t* cov_back = lv_obj_create(cov_wrap);
    lv_obj_set_size(cov_back, 306, 462);
    lv_obj_align(cov_back, LV_ALIGN_TOP_LEFT, 6, 6);
    lv_obj_clear_flag(cov_back, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(cov_back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(cov_back, ui::ink(), 0);
    lv_obj_set_style_bg_opa(cov_back, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(cov_back, 0, 0);
    lv_obj_set_style_radius(cov_back, 10, 0);

    lv_obj_t* cover = lv_button_create(cov_wrap);
    home_hero_cov_btn_ = cover;
    lv_obj_set_size(cover, 306, 462);
    lv_obj_align(cover, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_add_style(cover, &st_btn_, 0);
    lv_obj_clear_flag(cover, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(cover, 0, 0);
    lv_obj_set_style_radius(cover, 10, 0);
    lv_obj_set_style_clip_corner(cover, true, 0);

    const lv_image_dsc_t* hero_cov =
        active.path.empty() ? nullptr : cover_cache_.get_cached_only(active.path, 302, 458);
    if (hero_cov) {
        lv_obj_t* img = lv_image_create(cover);
        lv_image_set_src(img, hero_cov);
        lv_obj_center(img);
    } else {
        lv_obj_t* spine = lv_obj_create(cover);
        lv_obj_set_size(spine, 20, 458);
        lv_obj_align(spine, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_set_style_bg_color(spine, ui::ink(), 0);
        lv_obj_set_style_bg_opa(spine, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(spine, 0, 0);
        lv_obj_set_style_radius(spine, 0, 0);

        lv_obj_t* ct = make_ui_text(cover, active.title.c_str(), f_lg(), ui::ink(), 240, 3, LV_TEXT_ALIGN_CENTER);
        lv_obj_align(ct, LV_ALIGN_CENTER, 10, 0);
        if (!active.path.empty() && !cover_cache_.is_known_missing(active.path)) {
            pending_covers_.push_back({active.path, 302, 458, cover, library_render_gen_});
        }
    }
    lv_obj_add_event_cb(cover, [](lv_event_t* e) {
        auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        const std::string& p = app->home_selected_book_path_.empty() ? app->cfg_.current_book_path
                                                                     : app->home_selected_book_path_;
        app->request_open_book(p, app->home_selected_title_, app->home_selected_author_);
    }, LV_EVENT_SHORT_CLICKED, this);
    lv_obj_add_event_cb(cover, [](lv_event_t* e) {
        auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        const std::string& p = app->home_selected_book_path_.empty() ? app->cfg_.current_book_path
                                                                     : app->home_selected_book_path_;
        if (!p.empty()) app->open_book_detail(p);
    }, LV_EVENT_LONG_PRESSED, this);

    // 3b. Right Vertical Reading Stats Card (280 x 468, tappable -> Stats App)
    lv_obj_t* scard = lv_button_create(split);
    lv_obj_set_size(scard, 280, 468);
    lv_obj_add_style(scard, &st_row_, 0);
    lv_obj_set_style_border_color(scard, ui::ink(), 0);
    lv_obj_set_style_radius(scard, 16, 0);
    lv_obj_set_style_pad_all(scard, 18, 0);
    lv_obj_clear_flag(scard, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(scard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(scard, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    auto mk_hdiv = [&]() {
        lv_obj_t* dv = lv_obj_create(scard);
        lv_obj_set_size(dv, 240, 1);
        lv_obj_set_style_bg_color(dv, lv_color_hex(0xCCCCCC), 0);
        lv_obj_set_style_bg_opa(dv, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(dv, 0, 0);
        lv_obj_clear_flag(dv, LV_OBJ_FLAG_CLICKABLE);
    };
    auto mk_bar_hc = [&](lv_obj_t* parent, int w, int h, int val, int r) {
        return ui::progress_bar(parent, w, h, val, r, lv_color_hex(0xE8E8E8), ui::ink());
    };

    // Stats Header
    lv_obj_t* shdr = lv_obj_create(scard);
    lv_obj_set_size(shdr, 240, 26);
    lv_obj_add_style(shdr, &st_flat_, 0);
    lv_obj_set_style_bg_opa(shdr, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(shdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(shdr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t* sh_l = lv_obj_create(shdr);
    lv_obj_set_size(sh_l, LV_SIZE_CONTENT, 24);
    lv_obj_align(sh_l, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_style(sh_l, &st_flat_, 0);
    lv_obj_set_style_bg_opa(sh_l, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(sh_l, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(sh_l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(sh_l, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sh_l, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(sh_l, 6, 0);
    if (font_icon_xs_) ui::icon(sh_l, icons::ICON_FLAME, font_icon_xs_, ui::ink());
    ui::label(sh_l, "READING STATS", f_xs(), ui::ink());
    if (font_icon_xs_) lv_obj_align(ui::icon(shdr, icons::ICON_CHEVRON_RIGHT, font_icon_xs_, ui::muted()),
                                    LV_ALIGN_RIGHT_MID, 0, 0);

    mk_hdiv();

    // TODAY Block
    lv_obj_t* blk_today = lv_obj_create(scard);
    lv_obj_set_size(blk_today, 240, LV_SIZE_CONTENT);
    lv_obj_add_style(blk_today, &st_flat_, 0);
    lv_obj_set_style_bg_opa(blk_today, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(blk_today, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(blk_today, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(blk_today, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(blk_today, 6, 0);

    lv_obj_t* td_hdr = lv_obj_create(blk_today);
    lv_obj_set_size(td_hdr, 240, 20);
    lv_obj_add_style(td_hdr, &st_flat_, 0);
    lv_obj_set_style_bg_opa(td_hdr, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(td_hdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(td_hdr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(ui::label(td_hdr, "TODAY", f_xs(), ui::muted()), LV_ALIGN_LEFT_MID, 0, 0);
    char dpct_s[16];
    std::snprintf(dpct_s, sizeof(dpct_s), "%u%%", static_cast<unsigned>(daily_pct));
    lv_obj_align(ui::label(td_hdr, dpct_s, f_xs(), ui::ink()), LV_ALIGN_RIGHT_MID, 0, 0);

    lv_obj_t* tnum_row = lv_obj_create(blk_today);
    lv_obj_set_size(tnum_row, 240, 56);
    lv_obj_add_style(tnum_row, &st_flat_, 0);
    lv_obj_set_style_bg_opa(tnum_row, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(tnum_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(tnum_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(tnum_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tnum_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(tnum_row, 6, 0);

    char tmin_s[16];
    std::snprintf(tmin_s, sizeof(tmin_s), "%u", static_cast<unsigned>(stats.today_minutes));
    ui::label(tnum_row, tmin_s, f_count_big(), ui::ink());

    char goal_s[32];
    std::snprintf(goal_s, sizeof(goal_s), "min / %um", static_cast<unsigned>(daily_goal));
    lv_obj_t* g_lbl = ui::label(tnum_row, goal_s, f_xs(), ui::muted());
    lv_obj_set_style_pad_bottom(g_lbl, 8, 0);

    mk_bar_hc(blk_today, 240, 10, static_cast<int>(daily_pct), 5);

    mk_hdiv();

    // STREAK Block
    lv_obj_t* blk_streak = lv_obj_create(scard);
    lv_obj_set_size(blk_streak, 240, LV_SIZE_CONTENT);
    lv_obj_add_style(blk_streak, &st_flat_, 0);
    lv_obj_set_style_bg_opa(blk_streak, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(blk_streak, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(blk_streak, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(blk_streak, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(blk_streak, 4, 0);

    ui::label(blk_streak, "STREAK", f_xs(), ui::muted());

    lv_obj_t* srow = lv_obj_create(blk_streak);
    lv_obj_set_size(srow, 240, 40);
    lv_obj_add_style(srow, &st_flat_, 0);
    lv_obj_set_style_bg_opa(srow, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(srow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(srow, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(srow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(srow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(srow, 6, 0);

    ui::label(srow, std::to_string(stats.current_streak).c_str(), f_title(), ui::ink());
    lv_obj_t* sl_u = ui::label(srow, stats.current_streak == 1 ? "day" : "days", f_sm(), ui::muted());
    lv_obj_set_style_pad_bottom(sl_u, 4, 0);

    mk_hdiv();

    // YEAR GOAL Block
    lv_obj_t* blk_yr = lv_obj_create(scard);
    lv_obj_set_size(blk_yr, 240, LV_SIZE_CONTENT);
    lv_obj_add_style(blk_yr, &st_flat_, 0);
    lv_obj_set_style_bg_opa(blk_yr, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(blk_yr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(blk_yr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(blk_yr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(blk_yr, 6, 0);

    ui::label(blk_yr, "YEAR GOAL", f_xs(), ui::muted());

    lv_obj_t* yrow = lv_obj_create(blk_yr);
    lv_obj_set_size(yrow, 240, 34);
    lv_obj_add_style(yrow, &st_flat_, 0);
    lv_obj_set_style_bg_opa(yrow, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(yrow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(yrow, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(yrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(yrow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(yrow, 6, 0);

    std::string yv = std::to_string(stats.books_finished_year) + "/" + std::to_string(cfg_.yearly_book_goal);
    ui::label(yrow, yv.c_str(), f_lg(), ui::ink());
    lv_obj_t* yl_u = ui::label(yrow, "books", f_xs(), ui::muted());
    lv_obj_set_style_pad_bottom(yl_u, 4, 0);

    const uint32_t yr_goal = std::max<uint16_t>(1, cfg_.yearly_book_goal);
    const uint32_t yr_pct = std::min<uint32_t>(100, (stats.books_finished_year * 100u) / yr_goal);
    mk_bar_hc(blk_yr, 240, 8, static_cast<int>(yr_pct), 4);

    mk_hdiv();

    // Footer Block
    lv_obj_t* blk_ft = lv_obj_create(scard);
    lv_obj_set_size(blk_ft, 240, LV_SIZE_CONTENT);
    lv_obj_add_style(blk_ft, &st_flat_, 0);
    lv_obj_set_style_bg_opa(blk_ft, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(blk_ft, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(blk_ft, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(blk_ft, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(blk_ft, 4, 0);

    char avg_s[40];
    std::snprintf(avg_s, sizeof(avg_s), "7-day avg: %um/d", static_cast<unsigned>(stats.avg_week_minutes));
    ui::label(blk_ft, avg_s, f_xs(), ui::muted());
    char lib_s[40];
    size_t n_books = 0;
    {
        std::lock_guard<std::mutex> clk(companion_mu_);
        n_books = library_index_.entries().size();
    }
    std::snprintf(lib_s, sizeof(lib_s), "%zu %s in library", n_books, n_books == 1 ? "book" : "books");
    ui::label(blk_ft, lib_s, f_xs(), ui::muted());

    lv_obj_add_event_cb(scard, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_stats_app(0);
    }, LV_EVENT_CLICKED, this);

    // 4. Recent Dots Indicator (centered below split row when >1 book)
    if (home_recent_count_ > 1) {
        lv_obj_t* dots = lv_obj_create(root_);
        home_dots_row_ = dots;
        lv_obj_set_size(dots, LV_SIZE_CONTENT, 16);
        lv_obj_align(dots, LV_ALIGN_TOP_MID, 0, ui::kShellStatusH + 544);
        lv_obj_add_style(dots, &st_flat_, 0);
        lv_obj_set_style_bg_opa(dots, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(dots, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(dots, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(dots, 10, 0);

        for (int di = 0; di < home_recent_count_; ++di) {
            bool act = (di == home_recent_idx_);
            lv_obj_t* d = lv_button_create(dots);
            lv_obj_set_size(d, act ? 28 : 9, 9);
            lv_obj_set_style_bg_color(d, act ? ui::ink() : ui::paper(), 0);
            lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(d, ui::ink(), 0);
            lv_obj_set_style_border_width(d, 2, 0);
            lv_obj_set_style_radius(d, 5, 0);
            lv_obj_set_style_shadow_width(d, 0, 0);
            lv_obj_set_style_pad_all(d, 0, 0);
            lv_obj_set_user_data(d, reinterpret_cast<void*>(static_cast<uintptr_t>(di)));
            lv_obj_add_event_cb(d, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                a->home_recent_idx_ = static_cast<int>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->refresh_home_hero_in_place();
            }, LV_EVENT_CLICKED, this);
        }
    }

    // 5. Current Book Info + Progress + Action Card (608 x 296)
    lv_obj_t* card = lv_obj_create(root_);
    lv_obj_set_size(card, ui::kShellContentW, 296);
    lv_obj_align(card, LV_ALIGN_TOP_MID, 0, ui::kShellStatusH + 568);
    lv_obj_add_style(card, &st_card_, 0);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(card, 24, 0);
    lv_obj_set_style_pad_ver(card, 20, 0);

    lv_obj_t* meta = lv_obj_create(card);
    home_hero_meta_ = meta;
    lv_obj_set_size(meta, 560, 118);
    lv_obj_align(meta, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_add_style(meta, &st_flat_, 0);
    lv_obj_set_style_bg_opa(meta, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(meta, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(meta, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(meta, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(meta, 6, 0);

    lv_obj_t* ttl = make_ui_text(meta, active.title.c_str(), f_lg(), ui::ink(),
                                 560, 2, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_style_max_height(ttl, 82, 0);
    make_ui_text(meta, active.author.c_str(), f_sm(), ui::muted(), 560, 1, LV_TEXT_ALIGN_LEFT);

    lv_obj_t* prow = lv_obj_create(card);
    lv_obj_set_size(prow, 560, 46);
    lv_obj_align(prow, LV_ALIGN_BOTTOM_MID, 0, -72);
    lv_obj_add_style(prow, &st_flat_, 0);
    lv_obj_set_style_bg_opa(prow, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(prow, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_align(ui::label(prow, "Reading Progress", f_xs(), ui::muted()), LV_ALIGN_TOP_LEFT, 0, 0);
    char pstr[36];
    if (active.progress >= 98) std::snprintf(pstr, sizeof(pstr), "Finished · 100%%");
    else if (active.progress > 0) std::snprintf(pstr, sizeof(pstr), "%u%% complete", active.progress);
    else std::snprintf(pstr, sizeof(pstr), "Unread");
    home_hero_prog_lbl_ = ui::label(prow, pstr, f_xs(), ui::ink());
    lv_obj_align(home_hero_prog_lbl_, LV_ALIGN_TOP_RIGHT, 0, 0);

    lv_obj_t* bar = mk_bar_hc(prow, 560, 12, active.progress, 6);
    home_hero_prog_bar_ = bar;
    lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, 0);

    lv_obj_t* cont = lv_button_create(card);
    lv_obj_set_size(cont, 560, 56);
    lv_obj_align(cont, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_style(cont, &st_btn_solid_, 0);
    lv_obj_set_style_radius(cont, 14, 0);
    lv_obj_set_style_pad_ver(cont, 0, 0);
    lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(cont, 12, 0);
    if (font_icon_md_) ui::icon(cont, icons::ICON_BOOK_OPEN, font_icon_md_, ui::paper());
    home_hero_cont_lbl_ = ui::label(cont, active.progress > 0 ? "Continue Reading" : "Start Reading", f_md(), ui::paper());
    lv_obj_add_event_cb(cont, [](lv_event_t* e) {
        auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        const std::string& p = app->home_selected_book_path_.empty() ? app->cfg_.current_book_path
                                                                     : app->home_selected_book_path_;
        app->request_open_book(p, app->home_selected_title_, app->home_selected_author_);
    }, LV_EVENT_CLICKED, this);

    // 6. Bottom Quick-Access 2-Card Row (116px; bottom = 1058px, 58px clean gap above 1116px dock!)
    lv_obj_t* row = lv_obj_create(root_);
    lv_obj_set_size(row, ui::kShellContentW, 116);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, ui::kShellStatusH + 880);
    lv_obj_add_style(row, &st_flat_, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto add_tile = [&](const char* ic, const char* t_str, const char* s_str, ScreenId dst) {
        lv_obj_t* tile = lv_button_create(row);
        lv_obj_set_size(tile, (ui::kShellContentW - 14) / 2, 112);
        lv_obj_add_style(tile, &st_btn_, 0);
        lv_obj_set_style_radius(tile, 14, 0);
        lv_obj_set_style_pad_hor(tile, 18, 0);
        lv_obj_set_style_pad_ver(tile, 18, 0);
        if (font_icon_md_) lv_obj_align(ui::icon(tile, ic, font_icon_md_, ui::ink()), LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_align(ui::label(tile, t_str, f_md(), ui::ink()), LV_ALIGN_TOP_LEFT, 50, 8);
        lv_obj_t* sl = ui::label(tile, s_str, f_xs(), ui::muted());
        lv_label_set_long_mode(sl, LV_LABEL_LONG_DOT);
        lv_obj_set_size(sl, 186, 22);
        lv_obj_align(sl, LV_ALIGN_BOTTOM_LEFT, 50, -8);
        if (font_icon_xs_) lv_obj_align(ui::icon(tile, icons::ICON_CHEVRON_RIGHT, font_icon_xs_, ui::muted()), LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_set_user_data(tile, reinterpret_cast<void*>(static_cast<uintptr_t>(dst)));
        lv_obj_add_event_cb(tile, [](lv_event_t* e) {
            auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            auto d = static_cast<ScreenId>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            app->show_screen(d);
        }, LV_EVENT_CLICKED, this);
    };

    char ab_sub[40];
    if (audio_player_.state().playing) {
        std::snprintf(ab_sub, sizeof(ab_sub), "Playing now");
    } else {
        std::snprintf(ab_sub, sizeof(ab_sub), "%zu MP3 item(s)", cached_audio_count_);
    }
    add_tile(icons::ICON_HEADPHONES, "Audiobooks", ab_sub, ScreenId::Audiobooks);
    add_tile(icons::ICON_CLOUD, "Book Transfer",
             is_power_saver() ? "USB Disk · Light Mode" : "Web App · Wi-Fi · USB",
             ScreenId::Transfer);

    // 7. Compact Next-Prayer strip in the 62px band above the dock (zero layout shift)
    home_prayer_left_lbl_ = nullptr;
    home_prayer_right_lbl_ = nullptr;
    if (refresh_home_prayer_cache(true)) {
        lv_obj_t* pstrip = lv_button_create(root_);
        lv_obj_set_size(pstrip, ui::kShellContentW, 46);
        lv_obj_align(pstrip, LV_ALIGN_TOP_MID, 0, ui::kShellStatusH + 1003);
        lv_obj_add_style(pstrip, &st_btn_, 0);
        lv_obj_set_style_radius(pstrip, 14, 0);
        lv_obj_set_style_pad_hor(pstrip, 14, 0);
        lv_obj_set_style_pad_ver(pstrip, 0, 0);
        lv_obj_clear_flag(pstrip, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t* p_left = lv_obj_create(pstrip);
        lv_obj_set_size(p_left, 424, 38);
        lv_obj_align(p_left, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_add_style(p_left, &st_flat_, 0);
        lv_obj_set_style_bg_opa(p_left, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(p_left, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(p_left, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_flex_flow(p_left, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(p_left, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(p_left, 10, 0);
        if (font_icon_xs_) ui::icon(p_left, icons::ICON_MOON_STAR, font_icon_xs_, ui::ink());
        home_prayer_left_lbl_ = ui::label(p_left, "", f_sm(), ui::ink());
        lv_label_set_long_mode(home_prayer_left_lbl_, LV_LABEL_LONG_DOT);
        lv_obj_set_width(home_prayer_left_lbl_, 390);

        lv_obj_t* p_right = lv_obj_create(pstrip);
        lv_obj_set_size(p_right, LV_SIZE_CONTENT, 38);
        lv_obj_align(p_right, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_style(p_right, &st_flat_, 0);
        lv_obj_set_style_bg_opa(p_right, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(p_right, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(p_right, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_flex_flow(p_right, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(p_right, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(p_right, 8, 0);

        lv_obj_t* pill = lv_obj_create(p_right);
        lv_obj_set_size(pill, LV_SIZE_CONTENT, 28);
        lv_obj_add_style(pill, &st_flat_, 0);
        lv_obj_set_style_bg_color(pill, ui::ink(), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pill, 8, 0);
        lv_obj_set_style_pad_hor(pill, 10, 0);
        lv_obj_set_style_pad_ver(pill, 0, 0);
        lv_obj_set_flex_flow(pill, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_CLICKABLE);
        home_prayer_right_lbl_ = ui::label(pill, "", f_xs(), ui::paper());
        if (font_icon_xs_) ui::icon(p_right, icons::ICON_CHEVRON_RIGHT, font_icon_xs_, ui::muted());

        lv_obj_add_event_cb(pstrip, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_plugin_app("prayer");
        }, LV_EVENT_CLICKED, this);
        lv_obj_add_event_cb(pstrip, [](lv_event_t* e) {
            auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            app->home_prayer_left_lbl_ = nullptr;
            app->home_prayer_right_lbl_ = nullptr;
        }, LV_EVENT_DELETE, this);

        update_home_prayer_banner();
    }

    build_home_dock(root_);
}


}  // namespace avocado
