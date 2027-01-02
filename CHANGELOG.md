# Changelog — `avocado.` Minimal E-Ink OS

> **Mandatory Agent Change-Tracking Ledger** (see [`AGENTS.md`](AGENTS.md) Rule 16).
> Every AI agent or developer modifying code, firmware overlays, build scripts, or hardware configuration MUST append an entry here before finishing a task.

### Entry Template
```markdown
## [vX.Y.Z] — YYYY-MM-DD
- **Agent / Author**: <agent or human>
- **Summary**: <1-sentence overview>
- **Root Cause**: <if bugfix, exact diagnosed cause>
- **Changes**:
  - <bullet list of technical changes>
- **Files Modified**: `<paths>`
- **Verification**: `<unit tests, ASan, simulator visual check, firmware build, device flash>`
```

---

## [v0.8.66] — 2027-01-02
- **Agent / Author**: Antigravity
- **Summary**: Fixed spurious wake-into-"Turning On" resets, Sleep/Power-Off corner cases, paused audio power drain, USB-plugged Sleep/empty-chapter idle loops, Tasks v2.0.0 rollover & calendar performance, and Daily Salah v1.3.3 async download polling.
- **Root Cause**: `epd_board_poweron()` called `esp_restart()` after 3 PMIC retries and `SleepWake` enabled the frontlight boost simultaneously with EPD wake draw and SD/font restoration; `EspHal::power_off()` raced with `PowerPolicy::RequestPowerOff()`; `SleepWake` did not cancel `poweroff_pending_` or preserve paused `HeadphonesTx` across sleep; `suggested_idle_ms()` spun at 200 ms when sleeping past 15s without parked SD (e.g., on USB) or on SD park failure; corrupt/empty next EPUB chapters left `reader_has_pending_cache_work()` true at 15 ms; `EspHal::audio_pause(true)` held `LocalPlayback`, `StandbyInhibit`, and I2S codec DMA active; IO-expander idle wait and SC7A20H slow poll woke unnecessarily at 1 Hz and 4 Hz; `PluginLvglHost::next_tick_wait_ms()` and `prayer.c` polled downloads every 250 ms; and `tasks.c` skipped old-day history decrement during task rollover, allowed older out-of-window dates to evict `history[0]`, looped O(N) weeks in `next_repeat_ymd()`, seeded `total_done_ever = 1`, and scanned `O(31 * N)` per calendar draw.
- **Changes**:
  - **Wake Reset, Power-Off & Sleep Efficiency (`firmware/tools/apply_overlay.py`, `firmware/overlay/main/hal/esp_hal_system.cc`, `avocado/ui/app/{app_core,app_navigation}.cc`, `avocado/ui/avocado_app.h`)**: Replaced unconditional `esp_restart()` in staged `epd_board_poweron()` with deferred `s_pmic_ok = false` retry handling; staggered `hal_.set_frontlight(cfg_.frontlight)` after wake display unfreeze; extracted shared `finish_wake_from_sleep()` helper cancelling `poweroff_pending_` and preserving `HeadphonesTx` intent across Sleep; removed competing `PowerPolicy::GetInstance().RequestPowerOff()` race in `EspHal::power_off()` and parked SD cleanly before power-off; capped Sleep SD-park retries (`sd_park_retry_ms_ = UINT32_MAX` after 3 failures) and stopped 200 ms Sleep idle spin (`30000u`); raised Sleep battery poll interval to 90s; marked failed/empty next EPUB chapter preloads ready to exit the 15 ms reader loop cleanly.
  - **Sensor, Button & Paused Audio Idle Power (`firmware/tools/apply_overlay.py`, `firmware/overlay/main/{avocado_esp_hal.h,hal/esp_hal_audio.cc}`)**: Switched idle `expander_button_input` wait to `UINT32_MAX` (`portMAX_DELAY`) with `epd_board_adapter_ioexp_irq_wake_from_isr()` from `boot_isr`; slowed non-rapid SC7A20H accelerometer timer polling from 250 ms to 900 ms (`GetGravity` freshness 1.5s); extracted `release_speaker_power_if_idle()` and released `LocalPlayback` + `StandbyInhibit` + idle I2S codec hardware when audio is paused.
  - **Plugins & Host (`avocado/ui/apps/plugin_lvgl_host.cc`, `plugins/tasks/tasks.c`, `plugins/prayer/prayer.c`, `plugins/common/plugin_ui.h`)**: Woke `dispatch_tick()` immediately on completed downloads (`dl_result != -4`) and slowed `next_tick_wait_ms()` (`dl_busy -> 1000u`) plus `prayer.c` download tick (`1000` ms); updated Tasks v2.0.0 (`run_day_rollover()` decrements incomplete `old_ymd` total, guards `MAX_DAY_HISTORY` against old-date eviction, O(1) serial arithmetic in `next_repeat_ymd()`, `total_done_ever = 0` on sample seed, and O(N) monthly pre-aggregation in `render_calendar()`).
  - **Version & Regression Tests (`VERSION`, `avocado/hal/avocado_hal.h`, `plugins/*/manifest.json`, `plugins/plugins.json`, `tests/ui/{test_app_refresh,test_plugins}.cc`, `tests/firmware/test_apply_overlay.py`)**: Bumped firmware to `v0.8.66` and `prayer` to `v1.3.3` alongside `tasks` `v2.0.0`, and added coverage for SD-park fail deep-idle settling, task rollover history & O(1) weekly jump, and overlay/HAL power invariants.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/{avocado_hal,avocado_plugin_api,prayer_calc}.h`, `avocado/ui/{avocado_app.h,app/app_core.cc,app/app_navigation.cc,apps/plugin_lvgl_host.cc}`, `firmware/overlay/main/{avocado_esp_hal.h,hal/esp_hal_audio.cc,hal/esp_hal_system.cc}`, `firmware/tools/apply_overlay.py`, `plugins/{plugins.json,common/plugin_ui.h,prayer/app.elf,prayer/manifest.json,prayer/prayer.c,tasks/app.elf,tasks/manifest.json,tasks/tasks.c}`, `simulator/main_sim.cc`, `tests/{firmware/test_apply_overlay.py,ui/test_app_refresh.cc,ui/test_plugins.cc}`
- **Verification**: `make -j$(nproc) test` (all 14 unit binaries, `avocado-sim --headless-test`, `test_apply_overlay.py` PASS), `make -j$(nproc) test-asan` (all 14 unit binaries PASS with 0 leaks/UB), `./firmware/tools/build_firmware.sh` (`v0.8.66`, `ota_0` 3,469,072 B / 66.17%).

---

## [v0.8.65] — 2027-01-02
- **Agent / Author**: Antigravity
- **Summary**: Fixed the full-system freeze when stopping paused audio and resolved all 16 firmware/core audit findings across audio lifecycle, sleep SD recovery, async Bluetooth switching, EPD-gated resume persistence, resampling, JPEG cover decode, CSRF hardening, and codebase deduplication.
- **Root Cause**: While audio was paused, `EspHal::audio_tx_loop()` blocked indefinitely on `ulTaskNotifyTake(pdTRUE, portMAX_DELAY)`; calling `stop_audio_task_only()` from QuickBar/StatusBar `[×]` kill, Sleep entry, 180s BT idle, or Recorder waited without calling `xTaskNotifyGive`, permanently hanging `lv_epdiy_tick`. Additionally, `audio_pause(false)` skipped restarting `audio_tx_task` if `audio_running_` had been cleared while paused, `audio_stop()` updated `bt_mode_` without `bt_mode_mu_`, `app_navigation.cc` gated `book_.resume_from_sleep()` behind `was_sd_parked`, Audiobook Player / QuickBar switched BT synchronously on the UI thread, and `AudiobookPlayer` double-resampled speed changes and saved checkpoints without checking `epd_busy()`.
- **Changes**:
  - **ESP32-S31 Audio Lifecycle & Concurrency (`firmware/overlay/main/avocado_esp_hal.h`, `firmware/overlay/main/hal/esp_hal_audio.cc`)**: Woke sleeping `audio_tx_task` under `audio_mu_` via `xTaskNotifyGive(th)` before waiting in `stop_audio_task_only()` with bounded fallback spin; restarted `audio_tx_task` & `BtAudioMode::Speaker` in `audio_pause(false)` when `audio_src_rate_ > 0`; locked `bt_mode_mu_` around `bt_mode_` & `PowerPolicy` releases in `audio_stop()`; called `audio_stop()` in `audio_rec_start()` and bounded `rec_task_` exit in `audio_rec_stop()`. Note: `bt_audio_codec.cc`'s quadratic `pow()` removal was verified already staged in `firmware/tools/apply_overlay.py` (`(vol * vol * 55100u) / 10000u`).
  - **Single-Pass Audio Speed, EPD-Gated Resume & Idle Scaling (`avocado/hal/avocado_hal.h`, `avocado/engine/audio/audiobook_player.{h,cc}`, `avocado/ui/app/app_core.cc`, `simulator/main_sim.cc`)**: Added `Hal::audio_set_speed()` and folded speed into `EspHal::audio_queue_pcm()`'s single 16-tap sinc/linear pass with fast integer rounding (removing `AudiobookPlayer`'s duplicate `out_buf`/`speed_pos` resampler) and SDL2 `SDL_AudioStream` support in `SimHal`; deferred 30s/control `save_resume()` writes in `AudiobookPlayer` when `hal_.epd_busy()`; scaled `AvocadoApp::suggested_idle_ms()` during active audio (`150–700 ms`, capped `<=500 ms` when sleep timer active) using `audio_queued_ms()`.
  - **Sleep SD-Park Book Resume & Async Bluetooth Toggle (`avocado/ui/app/app_core.cc`, `avocado/ui/app/app_navigation.cc`, `avocado/ui/avocado_app.h`, `avocado/ui/transfer/transfer_async.cc`, `avocado/ui/audiobook/audiobook_player_screen.cc`, `avocado/ui/quickbar/quickbar_overlay.cc`)**: Resumed `book_.is_suspended_for_sleep()` unconditionally on failed SD-park recovery and Sleep wake; routed Audiobook Player & QuickBar BT toggles through `start_bt_mode_async()` with optional auto-connect and UI refresh on completion.
  - **JPEG Single-Open, Blitter LUT Cache, CSRF & Cleanup (`avocado/engine/epub/cover_cache.cc`, `avocado/engine/epub/page_renderer_blit.cc`, `avocado/engine/epub/page_renderer_internal.h`, `avocado/engine/epub/page_renderer_text.cc`, `avocado/engine/epub/page_renderer.cc`, `avocado/engine/transfer/web_drop_server.{h,cc}`, `avocado/ui/transfer/companion_api.cc`, `avocado/core/avocado_util.h`, `avocado/engine/stardict/stardict.cc`, `avocado/engine/epub/reader_settings.cc`, `avocado/engine/epub/epub_internal.h`, `avocado/engine/epub/epub_xml.cc`, `avocado/engine/epub/epub_book.cc`, `avocado/ui/audiobook/audiobooks_model.cc`)**: Added SOF dimension pre-parse (`probe_jpeg_dims_mem`) to open `esp_new_jpeg` once with scale preset; cached `img_lut[256]` per `(image_contrast, invert_rule)` in `PageRenderer::Impl`; rejected cookie-only `POST`/`PUT`/`DELETE` without `Origin`/`Referer`; unified 4 lowercase helpers onto locale-free `avocado::lower_ascii()`; removed trivial UTF-8 and `WebDropServer::json_escape` pass-through wrappers.
  - **Regression Tests (`tests/audio/test_stardict_audio.cc`, `tests/net/test_web_drop.cc`, `tests/ui/test_app_refresh.cc`, `tests/firmware/test_apply_overlay.py`)**: Added coverage for speed HAL forwarding, EPD-busy deferred `save_resume()`, missing-origin CSRF `403`, failed `park_sd_for_sleep()` wake recovery, and staged `esp_hal_audio.cc` deadlock/lock invariants.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/core/avocado_util.h`, `avocado/hal/avocado_hal.h`, `avocado/engine/audio/audiobook_player.{h,cc}`, `avocado/engine/epub/{cover_cache,epub_book,epub_internal.h,epub_xml,page_renderer,page_renderer_blit,page_renderer_internal.h,page_renderer_text,reader_settings}.cc`, `avocado/engine/stardict/stardict.cc`, `avocado/engine/transfer/web_drop_server.{h,cc}`, `avocado/ui/app/{app_core,app_navigation}.cc`, `avocado/ui/audiobook/{audiobook_player_screen,audiobooks_model}.cc`, `avocado/ui/avocado_app.h`, `avocado/ui/quickbar/quickbar_overlay.cc`, `avocado/ui/transfer/{companion_api,transfer_async}.cc`, `firmware/overlay/main/avocado_esp_hal.h`, `firmware/overlay/main/hal/esp_hal_audio.cc`, `simulator/main_sim.cc`, `tests/{audio/test_stardict_audio,net/test_web_drop,ui/test_app_refresh}.cc`, `tests/firmware/test_apply_overlay.py`
- **Verification**: `make -j$(nproc) test` (all 14 unit binaries, `avocado-sim --headless-test`, `test_apply_overlay.py` pass), `make -j$(nproc) test-asan` (0 leaks, 0 UB), `./firmware/tools/build_firmware.sh` (`v0.8.65`, `ota_0` 3,470,176 B / 66.19%)

---

## [v0.8.64] — 2027-01-01
- **Agent / Author**: Antigravity
- **Summary**: Released Avocado OS `v0.8.64` with App Drawer icon badge contrast polish, borderless squircle icons & `avocado_icons.ttf` centering fixes, Daily Salah (`v1.3.2`), Tasks (`v1.3.1`), Calculator (`v1.1.1`), and full audit reliability, lifecycle, stack, and algorithmic improvements.
- **Root Cause**: `tasks.c` placed 5.6 KB `io_buf[5600]` frames on the RISC-V stack and bypassed re-renders on `Open`/`Done` filter tabs during task toggles; `PluginLvglHost::dl_worker` outlived `Hal*` if `AvocadoApp` destroyed first; `AppFormatNumber` used linear 308-iteration loops on soft-float RISC-V; `pr_sqrt` failed full convergence on small values (`<1e-6`); `pr_scan_csv_stream`/`pr_scan_csv_month` duplicated CSV chunk streaming; and `reload_ui_fonts` retried corrupt primary TTFs six times without falling back.
- **Changes**:
  - **App Drawer Icon Badges (`avocado/ui/apps/apps_menu_screen.cc`)**: Darkened normal badge background (`#E6E6E6` -> `#D8D8D8`) and borders (`#9E9E9E` -> `#7A7A7A`, hidden edit `#8E8E8E` -> `#6E6E6E`).
  - **Tasks Plugin (`plugins/tasks/tasks.c`, `plugins/tasks/manifest.json`)**: Bumped to `v1.3.1`; moved `5600`-byte serialization buffer to static `task_io_buf` (eliminating `5.6 KB` stack frames), fixed `put_int` `INT_MIN` UB (`0u - (unsigned)v`), fixed `on_toggle_task` fast-path to only skip full `render()` when `filter_mode == 0` (preventing toggled tasks from remaining visible on `Open`/`Done` tabs), and collapsed `render()` task filtering from 2 passes to 1.
  - **Calculator Plugin (`plugins/calculator/decimal.h`, `plugins/calculator/calculator_engine.h`, `plugins/calculator/manifest.json`)**: Bumped to `v1.1.1`; replaced linear up-to-308-step decimal normalization loops in `AppFormatNumber` with binary power-of-10 scaling (`<= ~12` soft-float steps), and added buffer-capacity guard in `CalcInput('N')` before prepending `'-'`.
  - **Prayer Plugin & Shared Math (`avocado/hal/prayer_calc.h`, `plugins/prayer/prayer.c`, `plugins/prayer/manifest.json`)**: Added power-of-4 range reduction to `pr_sqrt` (6 Newton iterations across all positive magnitudes), replaced `pr_sin_rad(pr_atan(...))` in Asr calculation with algebraic `1.0 / pr_sqrt(1.0 + v_asr * v_asr)`, unified `pr_scan_csv_stream` and `pr_scan_csv_month` into `pr_scan_csv_lines`, fixed `put_int` `INT_MIN` UB, synced `view_y/m/d` on midnight toggle rollover in `on_toggle_prayer`, and prevented fast-path toggle from hiding SD write error banners (`v1.3.2`).
  - **Plugin Build Hardening (`plugins/plugin.mk`)**: Added `-Wall -Wextra -Werror=implicit-function-declaration` and rebuilt all 3 RISC-V plugins (`calculator` `v1.1.1`, `tasks` `v1.3.1`, `prayer` `v1.3.2`) + simulator `.so`/`.elf` copies.
  - **Plugin Host, Font Fallback & App Cleanup (`avocado/ui/apps/plugin_lvgl_host.{h,cc}`, `avocado/ui/library/library_sheet.cc`, `avocado/ui/app/app_fonts_chrome.cc`)**: Added `PluginLvglHost::wait_downloads()` called in `~AvocadoApp()` (plus atomic `dl_busy` check-and-set in `p_download_sd_file`), deduplicated `kosync_*` / `wait_wifi_off_worker()` cleanup in `~AvocadoApp()`, released `s_mono_pixels` scratch buffers in `free_ui_fonts()`, guarded `s_ft_orig_get_glyph_dsc`, and added clean TTF fallback when the primary SD font fails `FT_New_Face` (cutting corrupt-font errors from 6 to 1).
  - **Tests (`tests/ui/test_plugins.cc`)**: Added unit tests for `AppFormatNumber` extreme exponents, `'N'` buffer bounds, Tasks `Open` tab toggle filtering, `pr_sqrt` small/large precision, Prayer SD save error surfacing, and midnight rollover toggle.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/hal/prayer_calc.h`, `avocado/ui/app/app_fonts_chrome.cc`, `avocado/ui/apps/apps_menu_screen.cc`, `avocado/ui/apps/plugin_lvgl_host.{h,cc}`, `avocado/ui/library/library_sheet.cc`, `plugins/plugin.mk`, `plugins/calculator/{calculator_engine.h,decimal.h,app.elf,manifest.json}`, `plugins/tasks/{tasks.c,app.elf,manifest.json}`, `plugins/prayer/{prayer.c,app.elf,manifest.json}`, `plugins/plugins.json`, `simulator/sim_sdcard/apps/*`, `tests/ui/test_plugins.cc`
- **Verification**: 0 RISC-V/host compiler warnings, verified `make -j$(nproc) test` (including `test_plugins` 236 assertions, `test_app_refresh` 409 assertions, headless simulator, `test_apply_overlay.py`), `make -j$(nproc) test-asan` (0 leaks/UB), `./firmware/tools/build_firmware.sh` (`v0.8.64`), and visually verified `apps_menu_preview`, `apps_menu_p2_preview`, and `prayer_preview`.

## [v0.8.64 — Pre-release] — App Drawer Logos, Borderless Tiles & Daily Salah (`v1.3.2`)
- **Agent / Author**: Antigravity
- **Summary**: Fixed global icon horizontal centering in `avocado_icons.ttf`, upgraded App Drawer & Plugin icons to distinct Lucide app logos, removed outer App Drawer tile borders with bigger `80x80` squircle logos, and renamed `"Salah Almanac"` to `"Daily Salah"` (`v1.3.2`).
- **Root Cause**: `avocado_icons.ttf` had `hmtx` `lsb = 0` for legacy glyphs and `head.flags` bit 1 cleared, pinning icons left in their advance box (leaving a large right-side gap inside App Drawer badges and off-centering `<`/`>` inside prev/next date buttons).
- **Changes**:
  - **Icon Font & Glyph Centering (`assets/icons/avocado_icons.ttf`, `avocado/ui/theme/avocado_icons.h`)**: Added `calculator` (`U+E1BC`), `list-todo` (`U+E4C3`), `layers-2` (`U+E52A`), `chart-no-axes-combined` (`U+E60C`), `blocks` (`U+E4FA`), and `bookmark-check` (`U+E51F`); set `hmtx` `lsb = xMin` across all glyphs with `head.flags` bit 1 enabled (`30 KB`), fixing `[<]`/`[>]` button alignment and eliminating the App Drawer right-side gap.
  - **App Drawer Redesign (`avocado/ui/apps/apps_menu_screen.cc`, `avocado/ui/apps/apps_internal.h`, `avocado/ui/app/app_fonts_chrome.cc`)**: Removed outer card borders in normal drawer view (`border_width = 0`, preserving edit/moving/hidden borders), enlarged icon badge from `64x64` to `80x80` (`radius = 20`, `#E6E6E6` fill, `#9E9E9E` border) and `font_icon_xl_` from `52px` to `58px`, and mapped distinct app logos (`Flashcards`, `Stats`, `Transfer`, `Plugins`, `Calculator`, `Tasks`) while keeping `Settings`, `Sync`, `Audiobooks`, `Recorder`, `Library`, `Dictionary`, `Highlights`, and `Daily Salah` crisp.
  - **Daily Salah Rename (`plugins/prayer/manifest.json`, `plugins/plugins.json`, `avocado/ui/home/home_screen.cc`, `tests/ui/test_app_refresh.cc`)**: Renamed `"Salah Almanac"` (`v1.3.1`) to `"Daily Salah"` (`v1.3.2`), updated Home pre-2024 fallback string, rebuilt `prayer/app.elf` & `app.sim.so`, and updated test assertions.
- **Files Modified**: `CHANGELOG.md`, `assets/icons/avocado_icons.ttf`, `avocado/ui/theme/avocado_icons.h`, `avocado/ui/app/app_fonts_chrome.cc`, `avocado/ui/apps/apps_internal.h`, `avocado/ui/apps/apps_menu_screen.cc`, `avocado/ui/home/home_screen.cc`, `plugins/prayer/manifest.json`, `plugins/plugins.json`, `plugins/prayer/app.elf`, `simulator/sim_sdcard/apps/prayer/*`, `tests/ui/test_app_refresh.cc`
- **Verification**: 0 compiler warnings, rebuilt `prayer` (`v1.3.2`), passed `make -j$(nproc) sim test` & `make -j$(nproc) test-asan` (`test_app_refresh`: 409 assertions, `test_plugins`: 221 assertions), passed `./build-sim/avocado-sim --headless-test`, and visually verified `v2_apps_menu_preview.png`, `v2_apps_menu_p2_preview.png`, `v2_plugins_preview.png`, `v2_prayer_preview.png`, `v2_prayer_cal_preview.png`, and `v2_home_recent2_preview.png`.

## [Unreleased] — Salah Almanac v1.3.1 (Full Audit Fixes & Home Widget Redesign)
- **Agent / Author**: Antigravity
- **Summary**: Fixed all 11 findings from the end-to-end audit across Salah Almanac (`v1.3.1`), the OS icon font, shared prayer helpers, and the Home screen widget, including a redesigned E-Ink countdown-pill Home strip and a Fluent UI Mosque logo + Lucide Sunrise/Sunset/Calendar/Moon-Star glyphs.
- **Changes**:
  - **Icon Font & Plugin Logo (`assets/icons/avocado_icons.ttf`, `avocado/ui/theme/avocado_icons.h`, `avocado/ui/apps/apps_internal.h`, `plugins/prayer/manifest.json`, `plugins/plugins.json`)**: Added Lucide `sunrise` (`U+E179`), `sunset` (`U+E17A`), `calendar-days` (`U+E2B9`), `moon-star` (`U+E410`), and Fluent UI `building-mosque` (`U+E900`, MIT) into `avocado_icons.ttf` (`28 KB`); mapped `"mosque"` in `plugin_icon_glyph()`; updated Salah Almanac to `v1.3.1` with `"icon": "mosque"`.
  - **Home Widget Redesign & Zero-I/O Minute Ticks (`avocado/ui/home/home_screen.cc`)**: Kept exact `612 x 46px` position (`ui::kShellStatusH + 1003`) with `14px` card corners, `ICON_MOON_STAR`, width-bounded `LV_LABEL_LONG_DOT` (`390px`), solid-black `28px` countdown pill badge (`in Xm`), pure-RAM minute-tick cache hit (no per-minute `fopen`/`stat` wakeups), and pre-2024 unsynced clock fallback (`Almanac`).
  - **Shared Prayer Helpers (`avocado/hal/prayer_calc.h`)**: Deduplicated `pr_days_in_month()`, `pr_next_day_ymd()`, `pr_prev_day_ymd()`, `pr_sunset_min()`, `pr_split_csv_cols()`, and `pr_store_month_row()`; removed unused 5-offset legacy wrappers; fixed Friday `pr_compute_next_event_ex()` so early Jumu'ah offsets (`<=` Dhuhr offset) are never shadowed; added `pr_scan_csv_month()` + `lookup_sd_csv_month()` and `m1 >= 2` seek jump.
  - **Salah Almanac Plugin (`plugins/prayer/prayer.c`)**: Added 31-day RAM month schedule cache (`month_mins[31][6]`, eliminating repeated SD scans across `<`/`>`/Calendar); fixed post-Isha Hero `Sehri` to show `tomorrow_fajr`; fixed `finish_fetch_csv()` to reload the viewed date (`view_y/view_m/view_d`); and wired crisp `ICO_SUNRISE`, `ICO_SUNSET`, and `ICO_CALENDAR` glyphs.
  - **Tests (`tests/ui/test_plugins.cc`, `tests/ui/test_app_refresh.cc`)**: Added coverage for monotonic CSV rejection, month CSV zero-read caching, leap year Feb 29 (`2028-02-29`) & Dec 31 rollover, early Friday Jumu'ah priority, Home unsynced fallback, and fixed GCC `-Wformat-truncation`.
- **Files Modified**: `CHANGELOG.md`, `assets/icons/avocado_icons.ttf`, `avocado/ui/theme/avocado_icons.h`, `avocado/ui/apps/apps_internal.h`, `avocado/hal/prayer_calc.h`, `avocado/ui/home/home_screen.cc`, `plugins/prayer/prayer.c`, `plugins/prayer/app.elf`, `plugins/prayer/app.sim.so`, `plugins/prayer/manifest.json`, `plugins/plugins.json`, `simulator/main_sim.cc`, `simulator/sim_sdcard/apps/prayer/*`, `tests/ui/test_plugins.cc`, `tests/ui/test_app_refresh.cc`
- **Verification**: 0 compiler warnings, rebuilt `prayer` (`v1.3.1`), passed `make -j$(nproc) sim test` & `make -j$(nproc) test-asan` (`test_app_refresh`: 409 assertions, `test_plugins`: 221 assertions), passed `./build-sim/avocado-sim --headless-test`, and visually verified `final_home_recent2_preview.png`, `final_plugins_preview.png`, `final_prayer_preview.png`, and `final_prayer_cal_preview.png`.

## [v0.8.63] — 2027-01-01
- **Agent / Author**: Antigravity
- **Summary**: Added early-completion validation on Prayer Times checkmarks, full Adhan + Jamat schedule tracking, and all 10 post-audit correctness, caching, SD I/O, and `.bss` RAM fixes across the Prayer Times plugin, plugin host, and Home screen strip.
- **Root Cause**: `on_toggle_prayer` allowed marking future prayers early and left stale footer errors on fast-path toggles; `pr_compute_next_event` allowed long Jamat offsets to cross into the next prayer; 60s unaligned ticks delayed Adhan/Jamat unlock by up to 59s; mid-download Zila switches misattributed CSV downloads; Home minute ticks relied on 2-second-coarse FAT32 mtimes; and `lookup_sd_csv_pair` pinned 8.5 KB static `.bss` while reopening SD files on every chunk.
- **Changes**:
  - **Shared Prayer Helpers (`avocado/hal/prayer_calc.h`)**: Added `pr_slot_to_fard()`, `pr_default_jamat_offset()`, `pr_clamp_jamat_offset()`, `pr_jamat_min()`, `pr_can_mark_prayer()`, bounded `pr_compute_next_event()` before the next waqt (`today_mins[k+1]`), replaced duplicate `t_isha` & constant `sin` trig, and unified `pr_scan_csv_stream()` (2 KB stack buffer, shrinking `app.elf` `.bss` from 8,692 B to 248 B) + `pr_parse_state_tsv()`.
  - **Prayer Times Plugin (`plugins/prayer/prayer.c`, `avocado/ui/apps/plugin_lvgl_host.cc`)**: Added `ADHAN`/`JAMAT` columns, locked upcoming dots (`·`), fixed-footer in-place status updates (`main_status_lbl`), `Jamat Offsets` screen (`VIEW_JAMAT`), `dl_zila` download attribution, 1s minute-aligned tick polling, sequential `FILE* read_fp` caching in `PluginLvglHost`, and deleted redundant wrappers (`slot_to_fard`, `parse_int_field`, `reset_jamat_defaults`).
  - **Home Screen Banner (`avocado/ui/home/home_screen.cc`, `avocado/ui/avocado_app.h`, `avocado/ui/app/app_navigation.cc`)**: Extended `HomePrayerCache` with `done_mask` and `jamat_offs[5]`, reused `pr_scan_csv_stream()` + `pr_parse_state_tsv()`, skipped SD `stat` calls on minute ticks and when `use_csv == 0`, removed unused `data_mtime`, and invalidated cache on `"prayer"` plugin exit to eliminate FAT32 2s mtime staleness.
  - **Firmware Power/Idle & Pre-App Plugins (`avocado/ui/app/app_core.cc`, `avocado/ui/apps/plugin_lvgl_host.{h,cc}`, `avocado/hal/prayer_calc.h`, `plugins/prayer/prayer.c`, `plugins/tasks/tasks.c`)**: Fixed inverted `sleep_sd_parked_` delay ternary (`30000u : 200u`) in `suggested_idle_ms()`, wired `PluginLvglHost` (`next_tick_wait_ms`, `dispatch_minute_tick`, `is_download_active`, ESP32 `LvAdapterEpdiy_WakeTick`) into `suggested_idle_ms()` and `wifi_in_use`, capped `face_down_since_ms_` confirm wait to `1250u`, gated `sync_glyph_aa_mode()` in `tick()` to `Reader`, added sorted-CSV seek jump in `pr_scan_csv_stream()`, switched Prayer Jamat steppers to in-place labels + debounced SD save, and updated Tasks (`plugins/tasks/tasks.c`) to use stack `io_buf` (`bss`: `13,484 -> 5,388` B), forward storage order, and in-place checkbox toggling.
- **Files Modified**: `CHANGELOG.md`, `avocado/hal/prayer_calc.h`, `avocado/ui/avocado_app.h`, `avocado/ui/app/app_core.cc`, `avocado/ui/app/app_navigation.cc`, `avocado/ui/apps/plugin_lvgl_host.h`, `avocado/ui/apps/plugin_lvgl_host.cc`, `avocado/ui/home/home_screen.cc`, `plugins/prayer/prayer.c`, `plugins/prayer/app.elf`, `plugins/prayer/manifest.json`, `plugins/tasks/tasks.c`, `plugins/tasks/app.elf`, `plugins/tasks/manifest.json`, `plugins/plugins.json`, `simulator/sim_sdcard/apps/prayer/*`, `simulator/sim_sdcard/apps/tasks/*`, `tests/ui/test_plugins.cc`, `tests/ui/test_app_refresh.cc`
- **Verification**: Rebuilt `prayer` (`bss=292`) and `tasks` (`bss=5388`) ELFs + SHA-256 manifests, `make -j$(nproc) sim test` (`test_plugins`: 168 assertions, `test_app_refresh`: 403 assertions), `make -j$(nproc) test-asan`, and `./build-sim/avocado-sim --headless-test`.

## [v0.8.62] — 2027-01-01
- **Agent / Author**: Antigravity
- **Summary**: Fixed GitHub Wi-Fi OTA release asset parsing (`No OTA .bin asset in latest release`) when `"uploader": {...}` sits between asset `"name"` and `"browser_download_url"`.
- **Root Cause**: `settings_system.cc` scanned `r.body.find('}', p)` from `"avocado-app-"`, which stopped at the closing brace of the nested `"uploader"` object before reaching `"browser_download_url"`.
- **Changes**:
  - Added brace-aware `extract_github_ota_release()` in [`avocado_util.h`](avocado/core/avocado_util.h) using `json_for_each_object` + `json_for_each_kv`.
  - Wired `extract_github_ota_release()` into [`settings_system.cc`](avocado/ui/settings/settings_system.cc) and added regression coverage in [`test_util_security.cc`](tests/core/test_util_security.cc).
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/core/avocado_util.h`, `avocado/ui/settings/settings_system.cc`, `tests/core/test_util_security.cc`
- **Verification**: `make -j$(nproc) test`, `make test-asan`, `./firmware/tools/build_firmware.sh`.

## [v0.8.61] — 2027-01-01
- **Agent / Author**: Antigravity
- **Summary**: Added e-ink Prayer Times plugin (`v1.0.0`), integrated the live Next Prayer banner on the Home screen, and resolved all 14 firmware plugin-system, caching, concurrency, and deduplication audit findings.
- **Root Cause**: `PluginLvglHost` mutated `s_sess` without locking inside `LV_EVENT_DELETE`, ran `download_sd_file` HTTP synchronously on the UI thread (freezing up to 20s), ignored `set_tick_cb(..., interval_ms)`, and allowed `download_sd_file` / `PluginManager::install_files` `entry` paths to overwrite plugin metadata; `companion_api` could remove an active plugin mid-execution; `ensure_installed_plugins` missed subdirectory file edits on FatFS; and `home_screen.cc` duplicated prayer math and missed `prayer_bd.csv` mtime invalidation.
- **Changes**:
  - **Prayer Times Plugin (`plugins/prayer/`)**: Redesigned e-ink UI (framed hero + timetable, top-right settings gear, 3-section Settings, responsive 2/3-col district picker), added async CSV download polling, single-pass 8 KB streaming CSV lookup (`lookup_sd_csv_pair`), 12h/24h & quoted-cell parsing, RTC unsynced-date protection, and `Use built-in math` / `Use SD card CSV` toggle.
  - **Shared Prayer Core & Home Screen**: Moved `prayer_calc.h` and `prayer_zilas.h` into `avocado/hal/` so firmware and plugin share one implementation; added a non-shifting Next Prayer strip above the Home dock (`home_screen.cc`) with `prayer_bd.csv` mtime and checkmark-only cache optimization.
  - **Plugin Host & Security**: Locked `s_sess.mu` in `LV_EVENT_DELETE`, restricted `p_download_sd_file` to `data/*.csv`/`*.json` with async worker thread & CSV validation, honored `interval_ms` (`>= 250 ms`), constrained `PluginManager` `entry` to `.elf`, guarded Companion `/api/plugins/{install,remove}` against running plugins (`409 Conflict`), checked subdirectory mtimes in `ensure_installed_plugins`, and added `prayer-app.elf` + `prayer-manifest.json` to `.github/workflows/release.yml`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `.github/workflows/release.yml`, `avocado/hal/*`, `avocado/ui/*`, `plugins/prayer/*`, `simulator/main_sim.cc`, `tests/ui/*`
- **Verification**: `make -j$(nproc) test`, `make test-asan`, `./firmware/tools/build_firmware.sh`, and visual preview inspection.

## [v0.8.60] — 2027-01-01
- **Agent / Author**: Antigravity
- **Summary**: Fixed all 16 firmware, UI, and plugin audit findings (eliminating intermittent blank white screens on book open, enlarging App Drawer icons, rebalancing Calculator & Tasks fonts/icons, paginating Dictionary/Flashcard definitions, deferring Flashcard SRS writes, and optimizing E-Ink display roles & fast-open/wake paths) and released updated Calculator (`v1.1.0`) and Tasks (`v1.2.0`) RISC-V plugins.
- **Root Cause**: Unnormalized ZIP lookup paths (`\`, `./`, case, `%XX`) and HTML comments before `<body>` could cause chapter parse failures or empty placeholder sections that bypassed blank-cover skipping; multi-image chapters with failed decodes emitted 0 lines; E-Ink content roles defaulted without page role hints; App Drawer icons used `34 px` instead of `52 px`; Dictionary/Flashcards clipped long definitions without paging and rewrote `vocabulary.tsv` on every rating tap; `s_hooked_cont` leaked across re-created plugin containers; Calculator (`28 px`/`20 px`) and Tasks (`40`-task cap, fixed `PER_PAGE 7`, unsorted `All`) needed larger `AVOCADO_FONT_XL`/`AVOCADO_FONT_ICON_LG` styling and responsive paging.
- **Changes**:
  - **Blank Screen, EPUB & Reader**: Normalized paths in [`zip_reader.cc`](avocado/engine/epub/zip_reader.cc); skipped leading comments/scripts/styles and expanded semantic block tags in [`epub_xhtml.cc`](avocado/engine/epub/epub_xhtml.cc); added empty image-section fallback in [`page_renderer.cc`](avocado/engine/epub/page_renderer.cc); added `load_chapter_or_retry()` and expanded leading blank/placeholder cover skipping in [`reader_engine.cc`](avocado/ui/reader/reader_engine.cc); wired `set_page_image_role()` into [`reader_screen.cc`](avocado/ui/reader/reader_screen.cc) / [`esp_hal_display.cc`](firmware/overlay/main/hal/esp_hal_display.cc); synced companion state/orientation on fast-open in [`library_screen.cc`](avocado/ui/library/library_screen.cc) and skipped redundant wake repagination in [`app_navigation.cc`](avocado/ui/app/app_navigation.cc).
  - **App Drawer, Dictionary, Flashcards & Home**: Loaded `font_icon_xl_` (`52 px`) in [`app_fonts_chrome.cc`](avocado/ui/app/app_fonts_chrome.cc) and enlarged App Drawer badges/tiles in [`apps_menu_screen.cc`](avocado/ui/apps/apps_menu_screen.cc); added multi-page `< Prev / Next >` definitions across Dictionary and Flashcards (`flashcards_calc_screen.cc`); deferred `VocabularyStore::review_word(..., false)` saves to `flush_pending_saves()`; extracted `rebuild_apps_drawer()` / shared deferred-load polling in [`app_core.cc`](avocado/ui/app/app_core.cc) and cached `home_recents_` in [`home_screen.cc`](avocado/ui/home/home_screen.cc).
  - **Plugin ABI, Calculator, Tasks & Tooling**: Added `AVOCADO_FONT_XL` (`5`) and `AVOCADO_FONT_ICON_LG` (`6`) in [`avocado_plugin_api.h`](avocado/hal/avocado_plugin_api.h) and [`esp_hal_plugin.cc`](firmware/overlay/main/hal/esp_hal_plugin.cc), removed `s_hooked_cont`, enabled multi-line button wrapping in `p_set_align()`, upgraded [`calculator.c`](plugins/calculator/calculator.c) (`v1.1.0`) & [`tasks.c`](plugins/tasks/tasks.c) (`v1.2.0`), added host plugin test suite [`test_plugins.cc`](tests/ui/test_plugins.cc), raised `ota_0` warning budget in [`build_firmware.sh`](firmware/tools/build_firmware.sh), and updated [`.github/workflows/release.yml`](.github/workflows/release.yml) for Tasks plugin artifacts.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `Makefile`, `.github/workflows/release.yml`, `avocado/engine/epub/*`, `avocado/hal/*`, `avocado/ui/*`, `firmware/overlay/*`, `firmware/tools/build_firmware.sh`, `plugins/*`, `tests/*`
- **Verification**: `make -j$(nproc) test` (14/14 unit tests + headless sim + overlay check PASS), `./build-sim/asan/test_plugins` (40 assertions PASS), `./firmware/tools/build_firmware.sh`, and verified USB flash to ESP32-S31 (`/dev/ttyACM0`).

## [Companion v0.8.59] — 2027-01-01
- **Agent / Author**: Antigravity
- **Summary**: Resolved all 19 companion app audit findings covering UX, clipping jump-to-passage & progress preservation, e-reader-primary sync invariants, stats parity, Device workspace reorganization, Wallpapers/Screenshots separation, concurrency races, SAF/subnet performance, modular decomposition, dead code removal, and unit test coverage.
- **Root Cause**: Top loading indicator shifted the whole layout; phone reader closing/swiping pushed preview positions over the e-reader; clipping taps did not open `ReaderScreen` in peek mode; stats ignored failure results and drifted from firmware totals; `DeviceScreen` grouped media/settings unevenly; Settings writes raced firmware's LVGL config apply tick; and SAF/discovery/KoSync paths lacked throttling, caching, or error propagation.
- **Changes**:
  - **UX & Reader**: Replaced the shifting top progress bar in [`MainActivity.kt`](companion/app/src/main/java/com/avocado/companion/MainActivity.kt) with a non-shifting floating activity pill above `FolioNavBar`; added clipping peek navigation (`initialClipPeek`, `"Resume · X%"` pill, `"Push spot"` explicit opt-in) across [`ClippingsScreen.kt`](companion/app/src/main/java/com/avocado/companion/ui/screens/ClippingsScreen.kt), [`BookDetailScreen.kt`](companion/app/src/main/java/com/avocado/companion/ui/screens/BookDetailScreen.kt), and [`ReaderScreen.kt`](companion/app/src/main/java/com/avocado/companion/ui/screens/ReaderScreen.kt); removed live progress overwrite on preview close/chapter swipe; fixed Paged/Scroll position reset and `pageCache` theme key; unified `ReaderBlockContent` across [`ReaderPager.kt`](companion/app/src/main/java/com/avocado/companion/ui/screens/reader/ReaderPager.kt), [`ReaderScrollView.kt`](companion/app/src/main/java/com/avocado/companion/ui/screens/reader/ReaderScrollView.kt), and [`ReaderTheme.kt`](companion/app/src/main/java/com/avocado/companion/ui/screens/reader/ReaderTheme.kt).
  - **Device Workspaces & Media**: Split Device screen into 6 persisted workspaces (`Books & Sync`, `Power & Goals`, `Files & Fonts`, `Wallpapers`, `Screenshots`, `Plugins & System`) in [`DeviceScreen.kt`](companion/app/src/main/java/com/avocado/companion/ui/screens/DeviceScreen.kt), [`DeviceWorkspaces.kt`](companion/app/src/main/java/com/avocado/companion/ui/screens/DeviceWorkspaces.kt), and [`DeviceMediaSheets.kt`](companion/app/src/main/java/com/avocado/companion/ui/screens/DeviceMediaSheets.kt); added `ui_font` & Lock Screen style controls, SD file downloads, separated Wallpapers & Screenshots 9:16 grids with sequential throttling (`DeviceMediaManager`), accurate MIME sharing (`image/bmp`/`image/png`/`image/jpeg`), and live wallpaper refresh.
  - **Sync, Stats, Storage & Tests**: Propagated stats/clippings/settings errors, added transactional `DailyStatDao.replaceAll` + synced `DeviceStatsSummary` parity in [`StatsScreen.kt`](companion/app/src/main/java/com/avocado/companion/ui/screens/StatsScreen.kt), enforced e-reader-wins progress merge in [`TsvSyncCodec.kt`](companion/app/src/main/java/com/avocado/companion/data/sync/TsvSyncCodec.kt) and [`BookSyncRepository.kt`](companion/app/src/main/java/com/avocado/companion/data/sync/BookSyncRepository.kt), extracted [`KoSyncCoordinator.kt`](companion/app/src/main/java/com/avocado/companion/data/sync/KoSyncCoordinator.kt), [`MetadataEnrichmentService.kt`](companion/app/src/main/java/com/avocado/companion/data/sync/MetadataEnrichmentService.kt), [`SafFastHelper.kt`](companion/app/src/main/java/com/avocado/companion/data/sync/SafFastHelper.kt), [`DeviceMediaManager.kt`](companion/app/src/main/java/com/avocado/companion/ui/DeviceMediaManager.kt), and [`LibraryImportManager.kt`](companion/app/src/main/java/com/avocado/companion/ui/LibraryImportManager.kt), added fast EPUB byte estimation & clamped `PosCodec.parsePosFile`, and expanded [`TsvAndOptimizerTest.kt`](companion/app/src/test/java/com/avocado/companion/TsvAndOptimizerTest.kt).
- **Files Modified**: `CHANGELOG.md`, `companion/app/build.gradle.kts`, `companion/app/src/main/java/com/avocado/companion/*`, `companion/app/src/test/java/com/avocado/companion/TsvAndOptimizerTest.kt`
- **Verification**: `JAVA_HOME=/home/fiamanillah/Android/jdk21 ./gradlew testDebugUnitTest assembleDebug` (32 tests PASS, APK built), `adb -s 45231JEKB05180 install -r companion/app/build/outputs/apk/debug/avocado-companion-v0.8.59-debug.apk` (Success).

## [v0.8.59] — 2026-12-31
- **Agent / Author**: Antigravity
- **Summary**: Fixed all 20 reliability, race-condition, security, memory, performance, and battery/power findings from the second full-codebase audit, completed unused-variable/code cleanup, and added zero-unused-code rules to [`AGENTS.md`](AGENTS.md).
- **Root Cause**: Thread-safety gaps across companion sync / WebDrop shutdown / font swaps / CoverCache / BT-Audio-UART-plugin mutexes; PNG `tRNS` palette/gray heap overflow in `CoverCache`; O(N^2) JSON/XHTML/sort hot paths and repeated cache wipes across heading/body font changes; touch/key/accelerometer/display-tick idle wakeups and Clobbered frontlight warmth on `SetCct(kBoth)`; `ftoption.h` FreeType bytecode patch running before `managed_components` restoration.
- **Changes**:
  - **Core / Security / Storage / Config**:
    - Added zero-allocation single-pass JSON parser (`json_skip_string_at()`, `json_for_each_kv()`, `json_decode_sv_*()`) in [`avocado_util.h`](avocado/core/avocado_util.h) and switched [`avocado_config.cc`](avocado/core/avocado_config.cc), [`gdrive_client.cc`](avocado/engine/transfer/gdrive_client.cc), and [`plugin_manager.cc`](avocado/engine/plugins/plugin_manager.cc) to single-pass O(N) parsing.
    - Fixed `sha256_file()` `std::ferror()` check; added query-param `sha256` validation and WebDrop browser `crypto.subtle` SHA-256 attachment on `/api/ota`; guarded `WebDropServer::listen_fd_` with `listen_fd_mu_`.
    - Added `nvs_set_secret` write-skip cache in `avocado_config.cc`; bounded `StarDict` anchor reserves, handled negative `ftell`, and cached decompressed `.dz` chunks across stem lookups.
  - **EPUB / CoverCache / Renderer**:
    - Fixed PNG `tRNS` transparency expansion + interlaced pass handling in `CoverCache::decode_png_gray()`; removed 32 MB cover double-copy; added RGB565 bitshift LUT, dither row tables, contrast-snapshotted cache keys, post-unlock duplicate check, and disk write outside `mu_`.
    - Replaced O(N*L) XHTML link word-indexing with a single O(N) forward pass and `.clear()` buffer reuse; added 2-slot heading/body ASCII metrics (`ascii_slots[2]`) and word layout banks (`word_banks[2]`) in `PageRenderer`.
  - **UI / Companion / Power / Audio / Radio HAL & Overlay**:
    - Synchronized `progress_store_`, `library_index_`, and `clippings_dirty_` with `companion_mu_`; made `last_tick_ms_` atomic; serialized `gdrive_refresh_current()` pending restarts; joined all SD-holding workers in `release_all_sd_handles()`; guarded `plugin_job_` vs USB MSC / Wi-Fi jobs.
    - Rejected `__*` internal key injection in `POST /api/settings`, synchronized `pair/forget`, moved `detach_all_ui_for_font_swap()` before `reload_icon_fonts()`, widened FT glyph ring to 4 slots, removed per-frame `invalidate_font_cache()`, updated audiobook speed/sleep/output/volume boxes in place, hardened GitHub OTA asset JSON lookup + Wi-Fi restore, and throttled RTC (`500 ms`) & BT (`1000 ms`) polling.
    - ESP32 HAL & [`apply_overlay.py`](firmware/tools/apply_overlay.py): unlocked `s_plugin_mu` across `esp_elf_request()` and `audio_mu_` before `flush_fade_zero()`, added `bt_mode_mu_` + UART mutex unlock around `700 ms` delay, atomic `rec_active_`, single-reg CX25601N status read + fresh `BatteryState`, cached `rtc_utc`, faster Wi-Fi `60/120 ms` scan with `120/300 ms` fallback, fixed `touch_wake_task` re-hibernate/pause-depth bug & `publish_ui()` 100 Hz idle hold wakeups, adaptive `20 ms / 1000 ms` expander key wait, accelerometer `notif > 0` I2C skip + `80/250 ms` timer, `BTAudioCodec` integer volume scaling & persistent `read_scratch_`, `lv_timer_handler()` idle wait capping, `Frontlight::SetCct(kBoth)` warmth preservation + direct quadratic duty math, and moved `ftoption.h` FreeType bytecode removal after `managed_components` restore with `os.utime()`.
  - Updated [`AGENTS.md`](AGENTS.md) Rule 7 to forbid keeping unused code/variables and removed all identified unused locals, write-only fields, dead helpers, and unused parameters.
- **Files Modified**: `VERSION`, `AGENTS.md`, `CHANGELOG.md`, `avocado/core/*`, `avocado/engine/*`, `avocado/hal/avocado_hal.h`, `avocado/ui/*`, `firmware/overlay/*`, `firmware/tools/apply_overlay.py`, `simulator/main_sim.cc`, `tests/*`
- **Verification**: `make -j$(nproc) test` (13/13 suites PASS), `make -j$(nproc) test-asan` (0 leaks/UB), `python3 tests/firmware/test_apply_overlay.py` (PASS), strict `g++ -Wunused-* -Wunused-parameter` scan (0 warnings), `./build-sim/avocado-sim --headless-test --shot build-sim/home_preview.bmp` (PASS), `./firmware/tools/build_firmware.sh` (`avocado-app-v0.8.59.bin` 3,430,400 B / 65.43%), Keep-Settings flash & hash verification on `/dev/ttyACM0` (ESP32-S31NRV16).

## [v0.8.58] — 2026-12-31
- **Agent / Author**: Antigravity
- **Summary**: Resolved all 18 findings from the full firmware audit: eliminated lock-screen ghosting under cards/wallpapers, fixed Wi-Fi idle timeout & Companion/TOC `chapter_frac` bugs, removed main-thread Drive/Sleep Wi-Fi UI stalls, cut idle wakeups across Audio/WebDrop/Wi-Fi/Sleep, sped up PageRenderer/Library/CoverCache hot paths, and deduplicated filesystem & UI helpers.
- **Root Cause**: `avocado/ui/app/app_navigation.cc` previously triggered `request_full_refresh()` without `clean_clear`, and `firmware/tools/apply_overlay.py` disabled `clean_reveal` in `epd_refresh.cc`, preventing `epd_clear_checked()` + `epd_hl_update_screen_from_white(..., MODE_GC16)` (48-phase `MY_WAVEFORM`) on `Reader -> Sleep` and Reader exit; additionally `wifi_in_use` omitted active `kosync_push_job_`, `plugin_job_`, and `gdrive_list_job_`, and `jump_to_chapter()` reused stale `book_prog_.chapter_frac` for TOC/link/clipping jumps.
- **Changes**:
  - **Display & Lock-Screen Ghosting (#1)**: Added `request_clean_full_refresh()`, `request_screen_change(..., bool clean_clear)`, `EpdRequestCleanClearNextCommit()`, and `kCleanClear = 16` in `epd_refresh.cc` (`apply_overlay.py`) so entering/exiting `Sleep` and leaving `Reader` clear residual text under lock cards and wallpapers cleanly.
  - **Reliability & Sync Correctness (#2, #3, #4, #5, #6, #7)**: Bumped `VERSION` + `OtaInfo::running_version` in lockstep to `0.8.58`; guarded active `kosync_push_job_`, `plugin_job_`, and `gdrive_list_job_` from the 90s Wi-Fi auto-off timer; added `apply_chapter_frac = false` to `jump_to_chapter()` (`true` only for Companion sync); moved Drive Wi-Fi connect and Sleep Wi-Fi teardown off the UI thread (`request_wifi_off_async()` / `wait_wifi_off_worker()` before SD park); unified POSIX `::stat` signature reads (`file_sig_stat()`) and checked `.tmp` + `ferror`/`fflush`/`fclose` atomic writes (`atomic_write_with()`).
  - **Power, Battery & Wakeup Reduction (#8, #9, #10, #11)**: Blocked paused `esp_hal_audio` task with `portMAX_DELAY` instead of 20 Hz polling; slowed `WebDropServer` idle `select()` timeout from 200 ms to 2 s; switched Wi-Fi STA power-save from `WIFI_PS_NONE` to `WIFI_PS_MIN_MODEM`; raised charging-sleep battery poll interval to 30 s; kept StarDict open across normal UI transitions (closed only on SD park / USB MSC).
  - **Performance & Code Deduplication (#12, #13, #14, #15, #17, #18)**: Converted `PageRenderer` glyph/word caches and `CoverCache::evict_if_needed_locked()` to O(1) LRU/counter tracking, cached `96x96` ASCII kerning pairs, switched framebuffer clear to `std::memset`, precomputed lowercase `LibraryItem` sort/search keys, passed `const ZipEntry&` directly to `ZipReader::read_entry_raw()`, and extracted shared `adjust_frontlight()`, `ui::box_stepper_controls()`, and `ui::pager_button()`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/core/avocado_paths.h`, `avocado/core/avocado_paths.cc`, `avocado/hal/avocado_hal.h`, `avocado/engine/epub/book_cache.cc`, `avocado/engine/epub/cover_cache.h`, `avocado/engine/epub/cover_cache.cc`, `avocado/engine/epub/epub_book.cc`, `avocado/engine/epub/library_model.h`, `avocado/engine/epub/library_model.cc`, `avocado/engine/epub/page_renderer_internal.h`, `avocado/engine/epub/page_renderer_blit.cc`, `avocado/engine/epub/zip_reader.h`, `avocado/engine/epub/zip_reader.cc`, `avocado/engine/transfer/web_drop_server.cc`, `avocado/ui/avocado_app.h`, `avocado/ui/avocado_ui_helpers.h`, `avocado/ui/avocado_ui_helpers.cc`, `avocado/ui/app/app_core.cc`, `avocado/ui/app/app_navigation.cc`, `avocado/ui/app/app_system.cc`, `avocado/ui/apps/book_detail_screen.cc`, `avocado/ui/apps/highlights_sync_screen.cc`, `avocado/ui/display/display_settings_screen.cc`, `avocado/ui/display/fonts_settings_screen.cc`, `avocado/ui/quickbar/quickbar_overlay.cc`, `avocado/ui/reader/reader_engine.cc`, `avocado/ui/settings/settings_network.cc`, `avocado/ui/transfer/companion_api.cc`, `avocado/ui/transfer/gdrive_ui.cc`, `avocado/ui/transfer/transfer_screen.cc`, `firmware/overlay/main/avocado_esp_hal.h`, `firmware/overlay/main/hal/esp_hal_audio.cc`, `firmware/overlay/main/hal/esp_hal_display.cc`, `firmware/tools/apply_overlay.py`, `tests/firmware/test_apply_overlay.py`, `tests/ui/test_app_refresh.cc`
- **Verification**: `python3 tests/firmware/test_apply_overlay.py`, `make -j$(nproc) test`, `make test-asan`, `./build-sim/avocado-sim --headless-test` screenshot check, `./firmware/tools/build_firmware.sh` (`avocado-app-v0.8.58.bin` & `avocado-full-v0.8.58.bin`), `esptool` flash to `/dev/ttyACM0`.

## [v0.8.57] — 2026-12-30
- **Agent / Author**: Antigravity
- **Summary**: Reorganized e-reader Display modal tabs (4 cleaner tabs + Landscape StatusLines scroll/layout + fallback font card), aligned Sleep/Power-Off `0` (`Off`) timers across firmware and companion, fixed USB OTG metadata/settings/progress preservation, hardened Android networking/Room indexes/bitmap streaming, and consolidated the companion Device UI into 4 workspaces.
- **Changes**:
  - **Firmware (`avocado/ui/reader/*`, `companion_api.cc`)**: Reorganized `reader_display_sheet.cc` into `Text`, `Spacing`, `Page`, and `Turn` tabs with uniform 12 px spacing, merged Paragraph toggles + px control, in-place theme redraw (`reader_refresh_page_only()`), missing-font fallback card (`No custom fonts found in /fonts` & `Default (Fallback)`), and dynamic Landscape-safe `StatusLines` dimensions in `reader_modal_hub.cc`. Updated `apply_incoming_cfg_batch` so `standby_min <= 0` / `poweroff_min <= 0` set `0` (`Off`) consistently with on-device settings.
  - **Companion Backend & Storage (`companion/`)**: Shared `DeviceDiscovery.sharedInternetClient()` across `AvocadoApp.newImageLoader()`, `MetadataClient`, and `DeviceDiscovery.autoDetect()` (eliminating per-scan `ConnectionPool` allocations and reusing USB OTG ping status); added Room `v3` `MIGRATION_2_3` indexes on `books`/`clippings` + batched `BookSyncRepository` pending-progress writes + unread/uncached KoSync skip + stale chapter/page reset on remote KoSync pulls; updated `UsbOtgDeviceTransport` to read `book_meta.tsv` & read/write `sys_config.json` without zeroing existing chapter/page when omitted; added bounded subsampled `EpubOptimizer.optimizeWallpaperFileForEink` and single-read `EpubReaderEngine.loadChapterImage`; wrapped async `_busyMessage` operations in `MainViewModel.runBusy` `try/finally`.
  - **Companion Device UI (`DeviceScreen.kt`, `DeviceWorkspaces.kt`, `DeviceMediaSheets.kt`)**: Consolidated 6 workspace pills into `Sync & Books`, `KoSync & Power`, `Files & Fonts`, and `Media & OTA`; added offline/USB OTG capability gating and notices; replaced raw Sleep/Power-Off text boxes with validated discrete preset chips; replaced deprecated `Icons.Outlined.MenuBook` / `InsertDriveFile` with `Icons.AutoMirrored.Outlined.*`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/ui/reader/reader_modal_hub.cc`, `avocado/ui/reader/reader_modals.cc`, `avocado/ui/reader/reader_display_sheet.cc`, `avocado/ui/transfer/companion_api.cc`, `tests/ui/test_app_refresh.cc`, `companion/app/src/main/res/xml/network_security_config.xml`, `companion/app/src/main/java/com/avocado/companion/AvocadoApp.kt`, `companion/app/src/main/java/com/avocado/companion/data/remote/MetadataClient.kt`, `companion/app/src/main/java/com/avocado/companion/data/sync/DeviceDiscovery.kt`, `companion/app/src/main/java/com/avocado/companion/data/local/Entities.kt`, `companion/app/src/main/java/com/avocado/companion/data/local/AppDatabase.kt`, `companion/app/src/main/java/com/avocado/companion/engine/EpubOptimizer.kt`, `companion/app/src/main/java/com/avocado/companion/engine/EpubReaderEngine.kt`, `companion/app/src/main/java/com/avocado/companion/data/sync/UsbOtgDeviceTransport.kt`, `companion/app/src/main/java/com/avocado/companion/data/sync/BookSyncRepository.kt`, `companion/app/src/main/java/com/avocado/companion/ui/MainViewModel.kt`, `companion/app/src/main/java/com/avocado/companion/ui/screens/DeviceScreen.kt`, `companion/app/src/main/java/com/avocado/companion/ui/screens/DeviceWorkspaces.kt`, `companion/app/src/main/java/com/avocado/companion/ui/screens/DeviceMediaSheets.kt`
- **Verification**: `make -j$(nproc) test`, `./gradlew testDebugUnitTest assembleDebug`, `./firmware/tools/build_firmware.sh`, `adb install`, ESP32-S31 flash, and GitHub release `v0.8.57`.

## [v0.8.56] — 2026-12-30
- **Agent / Author**: Antigravity
- **Summary**: Updated Power Off pill badge (removed top header), refined Reading Stats & Minimal Avocado styling, added App Drawer customize mode (reorder & show/hide persisted in config), reordered Quick Controls 4×3 grid, enabled global vertical swipes, added 2-column System & About layout, and hardened cross-app RAM cleanup.
- **Changes**:
  - Updated `sleep_screen.cc` & `home_screen.cc`: removed `top_pill` / `"POWERED OFF"` header on Power Off in favor of a single high-contrast bottom pill badge (`POWERED OFF · Hold Power to turn on`); refined Lock Screen Styles 2 (`Reading Stats`) & 3 (`Minimal Avocado`) plus Home Reading Stats progress bar contrast & daily percentage header.
  - Added `drawer_order` / `drawer_hidden` persistence in `avocado_config.h`/`.cc` and a Customize button (`ICON_SLIDERS`/`ICON_CHECK`) left of Close `[X]` in `apps_menu_screen.cc` with tap-to-move (`std::rotate`) and badge visibility toggles.
  - Rearranged `quickbar_overlay.cc` 4×3 buttons into logical groups (Radios/Power -> Display/Touch -> Apps/Sleep); converted `render_about_settings()` in `settings_system.cc` to a 2-column spec grid + 2-column OTA button row.
  - Added global `LV_DIR_BOTTOM` / `LV_DIR_TOP` vertical swipe handling (`min_velocity=2`, `min_distance=72`) in `app_fonts_chrome.cc` (`handle_vertical_swipe`) and released screen vectors, StarDict handle, and unpinned `CoverCache` RAM across app transitions in `app_navigation.cc` & `esp_hal_plugin.cc` (preserving background audiobook playback).
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/core/avocado_config.h`, `avocado/core/avocado_config.cc`, `avocado/ui/avocado_app.h`, `avocado/ui/apps/apps_menu_screen.cc`, `avocado/ui/home/sleep_screen.cc`, `avocado/ui/home/home_screen.cc`, `avocado/ui/quickbar/quickbar_overlay.cc`, `avocado/ui/settings/settings_system.cc`, `avocado/ui/app/app_fonts_chrome.cc`, `avocado/ui/app/app_navigation.cc`, `firmware/overlay/main/hal/esp_hal_plugin.cc`, `tests/ui/test_app_refresh.cc`
- **Verification**: `python3 tests/firmware/test_apply_overlay.py`, `make test`, `make test-asan`, `./firmware/tools/build_firmware.sh`.
- **Audit Polish (All 12 Findings)**:
  - Fixed cropped App Drawer icon badges (`apps_menu_screen.cc`) by removing the undersized `inner` wrapper, tuning 3x4 card height (`112–118 px`) + clean `46x46` icon chips + `LV_OBJ_FLAG_FLOATING` visibility badges, syncing header count in `render_apps_drawer_body()`, shrinking `apps_drawer_keys_` on close, and adding `"Reset Default"` in customize mode.
  - Unified vertical swipe handling (`on_top_swipe_down()` -> `handle_vertical_swipe(false)`, removed duplicate `top_tracking` in `lv_adapter_epdiy_touch.cc`).
  - Reorganized `display_settings_screen.cc` into compact `Light & Screen` / `Quality & Panel` tabs with accurate Lock Screen names (`Reading Stats`, `Avocado`), removed no-op `"Auto-off (hw)"` row, and extracted `sync_pill_group` / `sync_stepper_box`.
  - Fixed SC7A20H sensor power & orientation (`Accelerometer_SetReadingTracking(false, false)` on `enter_sleep()`, `sync_accel_tracking()` on `exit_sleep()`, 1500 ms face-down poll, orientation-aware tilt axis in `poll_accel_gesture()`, and 5 s battery gauge I2C failure backoff in `esp_hal_system.cc`).
  - Reclaimed Reader chapter/hitbox/font RAM when switching to plugins, eliminated double chapter parse on cross-chapter EPUB links (`handle_reader_link_tap()`), and extracted shared `chapter_page_has_highlight()`.
  - Redesigned `Date & Time` (`settings_system.cc`) into 3 compact cards (Hero clock + `24h`/`12h` toggle, Timezone + `Wi-Fi NTP Sync`, and 2×3 Manual Clock RTC grid) with `DateTimeUiRefs` in-place updates; kept Reader footnote `Back` pill persistent across page turns (`reader_engine.cc`); replaced `"[LOCK]"` text in the Reader top bar with `icons::ICON_LOCK` (`reader_screen.cc`).
  - Fixed post-audit reliability & lean findings: auto-reopened active book on `Back` to `Reader` after plugin RAM cleanup (`app_navigation.cc`), preserved `book_prog_` during footnote `Back`-stack reading (`reader_engine.cc`), kept Quickbar navigation to Apps/Settings unlocked with synced top-bar lock icon (`quickbar_overlay.cc`), cached `/apps/` plugin scans with directory-mtime guard (`apps_menu_screen.cc`), replaced Home full sort with `std::partial_sort` top-4 (`home_screen.cc`), diffed global status bar & Date/Time/Display updates in place (`app_fonts_chrome.cc`, `display_settings_screen.cc`, `settings_system.cc`), and extracted shared `ui::progress_bar`, `evict_page_cache_except`, and `find_page_cache_victim`.

## [v0.8.55] — 2026-12-30
- **Agent / Author**: Antigravity
- **Summary**: Completed plugin ecosystem audit fixes (v1.1.0 `Tasks` incremental toggle & O(1) append, HAL prompt/session isolation, atomic rollback install, Store/Drawer cleanup, Android `icon` propagation, shared `plugin.mk`, and expanded tests).
- **Root Cause**: Pre-layout zero width in `p_set_align()`, unguarded `prompt_text` callback across plugin switches, unconditional white fill in `p_set_border()`, non-atomic ELF+manifest replacement, duplicated Store/Drawer cleanup logic, missing `set_button_style` API requiring full screen rebuild on checkbox toggle, trapped failed-launch screen, missing Android `icon` param, and duplicated Makefiles.
- **Changes**:
  - Extended `avocado_plugin_api_t` with `set_button_style`, added `session_gen` generation guard & `close_plugin()` handler cleanup, fixed `p_set_align()` width fallback + `p_set_text()` button label unwrapping + `p_set_border()` button fill preservation in `esp_hal_plugin.cc`.
  - Updated `PluginManager::install_files()` with dual staging & `.bak` rollback on failure, extracted `AvocadoApp::uninstall_plugin()`, split `render_active_plugin()` / `render_plugin_store()`, added `"Back to Store"` recovery + clear OS compatibility message, and deduplicated Store callbacks.
  - Updated `plugins/tasks/tasks.c` (`O(1)` append + newest-first display + incremental `All`-tab checkbox toggles via `set_button_style`) and extracted shared `plugins/plugin.mk`.
  - Added `icon` metadata propagation in Android Companion (`PluginInfoDto`, `WifiDeviceTransport`, `UsbOtgDeviceTransport`, `MainViewModel`, `TsvAndOptimizerTest`), `manifest.json == plugins.json` check in `test_apply_overlay.py`, and `test_plugin_prompt_and_error_recovery` in `tests/ui/test_app_refresh.cc`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/hal/avocado_plugin_api.h`, `firmware/overlay/main/hal/esp_hal_plugin.cc`, `avocado/engine/plugins/plugin_manager.cc`, `avocado/ui/avocado_app.h`, `avocado/ui/apps/flashcards_calc_screen.cc`, `avocado/ui/apps/apps_menu_screen.cc`, `plugins/plugin.mk`, `plugins/calculator/Makefile`, `plugins/tasks/Makefile`, `plugins/tasks/tasks.c`, `plugins/tasks/manifest.json`, `plugins/plugins.json`, `companion/app/src/main/java/com/avocado/companion/...`, `companion/app/src/test/java/com/avocado/companion/TsvAndOptimizerTest.kt`, `tests/firmware/test_apply_overlay.py`, `tests/ui/test_app_refresh.cc`
- **Verification**: `make -C plugins/calculator && make -C plugins/tasks`, `python3 tests/firmware/test_apply_overlay.py`, `make test`, `make test-asan`, Gradle `:app:testDebugUnitTest`, `./firmware/tools/build_firmware.sh`, flashed to `/dev/ttyACM0`, released `v0.8.55`.

## [v0.8.54] — 2026-12-30
- **Agent / Author**: Antigravity
- **Summary**: Added the `Tasks` (`plugins/tasks`) daily habit & task management RISC-V ELF plugin, backward-compatible `AVO2` host plugin APIs (`clear`, sandboxed `load_data`/`save_data`, `get_date`), and multi-plugin release packaging.
- **Changes**:
  - Extended `avocado_plugin_api_t` with `AVOCADO_PLUGIN_EXT_MAGIC`, `clear`, `load_data`, `save_data`, and `get_date` in `avocado_plugin_api.h` and `esp_hal_plugin.cc` (sandboxed to `<plugin_dir>/data.tsv`).
  - Built `plugins/tasks` (`tasks.c`, `manifest.json`, `Makefile`) with Daily/One-off filters, automatic morning reset for daily habits, task toggle/delete, quick presets, and on-screen E-Ink QWERTY composer.
  - Added `"tasks"` entry to `plugins/plugins.json`, `ICON_CIRCLE_CHECK` mapping in `apps_internal.h`, multi-plugin build loop in `build_firmware.sh`, and multi-ELF symbol verification in `test_apply_overlay.py`.
- **Files Modified**: `avocado/hal/avocado_plugin_api.h`, `firmware/overlay/main/hal/esp_hal_plugin.cc`, `avocado/ui/apps/apps_internal.h`, `plugins/tasks/*`, `plugins/plugins.json`, `firmware/tools/build_firmware.sh`, `tests/firmware/test_apply_overlay.py`, `VERSION`, `avocado/hal/avocado_hal.h`, `CHANGELOG.md`
- **Verification**: `make -C plugins/tasks`, `test_apply_overlay.py`, `make test`, `make test-asan`, `./firmware/tools/build_firmware.sh`, flashed to `/dev/ttyACM0`, released `v0.8.54`.

## [v0.8.53] — 2026-12-30
- **Agent / Author**: Antigravity
- **Summary**: Fixed missing math symbols/icons (`±`, `÷`, `×`, `−`, `·`) in Calculator and SD plugins by binding Avocado's FreeType UI fonts (`f_xs`–`f_lg`) into `esp_hal_plugin.cc`.
- **Root Cause**: `plugin_font()` in `firmware/overlay/main/hal/esp_hal_plugin.cc` hardcoded ASCII-only `lv_font_montserrat_20`, which lacks Unicode `U+00B1`, `U+00B7`, `U+00D7`, `U+00F7`, and `U+2212`.
- **Changes**:
  - Added `Hal::set_plugin_fonts(xs, sm, md, lg)` in `avocado_hal.h` and `EspHal::set_plugin_fonts` in `esp_hal_plugin.cc`.
  - Passed `f_xs()`, `f_sm()`, `f_md()`, `f_lg()` before `launch_plugin()` in `flashcards_calc_screen.cc` and cleared pointers before freeing UI fonts in `app_fonts_chrome.cc`.
- **Files Modified**: `avocado/hal/avocado_hal.h`, `firmware/overlay/main/avocado_esp_hal.h`, `firmware/overlay/main/hal/esp_hal_plugin.cc`, `avocado/ui/apps/flashcards_calc_screen.cc`, `avocado/ui/app/app_fonts_chrome.cc`, `VERSION`, `CHANGELOG.md`
- **Verification**: `test_apply_overlay.py`, `make test`, `make test-asan`, `./firmware/tools/build_firmware.sh`, flashed to `/dev/ttyACM0`, released `v0.8.53`.

## [v0.8.52] — 2026-12-30
- **Agent / Author**: Antigravity
- **Summary**: Fixed use-after-free crash in `open_plugin_app()` triggered when launching Calculator from the Plugin Store or App Drawer.
- **Root Cause**: Hardware coredump from `lv_epdiy_tick` (`std::bad_alloc` `sz=0x5000541d`) showed `open_plugin_app(const std::string& id)` received `installed_plugins_[i].id` by reference and immediately reassigned `installed_plugins_ = PluginManager::list_installed(...)`, freeing the underlying string before `active_plugin_id_ = id`.
- **Changes**:
  - Changed `AvocadoApp::open_plugin_app(std::string id)` in `avocado/ui/avocado_app.h` to take `id` by value and move it into `active_plugin_id_`.
  - Exercised clicking `"Open"` from the Plugin Store inside `test_touch_lock_and_plugin_manager` under ASan.
- **Files Modified**: `avocado/ui/avocado_app.h`, `tests/ui/test_app_refresh.cc`, `VERSION`, `avocado/hal/avocado_hal.h`, `CHANGELOG.md`
- **Verification**: `test_apply_overlay.py`, `make test`, `make test-asan`, `./firmware/tools/build_firmware.sh`, flashed to `/dev/ttyACM0`, released `v0.8.52`.

## [v0.8.51] — 2026-12-30
- **Agent / Author**: Antigravity
- **Summary**: Fixed PSRAM ELF execute fault on ESP32-S31 (`CONFIG_SPIRAM_PRE_CONFIGURE_MEMORY_PROTECTION=n`), fixed plugin exit PSRAM leak, and redesigned the Plugin Store as deduplicated icon app cards with Open/Update/Delete controls and semver checks.
- **Root Cause**: `CONFIG_SPIRAM_PRE_CONFIGURE_MEMORY_PROTECTION=y` locked PSRAM as `PMP_NAPOT | RW` in ESP-IDF's `cpu_region_protect.c`, causing an Instruction Access Fault and OS reboot when launching PSRAM-loaded Calculator. Additionally, the Store showed duplicate list rows without icons and used `!=` version string comparison.
- **Changes**:
  - Set `CONFIG_SPIRAM_PRE_CONFIGURE_MEMORY_PROTECTION=n` in `firmware/sdkconfig.avocado` so PSRAM allows `RWX` while keeping internal Flash/IRAM/DRAM PMP protection locked.
  - Always call `hal_.close_plugin()` in `show_screen()` when leaving or switching inside `ScreenId::Calculator`.
  - Added `icon` metadata to `PluginInfo`/`RemotePluginEntry`, `plugins.json`, `manifest.json`, and `companion_api.cc`, plus `PluginManager::compare_semver`, mandatory `sha256` pinning in `parse_catalog_json`, and removed pass-through wrappers in `plugin_manager.cc`.
  - Redesigned `render_plugin_host()` in `flashcards_calc_screen.cc` into a deduplicated 2-column app-card grid with `50x50` Lucide icon badges, semantic version update badges, and separate `Install` / `Open` / `Update` / `Delete` buttons with cached SD reads.
  - Added PSRAM PMP assertion to `tests/firmware/test_apply_overlay.py` and Store card/update/delete/semver coverage to `tests/ui/test_app_refresh.cc`.
- **Files Modified**: `firmware/sdkconfig.avocado`, `avocado/ui/app/app_navigation.cc`, `avocado/ui/avocado_app.h`, `avocado/engine/plugins/plugin_manager.h`, `avocado/engine/plugins/plugin_manager.cc`, `avocado/ui/apps/apps_internal.h`, `avocado/ui/apps/apps_menu_screen.cc`, `avocado/ui/apps/flashcards_calc_screen.cc`, `avocado/ui/transfer/transfer_async.cc`, `avocado/ui/transfer/companion_api.cc`, `plugins/plugins.json`, `plugins/calculator/manifest.json`, `tests/firmware/test_apply_overlay.py`, `tests/ui/test_app_refresh.cc`, `VERSION`, `avocado/hal/avocado_hal.h`, `CHANGELOG.md`
- **Verification**: `test_apply_overlay.py`, `make test`, `make test-asan`, `./firmware/tools/build_firmware.sh`, flashed to `/dev/ttyACM0`, released `v0.8.51`.

## [v0.8.50] — 2026-12-30
- **Agent / Author**: Antigravity
- **Summary**: Fixed `esp_elf_relocate failed` when launching Calculator and other C plugins by exporting `__ledf2` and remaining RISC-V double-precision/int64/libc runtime helpers in `kPluginSyms`.
- **Root Cause**: `plugins/calculator/app.elf` calls soft-float double comparison `__ledf2` (`<=` in `decimal.h`/`calculator.c`), which generated an `R_RISCV_JUMP_SLOT` relocation against `SHN_UNDEF` `__ledf2`; `kPluginSyms` in `esp_hal_plugin.cc` exported `__eqdf2`/`__gtdf2`/`__ltdf2`/`__nedf2`/`__gedf2` but omitted `__ledf2`.
- **Changes**:
  - Exported `__ledf2`, `__unorddf2`, `__floatunsidf`, `__fixdfsi`, `__fixunsdfsi`, `__fixdfdi`, `__extendsfdf2`, `__truncdfsf2`, `__divdi3`, `__moddi3`, `memcpy`, `memset`, `memmove`, `strlen` in `firmware/overlay/main/hal/esp_hal_plugin.cc`.
  - Added pure-Python `.dynsym` `SHN_UNDEF` vs `kPluginSyms` check to `tests/firmware/test_apply_overlay.py`.
- **Files Modified**: `firmware/overlay/main/hal/esp_hal_plugin.cc`, `tests/firmware/test_apply_overlay.py`, `VERSION`, `avocado/hal/avocado_hal.h`, `CHANGELOG.md`
- **Verification**: `make test`, `python3 tests/firmware/test_apply_overlay.py`, `./firmware/tools/build_firmware.sh`, flashed to `/dev/ttyACM0`, released `v0.8.50`.

## [v0.8.49] — 2026-12-29
- **Agent / Author**: Antigravity AI
- **Title**: Shrink firmware Flash & resources footprint, remove App Drawer subtitles, and add unified App Drawer pagination
- **Summary**:
  - Removed dead CloudZao UI widgets, shutdown `a2i1.z` / `ap_fileman` web / calibration PNG / `factory_test_audio.ogg` / `epd_font24` / `font_misans_regular_160_2` embeds, cellular `esp-ml307` AT-modem sources, and oversized `resources` assets (saving ~280 KB in `resources.bin` + Flash).
  - Pruned unused HarfBuzz CJK/SE-Asian/Hebrew shapers (`hangul`, `hebrew`, `khmer`, `myanmar`, `thai`, `use`) while preserving English, Bangla (`indic`), and Arabic (`arabic` + BiDi) shaping; disabled FreeType TrueType bytecode VM (`TT_CONFIG_OPTION_BYTECODE_INTERPRETER`) and unused LVGL modules (`MONTSERRAT_14`, `SPAN`, `MSGBOX`).
  - Eliminated duplicate `MetalioEInk4PlusBoard` C1/C2 constructor cloning, PackBits-RLE compressed `avocado_logo_img.cc` (`21 KB -> 6.9 KB`), extracted shared Companion API reply/KV helpers, and added `ota_0` free/used reporting to `build_firmware.sh`.
  - Redesigned the App Drawer into a clean zero-subtitle icon + name 3x4 grid with automatic multi-page pagination (`Page X / Y`, `< Prev` / `Next >`, and bezel keys) spanning all built-in apps and installed SD plugins.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/ui/`, `firmware/sdkconfig.avocado`, `firmware/overlay/`, `firmware/tools/`, `tests/ui/test_app_refresh.cc`
- **Verification**: `test_apply_overlay`, `make test`, `make test-asan`, simulator headless checks (English/Bangla/Arabic), ESP32-S31 build, device flash, and GitHub Release `v0.8.49`.

---

## [v0.8.48] — 2026-12-29
- **Agent / Author**: Antigravity AI
- **Title**: Fix plugin installation, harden ELF lifecycle & security, and upgrade App Drawer UX
- **Summary**:
  - Stamped SHA-256 checksums into `plugins/calculator/manifest.json` and `plugins/plugins.json`, wired `plugins/calculator` build + manifest stamping into `firmware/tools/build_firmware.sh`, and added bounds/NaN guards to `plugins/calculator/decimal.h`.
  - Fixed ESP32-S31 GitHub Release plugin download truncation (`cfg.buffer_size_tx = 2048` in `EspHal::http_download_file`) and Companion API `/api/plugins/install` SHA-256 forwarding (`web_drop_server.cc`, `companion_api.cc`).
  - Eliminated LVGL UAF in `EspHal::close_plugin()` / `launch_plugin()` by mutex-guarding `s_plugin`, clearing plugin container widgets before `esp_elf_deinit()`, releasing raw ELF buffer right after relocation, validating RISC-V ELF32 headers, and wiring `exit_app`.
  - Moved GitHub plugin catalog fetch & install off the LVGL UI thread onto `AsyncPluginJob`, enforcing HTTPS catalog URLs, catalog SHA-256 pin verification, atomic `.tmp` writes, temp file cleanup, Wi-Fi state restoration, wrapped error status, `"Update"`/`"Remove"` buttons, and bezel key paging.
  - Redesigned the App Drawer Close (`×`) button (`56×56`, `ext_click_area(16)`, `OVERFLOW_VISIBLE` on 66 px header) and enlarged `"11 tools"`, section headers, and tile subtitles from 16 px (`f_xs`) to 20 px (`f_sm`).
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `plugins/`, `avocado/hal/avocado_hal.h`, `avocado/engine/plugins/plugin_manager.cc`, `avocado/engine/transfer/web_drop_server.cc`, `avocado/ui/`, `firmware/overlay/main/`, `firmware/tools/build_firmware.sh`, `tests/ui/test_app_refresh.cc`

## [v0.8.47] — 2026-12-29
- **Agent / Author**: Antigravity AI
- **Title**: Fix ESP32-S31 Wi-Fi connection failures, WPA3/PMF config, and saved credential retries
- **Summary**:
  - Updated `EspHal::connect_wifi()` in `firmware/overlay/main/hal/esp_hal_radio.cc` and patched `WifiStation` (`ConnectDirect`, `ApplyApSelection`) in `firmware/tools/apply_overlay.py` to avoid tearing down and double-scanning the Wi-Fi driver, configure `pmf_cfg.capable = true`, `WPA3_SAE_PWE_BOTH`, and `WIFI_AUTH_WPA_PSK`/`OPEN` thresholds, and connect directly within an 18 s window with early exit on exhausted retries.
  - Updated `EspHal::scan_wifi()` to skip scans cleanly when `WifiStation::IsLpPaused()` is active and free AP scan records immediately after reading.
  - Deferred `AddAuth()` credential persistence until after a successful Wi-Fi connection and added `wifi_last_failed_saved_ssid_` tracking in `avocado_app.h`, `transfer_async.cc`, and `settings_network.cc` so a failed saved password prompts the user to re-enter it on retry.
  - Extended `tests/firmware/test_apply_overlay.py` and `tests/ui/test_app_refresh.cc` to cover the Wi-Fi HAL patches and failed saved-credential fallback behavior.

## [v0.8.46] — 2026-12-29
- **Agent / Author**: Antigravity AI
- **Summary**: Fixed ESP32-S31 boot loop (`PMIC stage=sy_probe err=0x105`) caused by keeping `P14` (`CFG_PIN_BT_PA_PWR` / `VOUT`) off at boot.
- **Root Cause**: `P14` feeds the switched `VOUT` power rail supplying the e-paper PMIC (`SY7636A` / `TPS65185`) as well as the BT/audio peripheral. Clearing `CFG_PIN_BT_PA_PWR` in `epd_board_adapter.c` at boot left the PMIC unpowered during `detect_panel_pmic()`, triggering 3 failed I2C probes (`ESP_ERR_NOT_FOUND`) and rebooting.
- **Changes**:
  - Kept `CFG_PIN_BT_PA_PWR` enabled in `epd_board_adapter.c` at boot (`CFG_PIN_TP_RST | CFG_PIN_BT_PA_PWR`) while retaining dynamic `P14` cut/restore during standby light sleep in `avocado_s31_standby_sleep_once()`.
  - Guarded `epd_board_adapter_bt_rail_set(true)` calls with `epd_board_adapter_bt_rail_is_on()` to avoid unnecessary 80 ms delays when `P14` is already energized.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `firmware/tools/apply_overlay.py`, `firmware/overlay/main/boards/metalio-e-ink4-plus/metalio_e_ink4_plus_board.cc`, `firmware/overlay/main/hal/esp_hal_radio.cc`

## [v0.8.45] — 2026-12-29
- **Agent / Author**: Antigravity AI
- **Summary**: Fixed overnight battery drain (deep sleep & peripheral power gating), cut ESP32-S31 firmware footprint, closed sync/OTA security gaps, and separated low-pressure Android companion sync.
- **Changes**:
  - **Power & Sleep**: Enabled 60-min `poweroff_timeout_min` default with `esp_deep_sleep_start()` floor, expanded standby light-sleep slices to 1h (`3600000 ms`), powered external BT/PA rail `P14` only on active demand (`AvocadoIsBlePagerActive`), gated `touch_feed_task` on `s_irq_sem` during paused sampling, suspended CX25601N charger VREG monitoring across standby cycles, skipped unnecessary SD remount during sleep power-off, prioritized PCF8563 RTC alarm checks before GPIO EXT1 wakeup, and raised face-down polling interval to `750 ms`.
  - **Firmware Size & Deduplication**: Disabled C++ exceptions (`-fno-exceptions`) with balanced-brace `try/catch` stripping in staged third-party C++ sources, trimmed unused Montserrat fallback bitmap sizes (`_16/_24/_28`), stripped `bt_chip_ota.cc`, unified UTF-8/script shaping helpers into `avocado_utf8.h`, eliminated duplicate `ZipReader::read_entry` string copies, and optimized `library_model.cc` query lowering.
  - **Security & Robustness**: Migrated firmware secrets (`wifi_pass`, `kosync_pass`, `gdrive_refresh_token`, `paired_devices`) to NVS (`avocado_sec`) on ESP32-S31 (config `v4`), removed Android CLEARTEXT secret fallback, added streaming SHA-256 verification on `/api/ota` and `/api/plugins/install`, enforced live 6-digit PIN checks on `/api/pair`, switched `/api/logs` to tail-seek reads, rejected `?token=` on `/api/*`, added per-IPv4 backoff, and enforced HTTPS for non-LAN hosts in Companion clients.
  - **Low-Pressure Separated Sync & UX**: Added RAM-only `GET /api/sync/state`, `?book=` single-book `/api/clippings` filter, atomic `/api/fs/move` (with `409 Conflict` collision protection) & `/api/fs/delete` for books, canonical `.pos` path precedence + legacy cleanup, `BookEntity` & `CategoryDao` DB sync optimizations, bounded ZIP OPF parsing (`EpubOpfHelper`), downsampled reader images (`RGB_565` / `maxDim=1600`) with cache cleanup, and `derivedStateOf` reader scroll tracking.
- **Files Modified**: `VERSION`, `avocado/core/*`, `avocado/engine/*`, `avocado/hal/avocado_hal.h`, `avocado/ui/*`, `firmware/*`, `companion/app/src/main/java/com/avocado/companion/*`, `tests/*`

## [v0.8.44] — 2026-12-28
- **Agent / Author**: Antigravity AI
- **Summary**: Fixed the Highlights screen Delete button doing nothing on saved highlights.
- **Root Cause**:
  1. `GlobalHighlight` did not track the originating `.pos` file path (`pos_path`), and `refresh_highlights_cache()` ran before `library_index_.load()` on fresh boots, causing `remove_highlight_match()` to fail or write to a mismatched hash when `.pos` entries had empty/legacy paths.
  2. In `highlights_sync_screen.cc`, the `44x44` delete `lv_button` sat inside a nested `lv_button` card without refreshing `all_highlights_` indices on erase.
- **Changes**:
  - Added `pos_path` to `GlobalHighlight` (`book_progress.{h,cc}`) and updated `BookProgressStore::remove_highlight_match()` + `save_to_path()` to update the originating `.pos` file and `summary_cache_` atomically even when `book_path` is empty or legacy-hashed.
  - Loaded `library_index_.load()` if empty inside `refresh_highlights_cache()` (`apps_menu_screen.cc`).
  - Converted highlight cards in `highlights_sync_screen.cc` to clickable `lv_obj_create`, enlarged & foregrounded the `52x52` Trash button, passed `item.pos_path`, and called `refresh_highlights_cache()` + `show_screen(ScreenId::HighlightsApp, -1, false)`.
  - Added real LVGL pointer click test `highlights_app_delete_button_touch` in `tests/ui/test_app_refresh.cc`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/engine/epub/book_progress.{h,cc}`, `avocado/ui/apps/{apps_menu_screen,highlights_sync_screen}.cc`, `avocado/ui/avocado_app.h`, `tests/ui/test_app_refresh.cc`.
- **Verification**: `make -j$(nproc) test`, `make -j$(nproc) test-asan`, `./firmware/tools/build_firmware.sh`, ESP32-S31 hardware flash, and GitHub release `v0.8.44`.

---

## [v0.8.43] — 2026-12-28
- **Agent / Author**: Antigravity AI
- **Summary**: Fixed Open Wi-Fi Settings navigation from Same-Wi-Fi Drop, added distinct status bar icons for Wi-Fi Off / On-Disconnected / Connected, and fixed remembered Wi-Fi networks prompting for passwords.
- **Root Cause**:
  1. Clicking "Open Wi-Fi Settings" inside Same-Wi-Fi Drop called generic `show_screen(SettingsDetail, 3)`, which triggered `stop_transfer_services_async()` ("Stopping Transfer...") and turned Wi-Fi off while dropping `settings_detail = 3`.
  2. Global Chrome, Reader status bar, QuickBar, and Wi-Fi Settings checked only `hal_.wifi_enabled()`, hiding Wi-Fi Off vs On-Disconnected differences; `write_gz_asset_if_missing()` also skipped updating `avocado_icons.ttf` on SD when new glyphs were bundled.
  3. `settings_network.cc` checked only single `cfg_.wifi_ssid`, ignoring multi-SSID credentials stored in CloudZao `SsidManager`, and `EspHal::forget_wifi()` never removed entries from `SsidManager`.
- **Changes**:
  - **Firmware UI & Navigation**: Added `open_wifi_settings_from_transfer()`, preserved Wi-Fi radio state, restored Same-Wi-Fi Drop (`transfer_mode_ = 2`) on Back via `transfer_resume_wifi_mode2_`, and fixed `stop_transfer_services_async()` to preserve `return_detail`.
  - **Icons & Status Indicators**: Subsetted `wifi-low` (`U+E5F8`) into `assets/icons/avocado_icons.ttf` + `ICON_WIFI_LOW`, updated `write_gz_asset_if_missing()` with gzip ISIZE mismatch replacement, updated status bar / Reader status / QuickBar / Wi-Fi Settings to render `ICON_WIFI_OFF` (Off), `ICON_WIFI_LOW` (On, Disconnected), `ICON_WIFI` (Connected), and `ICON_RADIO` (Hotspot), plus live refresh on connect/disconnect.
  - **Saved Wi-Fi Multi-SSID Support**: Added `Hal::saved_wifi_ssids()` & `Hal::connect_saved_wifi()` wired to `SsidManager::GetInstance()` (`EspHal::forget_wifi` calls `RemoveSsid`), connected remembered SSIDs directly without password keyboard, and added a row `Forget` pill for saved networks.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `assets/icons/avocado_icons.ttf`, `avocado/ui/theme/avocado_icons.h`, `avocado/hal/avocado_hal.h`, `avocado/ui/{avocado_app.h,avocado_app_types.h}`, `avocado/ui/app/{app_fonts_chrome,app_navigation}.cc`, `avocado/ui/transfer/{companion_api,transfer_async,transfer_screen}.cc`, `avocado/ui/settings/settings_network.cc`, `avocado/ui/reader/reader_screen.cc`, `avocado/ui/quickbar/quickbar_overlay.cc`, `firmware/overlay/main/{app_main.cc,avocado_esp_hal.h,hal/esp_hal_internal.h,hal/esp_hal_radio.cc}`, `tests/ui/test_app_refresh.cc`.
- **Verification**: `make -j$(nproc) test`, `make -j$(nproc) test-asan`, `./firmware/tools/build_firmware.sh`, ESP32-S31 hardware flash, and GitHub release `v0.8.43`.

---

## [v0.8.42] — 2026-12-28
- **Agent / Author**: Antigravity AI (v5 Cooperative Stop Transfer, Staged Priority Delta Sync & Full Audit Hardening #1–#20)
- **Summary**: Fixed Stop Transfer & Turn Wi-Fi Off UI hangs, replaced heavy library syncs with RAM FNV-1a fingerprints + compact TSV HashMap diffing on Android, removed Coil cover burst storms, hardened concurrency/battery/atomicity across 20 audit findings, redesigned the Android Folio adaptive/monochrome icon, and added the mandatory ESP32-S31 low-power feasibility gate to `AGENTS.md`.
- **Root Cause**:
  1. `stop_transfer_services()` held/waited behind synchronous SD scans, blocked on `WebDropServer::stop()` `recv` timeouts, left `WaitForConnected(12000)` uncancelled, and had a self-deadlock on `companion_mu_` inside `process_incoming_transfers_tick()`.
  2. `MainViewModel.coverUrlForBook()` fed live `/api/book/cover` URLs straight to Coil on scrolling grids, while missing-manifest/error fallbacks could prune Room or ignore `clipSig`.
- **Changes**:
  - **Firmware (`avocado/` + `firmware/overlay/`)**: Cooperative `WebDropServer::request_stop()` / `!running_` aborts in `accept()`, headers, `send_all()`, `read_body_with_deadline()`, and `/api/ota`; unconditional `web_drop_.stop()`; `stop_transfer_services_async()` & `Hal::cancel_wifi_connect()` with `200 ms` `connect_wifi()` slices and `wifi_mu_`; isolated `cfg_snap_mu_` for non-blocking key presses & pairing; RAM `books_sig`/`state_sig`/`clip_sig` digests + `hl_sig` + compact `GET /api/sync/manifest`; atomic `book_meta.tsv` writes; deferred `My Clippings.txt` export; async `reader_run_kosync()`; relaxed `suggested_idle_ms()` (`80 ms` jobs, `250 ms` audio, gated 500 ms IP poll); unified `fnv1a_64` & `apply_incoming_cfg_batch()`.
  - **Android (`companion/`)**: Removed ESP32 live cover URLs from `coverUrlForBook()`; Stage 0 instant connect + cancellable Priority 1–3 sync (`syncStagedPriorityDelta` + opt-in throttled `syncPriorityCoversAndEpubs`) with non-blocking **Stop Sync** bar & **Light Background Sync** toggle; safe fallback pruning & `401`/`429` handling; O(N) `HashMap` manifest diff without hash-collision theft; unified EPUB2/EPUB3 OTG cover matcher; single-pass SAF `catalog.tsv` + batched Room transactions (`deleteByRelPaths`); redesigned Folio Ink adaptive/monochrome launcher icons.
  - **Docs (`AGENTS.md`, `companion/AGENTS.md`)**: Added Section 2.0 Mandatory ESP32-S31 Low-Power & Performance Feasibility Gate.
- **Files Modified**: `VERSION`, `AGENTS.md`, `companion/AGENTS.md`, `avocado/hal/avocado_hal.h`, `avocado/core/avocado_util.h`, `avocado/engine/epub/book_progress.{h,cc}`, `avocado/engine/transfer/web_drop_server.{h,cc}`, `avocado/ui/{avocado_app.h,avocado_app_types.h}`, `avocado/ui/app/{app_core,app_navigation}.cc`, `avocado/ui/library/library_sheet.cc`, `avocado/ui/reader/{reader_engine,reader_modals}.cc`, `avocado/ui/transfer/{companion_api,transfer_screen,gdrive_ui}.cc`, `firmware/overlay/main/{avocado_esp_hal.h,hal/esp_hal_radio.cc}`, `companion/app/src/...`, `tests/...`.
- **Verification**: `make -j$(nproc) test`, `make -j$(nproc) test-asan`, `./gradlew testDebugUnitTest assembleDebug --no-daemon`, `./firmware/tools/build_firmware.sh`, APK install & hardware flash, and GitHub release `v0.8.42`.

---

## [v0.8.39] — 2026-12-28
- **Agent / Author**: Antigravity AI (Fast Wakeup, TouchLock Bezel Fix, Companion E-Book Reader & Cross-Sync)
- **Summary**: Accelerated sleep wakeup, kept bottom capacitive bezel buttons working while Touch Lock is enabled, added an offline EPUB/TXT reader + bidirectional cross-sync in the companion app & firmware, and redesigned the Library top bar.
- **Root Cause**:
  1. `EspHal::set_touch_locked(true)` called `touch_input_set_hibernate(true)`, putting the FT6336U controller to sleep and disabling `BezelPrev`/`BezelHome`/`BezelNext` below the screen.
  2. `EspHal::exit_sleep()` blocked the UI thread for `310 ms` inside `epd_board_adapter_tp_reset()`, waited an extra `30 ms` in `avocado_s31_standby_sleep_once()`, ran `SdEnsureAppLayout()` on every remount, and re-probed ~25 SD font paths on every wake.
- **Changes**:
  - Implemented `TouchLockSet`/`TouchLockIsOn` in `lv_adapter_epdiy_touch.cc` and switched `EspHal::set_touch_locked()` to gate only screen touch/swipes while leaving bottom capacitive bezel buttons active.
  - Made FT6336U wake reset asynchronous (`touch_wake_task`) so EPD wakeup refresh starts immediately in parallel, removed the extra `30 ms` delay and remount `SdEnsureAppLayout()` re-check in `apply_overlay.py`, and cached resolved font paths in `AvocadoApp`.
  - Extended firmware companion APIs (`/api/library` returning `chapter_idx`/`page_idx`, `/api/sync/progress` with `reading_seconds`/`finished`/`force`, new `POST /api/clippings/add`, and live open-book progress reload).
  - Upgraded `companion/` (`AppDatabase` v2, `EpubReaderEngine.kt`, `ReaderScreen.kt`, `BookSyncRepository.kt`, `DeviceTransport.kt`, `LibraryScreen.kt`, `BookDetailScreen.kt`) with offline EPUB/TXT reading, highlights/notes, queued offline book/progress/clipping sync, and a compact Folio Library top bar with collapsible search.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `firmware/tools/apply_overlay.py`, `firmware/overlay/main/hal/esp_hal_display.cc`, `firmware/overlay/main/hal/esp_hal_system.cc`, `firmware/overlay/main/ui/common/drawing/adapter/epdiy/lv_adapter_epdiy_touch.cc`, `avocado/ui/avocado_app.h`, `avocado/ui/app/app_fonts_chrome.cc`, `avocado/engine/epub/book_progress.{h,cc}`, `avocado/ui/transfer/companion_api.cc`, `tests/epub/test_epub_book.cc`, `companion/*`.
- **Verification**: `make -j$(nproc) test`, `make test-asan`, `./gradlew testDebugUnitTest assembleDebug assembleRelease`, `./firmware/tools/build_firmware.sh`, device flash & ADB APK install.

## [v0.8.38] — 2026-12-28
- **Agent / Author**: Antigravity AI (Standby Wake Fix, Folio Companion UI Redesign & Unified Versioning)
- **Summary**: Fixed the long-standby wake failure requiring a forced power-button restart, completed the Folio editorial UI redesign across all companion screens, and aligned Android APK versioning with `VERSION`.
- **Root Cause**:
  1. `poweroff_timeout_min` defaulted to 60 min and `EspHal::power_off()` invoked `PowerPolicy::RequestPowerOff()` -> `LvAdapterEpdiy::ShowPoweredOffScreen()`, which disabled all `lv_indev_t` input devices before timing out/rolling back or cutting power; additionally `avocado_s31_standby_sleep_once()` missed `ESP_ERR_SLEEP_REJECT` button presses when GPIO2 went low during sleep entry.
- **Changes**:
  - Set default `poweroff_timeout_min = 0` in `avocado_config.h` (stays in microamp light-sleep standby so a single press wakes immediately); updated `EspHal::power_off()` to cut hardware rails directly via `power_hw_prepare_power_off()` + `power_hw_power_off_pulse()`, and updated `avocado_s31_standby_sleep_once()` in `apply_overlay.py` to read `epd_board_adapter_ioexp_read_port(1)` and `IO_EXPANDER_INT_GPIO` so wake keys are never dropped.
  - Resolved 11 post-release wake & performance audit findings: added `Hal::drain_wakeup_keys()` + 1.2s `hal_.millis()` re-sleep guard in `app_navigation.cc` (fixes immediate re-sleep after wake), real `::stat()` `mtime` in `request_open_book()`, single `::stat()` per entry in `avocado_paths.cc`, RAM-only `get_summary()` in `stats_screen.cc` and `library_model.cc` Folders root, `ZipReader::read_entry_prefix()` 4 KB image header probe, zero-alloc `stardict_cmp_sv()`, single-pass audiobook cover scan, reduced idle polling in `suggested_idle_ms()`, single-word glyph reuse in `shaping_label.cc`, and `std::move` / vector hoisting in `page_renderer.cc` + `page_renderer_blit.cc`.
  - Fixed post-wake immediate re-sleep root cause on SC7A20H hardware: live telemetry showed flat face-up reading `z = -1002 mg`, so `EspHal::poll_face_down()` checking `(z < -750)` triggered `"Face-down detected -> entering Sleep"` 1.6 s after every face-up boot/wake (past the 1.2 s `SleepWake` guard). Corrected `poll_face_down()` threshold to `(z > 750)` and added a 2.5 s post-wake grace window in `AvocadoApp::tick()`.
  - Completed Folio UI redesign across `MainActivity.kt`, `LibraryScreen.kt`, `LibraryDialogs.kt`, `BookDetailScreen.kt`, `BookEditDialog.kt`, `ClippingsScreen.kt`, `StatsScreen.kt`, `DeviceScreen.kt`, `DeviceWorkspaces.kt`, and `DeviceMediaSheets.kt` (removed legacy `AvocadoTheme.kt`).
  - Wired `companion/app/build.gradle.kts` and `.github/workflows/release.yml` to read `VERSION` (`0.8.38`, `versionCode = 838`) and produce `avocado-companion-v0.8.38-*.apk`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/core/avocado_config.h`, `avocado/ui/app/app_core.cc`, `firmware/overlay/main/hal/esp_hal_display.cc`, `firmware/overlay/main/hal/esp_hal_system.cc`, `firmware/tools/apply_overlay.py`, `companion/app/build.gradle.kts`, `.github/workflows/release.yml`, `companion/app/src/main/java/com/avocado/companion/MainActivity.kt`, `companion/app/src/main/java/com/avocado/companion/ui/screens/*`.
- **Verification**: `make -j$(nproc) test`, `make test-asan`, `./firmware/tools/build_firmware.sh`, `./gradlew testDebugUnitTest assembleDebug assembleRelease`.

## [v0.8.37] — 2026-12-28
- **Agent / Author**: Antigravity AI (Quick Controls 4×3, Touch Lock, SD-Card Plugins, Companion Audit & GitHub Wi-Fi OTA)
- **Summary**: Expanded Quick Controls to a 4×3 grid (moving Settings out of the header), added button-hold Touch Lock (`KeyAction::TouchLock`), moved Calculator out of firmware into a GitHub-installable RISC-V ELF SD plugin, added GitHub Release Wi-Fi OTA, and integrated `companion/` with full firmware API alignment.
- **Changes**:
  - Updated `quickbar_overlay.cc`: removed Settings button from beside `Close` and expanded grid to 4×3 (`Touch Lock`, `Auto-Rotate`, `Apps`, `Settings`).
  - Added `KeyAction::TouchLock` (default Long `Boot`), `Hal::set_touch_locked()` (`touch_input_set_hibernate` on ESP32-S31, pointer gate in `main_sim.cc`), status bar lock icon, and auto-unlock on `Sleep` wake.
  - Stripped built-in Calculator from `flashcards_calc_screen.cc` and `apps_menu_screen.cc`; added `PluginManager` (`avocado/engine/plugins/`), `avocado_plugin_api.h`, `esp_hal_plugin.cc` (`elf_loader`), standalone `plugins/calculator/`, `GET/POST /api/plugins/*` in `companion_api.cc`, and `/api/plugins` prefix routing in `web_drop_server.cc`.
  - Added `Check GitHub Wi-Fi Update` in `settings_system.cc` and `.github/workflows/release.yml` for `fiamanillah/avocado-os`.
  - Moved `avocado-companion` into `companion/` and resolved 10 companion audit findings + 19 full-stack performance, security & E2E audit fixes: `X-Avocado-Token` pairing header & `401` handling across Coil/discovery (`AvocadoApp.kt`, `DeviceDiscovery.kt`, `DeviceTransport.kt`, `MainViewModel.kt`, `DeviceScreen.kt`), path-traversal & header-injection hardening + 5-attempt PIN lockout (`companion_api.cc`, `web_drop_server.cc`, `web_drop_validation.cc`), `8 MiB` ESP32 ZIP limit (`zip_reader.cc`), `hal_.close_plugin()` on font swap (`app_fonts_chrome.cc`), deferred EPD-idle Wi-Fi off (`app_core.cc`), zero-disk-read `BookProgressStore` summary cache (`book_progress.{h,cc}`), binary-search `PageRenderer::find_page_for_para()`, USB OTG subfolder `.pos` hash parity, atomic SAF writes, single-pass EPUB metadata+cover & batched `book_meta.tsv` writes, `face_down_sleep` sync, `android:allowBackup="false"`, `proguard-rules.pro`, and APK publishing in `.github/workflows/release.yml`.
- **Files Modified**: `quickbar_overlay.cc`, `key_bindings.{h,cc}`, `avocado_hal.h`, `avocado_plugin_api.h`, `avocado_paths.{h,cc}`, `plugin_manager.{h,cc}`, `esp_hal_display.cc`, `esp_hal_system.cc`, `esp_hal_plugin.cc`, `apply_overlay.py`, `sdkconfig.avocado`, `avocado_sources.cmake`, `Makefile`, `avocado_app.h`, `app_navigation.cc`, `app_fonts_chrome.cc`, `apps_menu_screen.cc`, `flashcards_calc_screen.cc`, `web_drop_server.cc`, `companion_api.cc`, `settings_system.cc`, `main_sim.cc`, `plugins/calculator/*`, `.github/workflows/release.yml`, `.gitignore`, `tests/ui/test_app_refresh.cc`, `companion/*`.
- **Verification**: `make -j$(nproc) test`, `make test-asan`, `./firmware/tools/build_firmware.sh`, `./gradlew testDebugUnitTest`.

## [v0.8.36] — 2026-12-28
- **Agent / Author**: Antigravity AI (Face-down auto-sleep & instant USB eject feedback)
- **Summary**: Added SC7A20H face-down auto-sleep (with `Settings -> Power & Battery` toggle) to lock touch/bezel keys in pockets, and immediate loading-screen feedback when turning off USB Drive Mode.
- **Root Cause**:
  1. Putting the device face-down or into a pocket while awake left `FT6336U` touch and capacitive bezel keys active, causing accidental clicks and resetting the standby idle timer.
  2. Turning off USB Drive Mode ran `enable_usb_msc(false)` (TinyUSB/FatFS remount + library re-scan) synchronously inside `LV_EVENT_CLICKED`, blocking LVGL with no visual feedback.
- **Changes**:
  - Added `Hal::set_face_down_sleep()` / `Hal::poll_face_down()` and `EspHal` implementation using `SC7A20H` Z-axis (`z < -750`, `|x| < 450`, `|y| < 450`) at 200 ms low-rate tracking only while awake; powered down in `Sleep` via `Accelerometer_ReleaseIntLine()`.
  - Added `DeviceConfig::face_down_sleep` (persisted in `device_config.json`), 1.2 s debounced trigger in `AvocadoApp::tick()` (gated on `!hal_.epd_busy()`), wake-debounce reset, and `Face-Down Auto-Sleep` toggle row in `Settings -> Power & Battery`.
  - Added `AvocadoApp::eject_usb_msc_async()` using `show_loading_screen()` and wired both USB Drive Mode UI screens (`transfer_screen.cc`, `settings_keys_owner.cc`) to show `"Ejecting USB Drive…"` immediately before running `enable_usb_msc(false)`.
  - Added unit tests in `tests/core/test_config_keys.cc` and `tests/ui/test_app_refresh.cc`.
- **Files Modified**: `avocado/hal/avocado_hal.h`, `firmware/overlay/main/avocado_esp_hal.h`, `firmware/overlay/main/hal/esp_hal_display.cc`, `firmware/overlay/main/hal/esp_hal_http_ota.cc`, `avocado/core/avocado_config.h`, `avocado/core/avocado_config.cc`, `avocado/ui/avocado_app.h`, `avocado/ui/app/app_core.cc`, `avocado/ui/app/app_navigation.cc`, `avocado/ui/app/app_system.cc`, `avocado/ui/settings/settings_system.cc`, `avocado/ui/settings/settings_keys_owner.cc`, `avocado/ui/transfer/transfer_screen.cc`, `tests/core/test_config_keys.cc`, `tests/ui/test_app_refresh.cc`, `CHANGELOG.md`
- **Verification**: `make -j$(nproc) test`, `make test-asan`, and `./firmware/tools/build_firmware.sh`.

## [v0.8.35] — 2026-12-28
- **Agent / Author**: Antigravity AI (Anti-crack / pop audio playback overhaul)
- **Summary**: Eliminated crackling, popping, and stuttering during audiobook and music playback on both the onboard speaker and Bluetooth audio TX.
- **Root Cause**:
  1. `avocado_audio` FreeRTOS TX task ran at priority `5`, lower than `lv_epdiy_tick` (`7`) and `vibe_output` (`12`), while `BTAudioCodec` only allocated `4` I2S DMA descriptors (`60 ms` @ 16 kHz); any LVGL/EPUB/SD burst preempted audio and underflowed DMA (`auto_clear_after_cb = true` zero-cut pops).
  2. `audio_tx_loop()` slept blindly via `vTaskDelay(15)` (up to 20 ms at 100 Hz tick rate) with no `xTaskNotifyGive` wakeup, extracted unaligned `1024`-sample chunks, and started DMA immediately before buffering `120 ms` headroom, while pausing/underrunning hard-cut non-zero waveforms to zero without ramping.
  3. `audio_queue_pcm()` box-filtered across finite chunks without carrying input history across chunk boundaries (creating periodic edge discontinuities and aliasing grit on 44.1/48 kHz music) and truncated output instead of rounding; `AudiobookPlayer::tick()` only buffered `1.2 s` without `setvbuf` stdio buffering.
  4. `BTAudioCodec::Write()` drove full `65536` digital scale (`0 dBFS`) into the Class-D PA / BT DAC at `100%` volume, `AudioCodec::SetOutputVolume()` wrote NVS flash even on unchanged volume, and `CONFIG_I2S_ISR_IRAM_SAFE` was disabled.
- **Changes**:
  - Raised `avocado_audio` priority (`5 -> 18`), doubled `kMaxPcmFifoSamples` (`32768 -> 65536`, `~4.1 s`), pre-primed `120 ms` (`1920` frames) before DMA start, aligned TX chunks to `240`-frame DMA blocks (`960` normal), switched waits to instant `ulTaskNotifyTake`/`xTaskNotifyGive`, and added `6 ms` (`96`-sample) fade-in & fade-out zero-ramps on start/resume/seek/pause/underrun (`esp_hal_audio.cc`, `avocado_esp_hal.h`, `esp_hal_internal.h`).
  - Replaced `audio_queue_pcm()` box filter with continuous cross-chunk carry 16-tap x 64-phase Hann-windowed sinc downsampler (`0.9x` Nyquist cutoff) and `std::lround()` rounding (`esp_hal_audio.cc`).
  - Added `32 KB` stdio `setvbuf` buffering and raised `kTargetQueuedMs` (`1200 -> 2200 ms`, up to `16` refills/tick) in `AudiobookPlayer` (`audiobook_player.cc`).
  - Patched `bt_audio_codec.cc` (`kBtDmaDescNum = 8`, `-1.5 dB` ceiling `55100`) and `audio_codec.cc` (skip duplicate NVS writes) in `apply_overlay.py`, and enabled `CONFIG_I2S_ISR_IRAM_SAFE=y` in `sdkconfig.avocado`.
- **Files Modified**: `avocado/engine/audio/audiobook_player.cc`, `firmware/overlay/main/avocado_esp_hal.h`, `firmware/overlay/main/hal/esp_hal_internal.h`, `firmware/overlay/main/hal/esp_hal_audio.cc`, `firmware/tools/apply_overlay.py`, `firmware/sdkconfig.avocado`, `tests/firmware/test_apply_overlay.py`, `tests/audio/test_stardict_audio.cc`, `VERSION`, `avocado/hal/avocado_hal.h`, `CHANGELOG.md`
- **Verification**: `test_apply_overlay.py`, `make test`, `make test-asan`, ESP-IDF firmware build & flash to `/dev/ttyACM0`.

## [v0.8.34] — 2026-12-27
- **Agent / Author**: Antigravity AI (Reader-exit text ghosting fix & per-band black equalization)
- **Summary**: Fixed lingering Reader text shadows etched onto dark Home book covers when exiting a book (such as holding Bezel Home), reset active reading timer cleanly when opening a book, and added regression tests.
- **Root Cause**:
  1. `epd_spatial_build()` in `spatial_wipe.h` zeroed `band_lut[0]` (`0 -> 0` pure-black transitions), suppressing black-to-black conditioning during 85 Hz wave transitions while neighboring `15 -> 0` cover pixels pulsed black — leaving old black Reader letters lighter gray inside dark covers.
  2. Exiting `ScreenId::Reader` directly to `Home` (while `one_flash_nav = false` and `ui_wave_anim = true`) stayed on trimmed `GL16` without a full-gamut `GC16` clear over partial-DU Reader pixels; additionally `complete_waveform` skipped `&MY_WAVEFORM` when `profile >= 2` (`Fast`).
- **Changes**:
  - Updated `spatial_wipe.h` (`apply_overlay.py`) to equalize pure-black targets (`to == 0`) per band using the white→black pulse (`band_lut[15]`) while skipping `g = 1..15 -> g`.
  - Added `force_full_wf` in `epd_refresh.cc` (`apply_overlay.py`) so explicit `full_gc` clears always run full 48-phase `&MY_WAVEFORM` `MODE_GC16` across all profiles.
  - Updated `AvocadoApp::show_screen()` (`app_navigation.cc`) to trigger `full_gc = true` automatically when leaving `ScreenId::Reader` to another awake UI screen, and to initialize `reader_last_turn_ms_` when entering `Reader`.
  - Added assertions in `tests/firmware/test_apply_overlay.py` and `tests/ui/test_app_refresh.cc`, and bumped version to `0.8.34`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/ui/app/app_navigation.cc`, `firmware/tools/apply_overlay.py`, `tests/firmware/test_apply_overlay.py`, `tests/ui/test_app_refresh.cc`
- **Verification**: `test_apply_overlay.py`, all 13 host unit test suites (`make test` + `make test-asan`), headless simulator smoke test, ESP32-S31 firmware build, and live `/dev/ttyACM0` flash + serial boot check.

---

## [v0.8.33] — 2026-12-27
- **Agent / Author**: Antigravity AI (`/ponytail` true 1-pass 85 Hz Kindle-style edge-to-edge swipe wave)
- **Summary**: Replaced the 2-step `RunShortWave` freeze-then-pop with a true **1-pass 85 Hz 12-band hardware continuous edge-to-edge swipe** (`MODE_SPATIAL_WIPE_GL` in `spatial_wipe.h` / `render.c` / `epd_refresh.cc`, freeing the remaining `416 KB` `effect_fb` PSRAM) with zero white-flash eraser prefix and unchanged-pixel skip, and flashed `v0.8.33` to `/dev/ttyACM0`.
- **Changes**:
  - **1-Pass 85 Hz Continuous Swipe (`apply_overlay.py`, `spatial_wipe.h`, `render.c`, `epd_refresh.cc`)**:
    - Restored per-band hardware scan hooks (`spatial_wipe.h`, `render_context.{h,c}`, `render_lcd.c`, `render.c`) upgraded from `10` to **`12` narrow strips** (`~57 px` wide, `11.76 ms` stagger between strips = 85 FPS rolling wave edge-to-edge across `Right -> Left` on Next/Forward and `Left -> Right` on Prev/Back via `EpdWipeOrient`).
    - Kept `my_waveform_wipe_*` deleted (ZERO bright white-flash erase prefix); directly staggered **`my_waveform_fast_du()` (`14 + 11 = 25` phases = `~294 ms` total for B&W reader pages)** and **`my_waveform_fast()` (`37 + 11 = 48` phases for 16-level GL16 UI)** in **one continuous pass**.
    - Skips ALL unchanged pixels (`for (g = 0..15) band_lut[g * 17] = 0`) so white backgrounds and static icons/frames stay unpulsed, saving power.
    - Deleted `RunShortWave()` and `effect_fb` (`416 KB` PSRAM freed back, full ~842 KB PSRAM savings restored).
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `firmware/tools/apply_overlay.py`, `tests/firmware/test_apply_overlay.py`
- **Verification**: `test_apply_overlay.py`, all 13 host unit test suites + ASan (`make test` + `make test-asan`), headless simulator smoke test, ESP32-S31 firmware build (`Metalio-E-Ink4-Plus.bin`), and live `/dev/ttyACM0` flash + serial boot check.

---

## [v0.8.32] — 2026-12-27
- **Agent / Author**: Antigravity AI (`/ponytail` short low-power wave animation + global/reader toggles)
- **Summary**: Replaced the 52%/14-phase curtain with a small, crisp, ultra-low-power **8-phase (~94 ms) `28%` short directional wave** (`RunShortWave` via `my_waveform_short_du()`) with separate ON/OFF toggles for **Global UI** (`Short wave animation` in Display & Frontlight) and **Reader** (`Page turn wave` in Reader Display Sheet), plus byte-skip / LUT optimization, and flashed `v0.8.32` to `/dev/ttyACM0`.
- **Changes**:
  - **Config & Toggles (`avocado_config.{h,cc}`, `display_settings_screen.cc`, `reader_display_sheet.cc`)**: Added `ui_wave_anim` (default `true`) and `reader_wave_anim` (default `true`), serialized in `sys_config.json`, wired to in-place `On/Off` pill toggles in Display & Frontlight and Reader Display Sheet Tab 3.
  - **EPD Short Wave Optimization (`apply_overlay.py`, `epd_refresh.{h,cc}`, `esp_hal_display.cc`)**:
    - Beat 1 now uses the static **8-phase `my_waveform_short_du()` (~94 ms)** over a compact **28% leading-edge band** (`72%..100%` forward, `0..28%` back), saving ~43% Beat-1 pulse time/HV energy vs `14`-phase `fast_du` with zero extra waveform RAM.
    - Skips the wave automatically for tiny updates (`changed < 2.5%` of panel pixels), `Clear` profile, scrolling, and full clears.
    - Uses `0x00`/`0xFF` byte-skip + 16-entry `kSnapNib` LUT when `writes_gray` so pure black (`0`) and pure white (`15`) text/icons never double-flash in Beat 2.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/core/{avocado_config.h,avocado_config.cc}`, `avocado/hal/avocado_hal.h`, `avocado/ui/{app/app_navigation.cc,reader/reader_engine.cc,reader/reader_display_sheet.cc,display/display_settings_screen.cc}`, `firmware/overlay/main/{avocado_esp_hal.h,hal/esp_hal_display.cc}`, `firmware/tools/apply_overlay.py`, `tests/{firmware/test_apply_overlay.py,core/test_config_keys.cc,ui/test_app_refresh.cc}`
- **Verification**: `test_apply_overlay.py`, all 13 host unit tests + ASan (`make test` + `make test-asan`), headless simulator + PNG UI inspection, ESP32-S31 firmware build, and `/dev/ttyACM0` flash + live boot check.

---

## [v0.8.31] — 2026-12-27
- **Agent / Author**: Antigravity AI (All 8 audit fixes + 2-Beat Directional Curtain transition & Balanced waveform speedup)
- **Summary**: Fixed all 8 remaining codebase audit items across HAL audio/recorder, EPUB XHTML/CSS/XML parsers, Voice Recorder/StarDict, KoSync/Google Drive, Web Flasher, and Calculator; added a crisp zero-checkerboard 2-beat directional curtain transition with fast 14f DU / 37f GL16 Balanced waveforms; and flashed `v0.8.31` to `/dev/ttyACM0`.
- **Changes**:
  - **HAL Audio & Mic (`esp_hal_audio.cc`, `avocado_esp_hal.h`)**: Guarded `audio_task_` / `rec_task_` store/clear under mutex before semaphore signaling, stopped active TX & suppressed PA cleanly in `audio_rec_start()` / `audio_rec_stop()`, restored `HeadphonesTx` after mic capture if active prior, released codec hardware on failure paths, and preserved fractional resample phase when PCM ring fills.
  - **EPUB Parsers (`epub_xhtml.cc`, `epub_xml.cc`)**: Fixed HTML comment `<!-- a > b -->` leak, `<script>`/`<style>` `in_skip` `<` desync, self-closing block tag alignment bleed, `get_attr_sv` quoted-attribute `=` confusion, `@media` nested CSS brace parsing, and UTF-8 safe `extract_subjects()` 120-byte truncation.
  - **Audio / Dictionary (`voice_recorder.cc`, `stardict.cc`)**: Removed redundant `set_bt_audio_mode(Speaker)` before `audio_open()`, widened WAV chunk skip arithmetic with `uint64_t` overflow bounds, fixed truncated `.idx` EOF loop check (`buf_len - buf_pos <= prev_rem`), and corrected `stardict_cmp` docstring.
  - **KoSync / Google Drive (`kosync.cc`, `gdrive_client.{h,cc}`)**: Stripped CRLF before empty username validation, sanitized non-finite percentages, cleared `out` & validated response fields in `pull_progress()`, removed dead `GDriveDeviceAuth` / `start_device_auth()`, unified Drive filename sanitization, URL-encoded `api_key`, added `nextPageToken` pagination, and rejected native Google Workspace MIME types in `download_file()`.
  - **Web Flasher (`web-flasher/src/installer.html`, `web-flasher/index.html`)**: Fixed `"full"` image classification (`data[0] !== 0xE9`), cleared stale `state.files` on manual file loads, added optional `resources`/`fonts` flashing in `"update"` mode, and enforced `manifest.json` role/address + SHA-256 verification in `autoLoadLocalBuild()`.
  - **Calculator (`flashcards_calc_screen.cc`)**: Cleared `calc_waiting_rhs_` on unary negate (`+/-`) so typing digits keeps the sign.
  - **Smooth Directional Screen & Page Turns (`apply_overlay.py`, `esp_hal_display.cc`)**: Re-enabled `my_waveform_fast_du()` (14f ~165 ms) and `my_waveform_fast()` (37f GL16 ~435 ms) on `Balanced` (`profile >= 1`), forwarded navigation/page-turn direction (`direction`), and added a zero-checkerboard `RunCurtainGlide()` Beat-1 leading 52% reveal (`165 ms`, `0`/`15` exact) followed seamlessly by Beat-2 full settle (`effect_source_fb` 426 KB PSRAM stays freed).
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/engine/{epub/epub_xhtml.cc,epub/epub_xml.cc,stardict/stardict.cc,audio/voice_recorder.cc,kosync/kosync.cc,transfer/gdrive_client.h,transfer/gdrive_client.cc}`, `avocado/ui/apps/flashcards_calc_screen.cc`, `firmware/overlay/main/{avocado_esp_hal.h,hal/esp_hal_audio.cc,hal/esp_hal_display.cc}`, `firmware/tools/apply_overlay.py`, `web-flasher/{src/installer.html,index.html}`, `tests/{epub/test_epub_book.cc,audio/test_stardict_audio.cc,net/test_kosync_gdrive.cc,firmware/test_apply_overlay.py}`
- **Verification**: All 13 host unit test suites (859 assertions) + AddressSanitizer/UBSan (`make test-asan`), `test_apply_overlay.py`, simulator visual inspection + headless smoke test, ESP32-S31 firmware build (`Metalio-E-Ink4-Plus.bin`), and live `/dev/ttyACM0` flash + serial boot check.

---

## [v0.8.30] — 2026-12-27
- **Agent / Author**: Antigravity AI (Fade removal, smooth touch haptics + Button/Touch toggles, audit fixes & full repo audit)
- **Summary**: Removed the Fade transition animation for crisp single-pass E-Ink refreshes (freeing ~842 KB PSRAM), fixed broken touchscreen click haptics (`LV_EVENT_PRESSED` `lv_event_get_param`), added separate **Button Haptics** & **Screen Click Haptics** toggles with in-place UI updates in `Keys & Haptics`, hardened config/Wi-Fi/BT/OTA/Recorder paths, and flashed `v0.8.30` to `/dev/ttyACM0`.
- **Root Cause (Missing Screen Touch Haptics & Gray Ghosting on UI)**:
  1. `app_fonts_chrome.cc` used `lv_event_get_target_obj(e)` inside an `lv_indev_add_event_cb` pointer listener instead of `lv_event_get_param(e)` (`indev_obj_act` in LVGL 9.5 `lv_indev.c`), reading the `lv_indev_t` struct instead of the touched widget, while `DisplayTickTask()` did not flush pending haptics after `lv_timer_handler()`.
  2. `Fade` clamped mid-transition pixels to grays `6–9` and routed `FadeSettle` `MODE_GL16` through the 30-phase `my_waveform_gray8()` table, producing visible checkerboard artifacts and UI ghosting.
- **Changes**:
  - **Animation-Free Single-Pass E-Ink (`apply_overlay.py`, `esp_hal_display.cc`, `reader_engine.cc`, `avocado_config.h`)**: Removed `EpdEffect::Fade`, `EpdComposeFadeFrame`, `FullRefreshBeforeFrame`, `Transition()`, and `effect_fb`/`effect_source_fb`/`ripple_columns` (~842 KB PSRAM freed). All refreshes run single-pass `MODE_DU` (`20f MY_WAVEFORM` Clear/Balanced, `14f` Fast), `MODE_GL16` (`48f MY_WAVEFORM` Clear/Balanced, `37f` Fast), or single-pass `MODE_GC16`.
  - **Smooth Screen Haptics & Separate Toggles (`avocado_config.{h,cc}`, `avocado_app.h`, `app_core.cc`, `app_fonts_chrome.cc`, `settings_keys_owner.cc`)**: Fixed `lv_event_get_param(e)` on `LV_EVENT_PRESSED`, added `button_haptics_enabled` + `touch_haptics_enabled` (propagating legacy `haptics_enabled`), added `AvocadoFlushPendingHaptic()` after `lv_timer_handler()`, gave `HapticSource::Touch` `Tap` a smooth lighter pulse (`35ms` Soft/Med, `50ms` Strong, 55 ms debounce), removed redundant button release taps (`library_screen.cc`, `audiobooks_screen.cc`, `reader_engine.cc`), and updated `Keys & Haptics` pills cleanly in place.
  - **Reliability & Audit Fixes (`avocado_config.cc`, `esp_hal_radio.cc`, `esp_hal_http_ota.cc`, `apps_menu_screen.cc`, `recorder_screen.cc`, `library_sheet.cc`)**: Added `fflush` + `fsync` + `.bak` fallback to `sys_config.json`; parsed `AT+BT:` before substring status checks, guarded `ensure_bt_audio_init()` with `std::call_once`, aborted `scan_bt_audio()` if mode 2 isn't ready, and released `ForegroundNetwork` power holds on Wi-Fi start/connect/forget failures; checked `esp_http_client_is_complete_data_received()` + `dl < total_u` and validated `esp_app_desc_t` before `esp_ota_begin()` erases flash; cached WAV durations in `refresh_recordings_list()`, blocked `"."` renames, and added ellipsizing on `recorder_status_`; removed `root_` style before `lv_style_reset(&st_flat_)` in `~AvocadoApp()`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/core/avocado_config.{h,cc}`, `avocado/ui/avocado_app.h`, `avocado/ui/app/{app_core.cc,app_fonts_chrome.cc}`, `avocado/ui/library/{library_screen.cc,library_sheet.cc}`, `avocado/ui/audiobook/audiobooks_screen.cc`, `avocado/ui/reader/reader_engine.cc`, `avocado/ui/apps/{apps_menu_screen.cc,flashcards_calc_screen.cc,recorder_screen.cc}`, `avocado/ui/transfer/gdrive_ui.cc`, `avocado/ui/settings/settings_keys_owner.cc`, `firmware/overlay/main/{avocado_esp_hal.h,hal/esp_hal_display.cc,hal/esp_hal_radio.cc,hal/esp_hal_http_ota.cc}`, `firmware/tools/apply_overlay.py`, `tests/{core/test_config_keys.cc,firmware/test_apply_overlay.py,ui/test_app_refresh.cc}`
- **Verification**: `python3 tests/firmware/test_apply_overlay.py` (`PASS`), `make -j$(nproc) test` & `make -j$(nproc) test-asan` (all 13 suites pass), `./build-sim/avocado-sim --headless-test` + visual PNG check (`keys_haptics_preview`, `home_preview`, `recorder_app_preview`), ESP32-S31 `build_firmware.sh` (`avocado-app-v0.8.30.bin` 3,630,016 bytes), flashed `0xd000` + `0x80000` on `/dev/ttyACM0`, verified `otadata` slot 0 `state=0x2` and clean 2s post-reset boot.

---

## [v0.8.29] — 2026-12-27
- **Agent / Author**: Antigravity AI (Items 1–14 reliability, responsiveness, power, cleanup, boot fix & verification pass)
- **Summary**: Fixed RTC/timezone reading stats corruption, sub-minute stats durability & `.bak` recovery, replaced spatial Wipe/GC16 navigation flashes with an 8-phase `short_du` Fade + fast settle, cut button/touch/UI latency, un-froze the minute-boundary clock, switched EPD phase pacing & storage/EPUB scanning off busy loops/UI thread, deduplicated 19 UI wrapper blocks (`-483` lines), added stats/overlay regression tests, and fixed a broken `apply_overlay.py` `old_tick_block` anchor that prevented `AvocadoOnDisplayTick()` from launching on boot.
- **Root Cause (Blank/Non-booting Screen after initial v0.8.29 flash)**:
  - In `firmware/tools/apply_overlay.py`, `old_tick_block` for patching `lv_adapter_epdiy.cc` mistakenly included `AvocadoFlushPendingHaptic()` inside the *search* pattern alongside upstream lines, and used a silent `if old_tick_block in txt:` guard. As a result, `AvocadoOnDisplayTick()` and `AvocadoFlushPendingHaptic()` were never injected into `LvAdapterEpdiy::Tick()`, leaving `AvocadoApp::init()`, screen rendering, and `esp_ota_mark_app_valid_cancel_rollback()` uncalled while FreeRTOS tasks stayed alive on a blank panel.
- **Changes**:
  - **Overlay boot injection fix**: Removed the two misplaced `AvocadoFlushPendingHaptic()` lines from `old_tick_block`, promoted `lv_adapter_epdiy.cc` overlay anchors (`DisplayTickTask`, `LV_EVENT_REFR_START`, `lv_indev_set_scroll_limit`, `AvocadoOnDisplayTick`) from silent `if ... in txt:` checks to strict `replace_req(...)`, and asserted `AvocadoOnDisplayTick();`, `AvocadoFlushPendingHaptic();`, and `drain_touch();` in `tests/firmware/test_apply_overlay.py`.
  - **Stats durability & clock safety (Items 1–2)**: Untrusted fallback RTC (`2026-12-20`) stays in system memory without writing PCF8563 or running `reconcile_clock_shift()`; guarded `reconcile_clock_shift()` against small TZ shifts (`<= 2d`) and date collisions; preserved sub-minute reading seconds via `# carry_sec=` across `save()`/`load()`, flushed partial seconds on close/sleep, switched `save()` to `fflush` + `fsync`, fixed `atomic_replace_file()` when `tmp == bak`, added `.bak` fallback recovery + explicit `load(true)` force reload.
  - **Low-power display & responsiveness (Items 3–6, 8, 13–14)**: Removed `UiAnimation` / `ReaderTurnAnimation` toggles, set `one_flash_nav = false`, stripped `spatial_wipe.h` & `my_waveform_wipe_*`, and implemented an 8-phase `my_waveform_short_du()` `Fade` dissolve + `my_waveform_fast_du()`/`my_waveform_gray8()` `FadeSettle`; raised `lv_epdiy_tick` priority to `7`, enabled immediate press-down dispatch when no Long/Double binding exists, fixed `BezelHome` index mapping (`BezelPrev + idx`), deferred tap haptics until after touch edges drain, implemented `sync_key_binding_masks()`, added minute-boundary idle wakeup + live Reader header/footer clock updates, ordered TZ restore before legacy RTC load, triggered `lv_timer_ready()` on `SetPanelBusy(false)` wake, updated Lock Screen & Power settings widgets in place, replaced `pace_phase()` `vTaskDelay(0)` spin with an `esp_timer` + binary semaphore block, cached Sleep battery polling, tuned `CONFIG_LV_DEF_REFR_PERIOD=33`, and moved `BatteryGauge::Begin()` to background `"bq_init"` with `std::try_to_lock` non-blocking reads.
  - **Standby power & non-blocking I/O (Items 7, 9, 11)**: Hibernated FT6336U (`FT_REG_PMODE=0x03`) idempotently in `enter_sleep()`/`exit_sleep()` (staying asleep across 5-min timer wakeups), wired `TouchEnterSleep`/`TouchWakeByReset`, enabled dynamic `cut_bt_rail` when BT audio & BLE pager are off, added 5–30 s backoff on SD park failures, skipped CloudZao startup splash & early-exited `ShowPoweredOffScreen()`, streamed ZIP deflate in <=16 KB chunks, added input-yielding `PageRenderer::paginate_step()`, and offloaded storage stats & EPUB probing to `AsyncStorageStatsJob` / `AsyncLibraryProbeJob`.
  - **Code quality & tests (Items 10, 12)**: Removed duplicated wrapper blocks across 19 UI files in favor of `avocado::ui::*`, expanded `tests/core/test_stats_diag.cc`, and added `tests/firmware/test_apply_overlay.py` into `make test`.
- **Files Modified**: `avocado/core/{avocado_config.{h,cc},avocado_paths.cc,reading_stats.{h,cc}}`, `avocado/engine/epub/{library_model.{h,cc},page_renderer.{h,cc},zip_reader.cc}`, `avocado/hal/avocado_hal.h`, `avocado/ui/{avocado_app.h,avocado_app_types.h,app/{app_core.cc,app_fonts_chrome.cc,app_navigation.cc,app_system.cc},audiobook/{audiobook_player_screen.cc,audiobooks_model.cc,audiobooks_screen.cc},display/{display_settings_screen.cc,lockscreen_wallpaper_screen.cc},home/{home_screen.cc,sleep_screen.cc},library/{library_screen.cc,library_sheet.cc},quickbar/quickbar_overlay.cc,reader/{reader_display_sheet.cc,reader_engine.cc,reader_screen.cc},settings/{settings_home_screen.cc,settings_keys_owner.cc,settings_system.cc},transfer/{companion_api.cc,gdrive_browser_screen.cc,gdrive_ui.cc,transfer_async.cc,transfer_screen.cc}}`, `firmware/{sdkconfig.avocado,overlay/main/{app_main.cc,avocado_esp_hal.h,boards/metalio-e-ink4-plus/metalio_e_ink4_plus_board.cc,hal/{esp_hal_display.cc,esp_hal_internal.h,esp_hal_system.cc},ui/common/drawing/adapter/epdiy/lv_adapter_epdiy_touch.cc},tools/apply_overlay.py}`, `tests/{core/test_stats_diag.cc,firmware/test_apply_overlay.py}`, `Makefile`, `CHANGELOG.md`
- **Verification**: `make -j$(nproc) test` (13 host suites + headless simulator + `test_apply_overlay.py`), `make -j$(nproc) test-asan`, `./firmware/tools/build_firmware.sh`, flashed `ota_data_initial.bin` (`0xd000`) + `avocado-app-v0.8.29.bin` (`0x80000`) to `/dev/ttyACM0` (`esptool --no-stub`), verified clean serial boot + `otadata` slot 0 transitioned from `state=0x1` (`PENDING_VERIFY`) to `state=0x2` (`ESP_OTA_IMG_VALID`).

---

## [v0.8.28] — 2026-12-27
- **Agent / Author**: Antigravity AI (ponytail: fast single-pass screen changes, zero dead refresh delay & lower E-Ink battery drain)
- **Summary**: Eliminated the redundant 29-scan pre-clear double pass on normal `GC16` screen changes, modal closes, and periodic clears (77 → 48 scans on `Sharp`/`Balanced`, 77 → 36 scans on `Fast`), removed the dead 3 ms worker coalescing sleep, and restored immediate `lv_timer_ready()` waking on screen switches and page turns.
- **Root Cause**:
  - `epd_refresh.cc` (patched in `v0.8.25`) routed `full && pattern < 0 && mode == MODE_GC16` through `epd_clear_checked()` (29 scans: `10B + 16W + 3 rest`) followed by `epd_hl_update_screen_from_white(MODE_GL16)` (48 untrimmed scans) = **77 full-screen scans (~1.5 s)** on every screen change (`one_flash_nav = true`), modal close, and periodic clear.
  - `complete_waveform` forced `&MY_WAVEFORM` (48 scans) even when `refresh_profile >= 2` (`Fast`, 36-phase `my_waveform_fast()`).
  - `Worker` slept `3000 us` (rounded up to a full FreeRTOS tick) on `pending_screen_change` even though `AvocadoApp::show_screen()` completes widget construction before LVGL submits the frame.
  - Removing `request_full_refresh()` from `EspHal::request_screen_change(true)` in `v0.8.27` dropped the `lv_timer_ready(rt)` wake, adding up to 33 ms before LVGL flushed the new screen.
- **Changes**:
  - Updated `firmware/tools/apply_overlay.py` (`epd_refresh.cc`):
    - Restored single-pass `epd_hl_update_screen_full(hl, MODE_GC16, 25)` for normal `full && pattern < 0 && mode == MODE_GC16`; kept `epd_clear_checked()` strictly for `clean || state_unknown` (boot, gray-reset, underrun recovery).
    - Allowed `Fast` (`profile >= 2`) to use `my_waveform_fast()` (36 scans) on normal `full` / screen-change frames while preserving `&MY_WAVEFORM` for `Sharp`/`Balanced`/`clean`/`state_unknown`.
    - Removed the dead 3 ms `pending_screen_change` coalescing sleep in `Worker`.
  - Updated `firmware/overlay/main/hal/esp_hal_display.cc`: added `wake_lvgl_refresh()` (`lv_timer_ready(rt)`) in `request_full_refresh()`, `request_screen_change()`, `request_ui_page_turn()`, and `request_page_turn()`.
  - Bumped `VERSION` and `avocado/hal/avocado_hal.h` to `0.8.28`.
- **Files Modified**: `firmware/tools/apply_overlay.py`, `firmware/overlay/main/hal/esp_hal_display.cc`, `avocado/hal/avocado_hal.h`, `VERSION`, `CHANGELOG.md`
- **Verification**: All 13 host unit suites + headless simulator smoke test passed (`test_app_refresh` hit one intermittent non-zero exit right after `ok  companion_settings_thread_safety` under parallel `make -j$(nproc) test`, then passed 52/52 assertions on direct re-run); staged `epd_refresh.cc` diff inspected; `./firmware/tools/build_firmware.sh` (exit 0, `avocado-app-v0.8.28.bin` = `0x375810` / `31%` free); flashed Keep-Settings update (`0xd000` `ota_data_initial.bin` + `0x80000` `avocado-app-v0.8.28.bin`, `--no-stub`) to `/dev/ttyACM0`, both hashes verified, hard reset complete. Post-reset serial logs and physical panel ghosting not captured.

## [v0.8.27] — 2026-12-27
- **Agent / Author**: Antigravity AI (ponytail: 16-item audit remediation — binary Reader waves, Companion thread safety, AA sync, zero flash leaks, modular splits & UI refresh tests)
- **Summary**: Fixed all 16 audit findings across the EPD refresh pipeline, Reader 1-bit status bars, Anti-Aliasing scope syncing, Web Companion settings thread safety, modal/sheet full-flashes, directional navigation/list pagination, cover cache attachment, PSRAM savings, oversized source files, and stale `AGENTS.md` hardware rules.
- **Root Cause**:
  - Reader status/progress bars drew in mid-gray (`rc_muted` / `0xDCDCDC` / `0x888888`) with 8-bit glyphs and deleted `reader_foot_bar_` every turn, forcing `EpdAnalyzeChanges()` onto 48-step `GL16` / 77-step `wipe-gray`.
  - Background Web Companion `/api/settings` & `/api/stats` handlers read `cfg_` strings directly while the UI thread mutated them without `companion_mu_`.
  - `aa_scope` defaulted to `0` (`Everywhere`) while `anti_aliasing` defaulted to `false`; Reader's AA toggle did not update `aa_scope`, and LVGL UI glyphs never thresholded to 1-bit.
  - `EspHal::set_full_refresh_interval(0)` mapped `0 -> 1000`, and `EpdSetFullRefreshCount()` / `EpdSetRefreshProfile()` wrote NVS flash (`save_screen_settings`).
  - Modal/sheet replacements and `show_screen()` called close helpers with `full_refresh = true`; `request_screen_change(true)` clobbered `EpdSetScreenEffect(None)` and forward/back transitions passed no direction; `request_open_library()` flashed `ScreenId::Loading` even when cached; `.mp3` precache used `preserve_aspect=false` and `process_lazy_covers_tick()` capped cached `.athm` attachments at 3/tick; 7 paginated lists bypassed `request_ui_page_turn()`; Display Settings pills rebuilt the whole screen; `effect_source_fb` wasted ~426 KB PSRAM; battery polling skipped Reader; TOC `NextPage` had no upper bound.
- **Changes**:
  - **1-bit Reader bars & in-place updates**: Kept `reader_top_zones_[3]` / `reader_foot_zones_[3]` alive via `refresh_reader_status_line()` (no bar deletion per turn); rendered Reader status/progress bars and dark-mode background in pure binary B&W when `!reader_aa_enabled()`; wrapped LVGL FreeType `get_glyph_bitmap` (non-destructive scratch buffer) and added `UiShaper::set_monochrome()` for 1-bit glyph thresholding when UI or Reader AA is Off.
  - **Unified AA sync & defaults**: Aligned `DeviceConfig::aa_scope = 1` (`Home`) with `anti_aliasing = false`, reconciled legacy mismatches on boot, and routed Display Settings + Reader Display Sheet through `set_aa_scope()` / `set_reader_aa()`.
  - **Web Companion thread safety**: Added `companion_cfg_snapshot_` updated under `companion_mu_` on every config mutation; routed `/api/settings`, `/api/stats`, and `/api/sync/delete-book-sync` off direct `cfg_` access.
  - **EPD driver & overlay patches**: Passed `static_cast<int>(n)` straight to `EpdSetFullRefreshCount()`; stripped `save_screen_settings.store(true)` from `EpdSetFullRefreshCount` / `EpdSetRefreshProfile`, guarded `page_refresh_due` with `!screen_change`, and skipped allocating `effect_source_fb` / `ripple_columns` (-426 KB PSRAM) in `apply_overlay.py`; stopped mutating `EpdSetScreenEffect()` inside `request_screen_change(true)`; passed `+1`/`-1` direction on forward/back navigation; removed dead `(x, y, w, h)` params from `request_ui_page_turn()` / `request_page_turn()`.
  - **UI responsiveness & polish**: Added `full_refresh = true` param to `close_library_sheet()` and passed `false` on in-place replacements & `show_screen()`; enabled 60s `!epd_busy()` battery polling in Reader; guarded TOC `NextPage` with `reader_toc_total_pages_`; skipped `ScreenId::Loading` when `library_cache_valid_`; fixed `.mp3` `preserve_aspect` precaching & uncapped synchronous `.athm` attachment; added shared `turn_list_page()` across all paginated lists; updated Display Settings pills/captions in place; fixed `~AvocadoApp()` to clean `root_`/`status_bar_` and reset styles before freeing fonts.
  - **Modularization, tests & docs**: Split `epub_xml.cc` (+ `epub_xhtml.cc`), `transfer_screen.cc` (+ `gdrive_browser_screen.cc`), `audiobooks_screen.cc` (+ `audiobooks_model.cc`), `reader_screen.cc` (moved modal/peek helpers to `reader_modals.cc`), and extracted `avocado_app_types.h`; added `tests/ui/test_app_refresh.cc` (52 assertions) and parallelized `make test-asan`; updated `AGENTS.md` Rules 11 & 17 and `docs/ARCHITECTURE.md`; bumped `VERSION` and `avocado_hal.h` to `0.8.27`.
- **Files Modified**: `VERSION`, `Makefile`, `AGENTS.md`, `CHANGELOG.md`, `docs/ARCHITECTURE.md`, `firmware/tools/apply_overlay.py`, `firmware/overlay/main/avocado_sources.cmake`, `firmware/overlay/main/avocado_esp_hal.h`, `firmware/overlay/main/hal/esp_hal_display.cc`, `avocado/hal/avocado_hal.h`, `avocado/core/avocado_config.h`, `avocado/engine/epub/{epub_internal.h,epub_xml.cc,epub_xhtml.cc,page_renderer_blit.cc}`, `avocado/ui/{avocado_app.h,avocado_app_types.h,shaping_label.h,shaping_label.cc}`, `avocado/ui/app/{app_core.cc,app_fonts_chrome.cc,app_navigation.cc}`, `avocado/ui/reader/{reader_screen.cc,reader_modals.cc,reader_modal_hub.cc,reader_modal_sheets.cc,reader_display_sheet.cc,reader_engine.cc}`, `avocado/ui/library/library_sheet.cc`, `avocado/ui/quickbar/quickbar_overlay.cc`, `avocado/ui/display/{display_settings_screen.cc,fonts_settings_screen.cc,lockscreen_wallpaper_screen.cc}`, `avocado/ui/audiobook/{audiobooks_model.cc,audiobooks_screen.cc,audiobook_player_screen.cc}`, `avocado/ui/transfer/{companion_api.cc,gdrive_ui.cc,gdrive_browser_screen.cc,transfer_screen.cc}`, `avocado/ui/apps/{apps_menu_screen.cc,highlights_sync_screen.cc,recorder_screen.cc}`, `avocado/ui/settings/settings_network.cc`, `simulator/main_sim.cc`, `tests/ui/test_app_refresh.cc`
- **Verification**: `make -j$(nproc) test` + `make -j$(nproc) test-asan` (PASS, all 13 unit test suites including `test_app_refresh` + headless simulator smoke test, 0 warnings, 0 ASan/UBSan errors or leaks); visually inspected PNG previews (`home`, `display_frontlight`, `library_grid`, `reader_clean`, `reader_display_text`, `reader_contents`); `./firmware/tools/build_firmware.sh` (exit 0, `avocado-app-v0.8.27.bin` = `0x3758c0` / `31%` free); flashed Keep-Settings update (`0xd000` `ota_data_initial.bin` + `0x80000` `avocado-app-v0.8.27.bin`, `--no-stub`) to `/dev/ttyACM0` with verified hashes and hard reset.

## [v0.8.26] — 2026-12-27
- **Agent / Author**: Antigravity AI (ponytail: restore simple single-pass wave wipe + keep ghosting fixes)
- **Summary**: Removed the 2-step `ContentWipeHalf` half-screen flash and `turn_area` plumbing, restored EPDiy's native single-pass wave wipe (`EpdPackBinaryReveal` / `EpdPackDifference`), upgraded `Balanced` `wipe-gray` to untrimmed `18W + 48f GL16`, and kept all `v0.8.25` full-clear and ghosting fixes.
- **Root Cause**:
  - `ContentWipeHalf()` (`v0.8.25`) replaced the single-pass directional wave with two full `MODE_DU` scans back-to-back, which looked like a harsh half-screen flashing cut and doubled scan work.
- **Changes**:
  - Deleted `PackWipeRect()`, `ContentWipeHalf()`, `next_turn_area`, `pending_turn_area`, and `turn_area` plumbing from `firmware/tools/apply_overlay.py` (`epd_refresh.cc`).
  - Restored upstream single-pass `wipe-bw` / `wipe-gray` dispatch (zero extra RAM/passes, smooth directional wave via `wipe_orient`).
  - Routed `my_waveform_wipe_gl()` to slot `0` (full `18W` erase + untrimmed `48f GL16`) on both `Sharp` and `Balanced`; kept `Fast` on slot `2`.
  - Kept `v0.8.25` ghosting fixes (`ProfileWaveform()` `profile >= 2`, `epd_clear_checked()` `10B+16W+3 rest`, `full && pattern < 0 && mode == MODE_GC16` → `epd_clear_checked()` + `from_white(MODE_GL16)`, `clean_reveal = false`, `EpdSetScreenEffect` no-NVS, `full_refresh_count` `0..1000`, default `5`).
  - Bumped `VERSION` and `avocado/hal/avocado_hal.h` to `0.8.26`.
- **Files Modified**: `firmware/tools/apply_overlay.py`, `avocado/hal/avocado_hal.h`, `VERSION`, `CHANGELOG.md`
- **Verification**: `make -j$(nproc) test && make -j$(nproc) test-epub test-audio test-net test-ui` (PASS, all 12 suites + headless simulator smoke test); `./firmware/tools/build_firmware.sh` (exit 0, `avocado-app-v0.8.26.bin` = `0x3741c0` / `31%` free); diff-verified `epd_refresh.cc` cleanly against `upstream/cloudzao`. Hardware not flashed (built only; `/dev/ttyACM0` connected).

## [v0.8.25] — 2026-12-27
- **Agent / Author**: Antigravity AI (ponytail audit + display animation, full-clear & ghosting fix)
- **Summary**: Replaced the broken 49–77-phase 10-band spatial wipe curtain with a clean, bounded, content-only 2-step directional reveal, restored full black→white conditioning on full refreshes (`10B+16W+3 rest` → `from_white(GL16)`), kept `Balanced` on untrimmed `MY_WAVEFORM` (`18W/18B`), and fixed `full_refresh_interval` (`0` = disabled, default `5`).
- **Root Cause**:
  - `wipe-gray` in `v0.8.24` ignored `turn_area` completely (`render.c:235` banded the full panel), while `wipe-bw` froze `ov == tv` to `0xF0` (causing speckled overlapping strokes and snapping out-of-bounds chrome on band `0`).
  - `my_waveform_wipe_gl()` erased with white only (`8W` on `Fast`, `18W` on `Sharp`/`Balanced`, `0B` pre-conditioning) across 66–77 lagging phases.
  - `epd_clear_checked()` only pushed `6B + 9W` (because `color=2` in `render_lcd.c:335-336` is `0x00` 0 V rest, not white), `full || mode == MODE_GC16` bypassed `epd_clear_checked()` (`0→15` got only `0B+17W`), and `ProfileWaveform()` trimmed `Balanced` (`profile == 1`) with `erase_max=11, sat_cut=5`.
  - `EpdSetFullRefreshCount()` rejected `0` (`"No"` in Settings) and default `full_refresh_interval = 8` matched no UI pill.
- **Changes**:
  - Replaced `wipe-bw`/`wipe-gray` dispatch in `firmware/tools/apply_overlay.py` with `ContentWipeHalf()` (bounded strictly to `turn_area`, full-strength binary-snapped `MODE_DU` leading half followed by clean final `DU`/`GL16` landing; chrome byte-identical at `0 V`).
  - Routed `Balanced` (`profile == 1`) to full untrimmed `MY_WAVEFORM` (`18W/18B`), reserving trimmed LUTs for `Fast` (`profile >= 2`).
  - Upgraded `epd_clear_checked()` to `10B + 16W + 3 rest` (`render.c`) and routed `full && pattern < 0 && mode == MODE_GC16` through `epd_clear_checked()` + `epd_hl_update_screen_from_white(MODE_GL16)` (one black→white clear, zero second background flash, symmetric reset on `0→15`).
  - Allowed `full_refresh_count == 0` in `epd_refresh.cc` with `refresh_limit > 0` guards; changed default `full_refresh_interval` from `8` → `5` (`avocado_config.h`).
  - Bumped `VERSION` and `avocado/hal/avocado_hal.h` to `0.8.25`.
- **Files Modified**: `firmware/tools/apply_overlay.py`, `avocado/core/avocado_config.h`, `avocado/hal/avocado_hal.h`, `VERSION`, `CHANGELOG.md`
- **Verification**: `make -j$(nproc) test && make -j$(nproc) test-epub test-audio test-net test-ui` (PASS, all 12 suites + headless simulator smoke test); `./firmware/tools/build_firmware.sh` (exit 0, `avocado-app-v0.8.25.bin` = `0x373f10` / `31%` free); diff-verified `epd_refresh.cc` & `render.c` cleanly against `upstream/cloudzao`. Flashed and hash-verified on `/dev/ttyACM0` (`0xd000` + `0x80000`, preserving NVS/SD).

## [v0.8.24] — 2026-12-27
- **Agent / Author**: Antigravity AI (content-only bounded wipe animations for Reader & paginated UI)
- **Summary**: Scoped page-turn and pagination wipe animations strictly to the changing content region (book cards, app tiles, audio/wallpaper grids, chapters list, and Reader text between header and footer), freezing all unchanged header, count, folder/category bar, and footer pixels at 0 V.
- **Root Cause**:
  - `epd_refresh.cc` discarded `EpdPageTurnArea`, swept the 10 wave bands across the entire 1216 px screen height, and `EpdPackBinaryReveal` / `EpdPackDifference` only skipped white→white (`15→15`) pixels — causing unchanged black text, icons, counts, category bars, and header/footer elements to erase and animate on every turn.
  - `EspHal::request_ui_page_turn()` didn't pass the content rect or direction to `EpdRequestPageTurn()`, so UI pagination swept full-screen without directional bands.
- **Changes**:
  - Added mailbox-protected `next_turn_area` / `pending_turn_area` and `PackWipeRect()` (via `DisplayUiLogicalToPanel()`) to `epd_refresh.cc` in `firmware/tools/apply_overlay.py`, freezing ALL unchanged pixels (`0xF0` in `wipe-bw`, `0xFF` in `wipe-gray` — verified 0 V in `spatial_wipe.h`), confining the 10 wipe bands strictly to the active content rect, keeping changed out-of-bounds digits (like page number) on band `0`, preserving directional `wipe_orient` for paged turns, and excluding `screen_change` from `reader_turns_since_full`.
  - Extended `Hal::request_ui_page_turn()` and `Hal::request_page_turn()` with optional `(x, y, w, h)` bounds (`avocado_hal.h`, `avocado_esp_hal.h`, `esp_hal_display.cc`).
  - Wired exact content-only bounds across Reader (`reader_engine.cc`), Library (`library_sheet.cc`), Apps (`apps_menu_screen.cc`), Audiobooks (`audiobooks_screen.cc`), Audiobook Chapters (`audiobook_player_screen.cc`), and Wallpaper Picker (`lockscreen_wallpaper_screen.cc`, `app_navigation.cc`).
  - Bumped `VERSION` and `avocado/hal/avocado_hal.h` to `0.8.24`.
- **Files Modified**: `firmware/tools/apply_overlay.py`, `avocado/hal/avocado_hal.h`, `firmware/overlay/main/avocado_esp_hal.h`, `firmware/overlay/main/hal/esp_hal_display.cc`, `avocado/ui/reader/reader_engine.cc`, `avocado/ui/library/library_sheet.cc`, `avocado/ui/apps/apps_menu_screen.cc`, `avocado/ui/audiobook/audiobooks_screen.cc`, `avocado/ui/audiobook/audiobook_player_screen.cc`, `avocado/ui/display/lockscreen_wallpaper_screen.cc`, `avocado/ui/app/app_navigation.cc`, `VERSION`, `CHANGELOG.md`
- **Verification**: `make -j$(nproc) test && make -j$(nproc) test-epub test-audio test-net test-ui` (PASS, all 12 suites + headless simulator smoke test); `./firmware/tools/build_firmware.sh` (exit 0, `avocado-app-v0.8.24.bin` = `0x3743b0` / `31%` free); verified patched `epd_refresh.cc` (`PackWipeRect`, `0xF0`/`0xFF`, `wipe_orient`, `reader_turns_since_full` guard, `EpdSubmit`/`EpdRequestPageTurn`/`EpdCancelPageTurn`). Flashed and hash-verified on `/dev/ttyACM0` (`0xd000` + `0x80000`, preserving NVS/SD).

## [v0.8.23] — 2026-12-27
- **Agent / Author**: Antigravity AI (MP3 audio skip/aliasing fix, adaptive cover aspect ratio, Audiobook Now Playing redesign)
- **Summary**: Fixed the severe MP3 skipping/overflow bug and metallic aliasing in audio playback, added aspect-ratio-preserving cover fitting to `CoverCache` and lazy cover slots, and redesigned the Audiobook Now Playing screen with adaptive sizing, pure B&W low-flash scrubber, and audiobook-first controls.
- **Root Cause**:
  - `AudiobookPlayer::tick()` computed `target_bytes` in **source** units (44.1 kHz stereo = `105,840 B`), which exceeded `EspHal`'s **16 kHz mono** ring buffer (`65,536 B`). Every 10 ms tick therefore decoded 6 full chunks and silently dropped excess samples, producing skipping tones and a racing playback clock.
  - `EspHal::audio_queue_pcm()` used nearest-neighbor decimation (aliasing), `audio_tx_loop()` went through `BluetoothAudio_WriteSpk()` (per-chunk heap vector copy + duplicate `EnsureStarted()` / `SetPa(true)` I2C lock), and `AudiobookPlayer`'s non-1.0x speed loop reset fractional phase every chunk.
  - `AudiobookPlayer` rendered a gray scrubber (`0xDCDCDC`/`0x888888`) updated every 1 s, promoting every live tick from `DU` to slow `GL16` flashes, and center-cropped all covers into a fixed square with hardcoded Y coordinates.
- **Changes**:
  - Added `Hal::audio_queued_ms()` and `Hal::audio_free_input_frames()` (`avocado_hal.h`, `esp_hal_audio.cc`, `simulator/main_sim.cc`).
  - Updated `AudiobookPlayer::tick()` to buffer `1200 ms` in output units and never decode more input frames than fit (accounting for `0.75x`–`2.0x` playback speed), and carried `double speed_pos` across chunks (`audiobook_player.cc`).
  - Upgraded `EspHal::audio_queue_pcm()` to weighted box-filter downsampling / linear upsampling with `double audio_resample_pos_`; updated `audio_tx_loop()` to stream `1024`-sample chunks directly through `codec->OutputData(chunk)` and toggle PA once on play/pause (`esp_hal_audio.cc`, `avocado_esp_hal.h`).
  - Added `audio_free_input_frames()` safety guard in `voice_recorder.cc`.
  - Added `preserve_aspect` support to `CoverCache` (`_fit_<w>x<h>.athm` reusing `ATH2` header) and `PendingCoverSlot` (`cover_cache.h/.cc`, `avocado_app.h`, `library_sheet.cc`), snapping the framed cover container to native portrait/square/wide dimensions.
  - Redesigned `audiobook_player_screen.cc` with dynamic screen-dimension flex layout, adaptive uncropped cover frame, book-first metadata, pure 1-bit B&W scrubber (stays fast `DU`), `H:MM:SS` formatting (`avocado_ui_helpers.cc`), single `[-15s | Play | +30s]` primary row, dedicated `[Prev Ch | Chapters X/Y | Next Ch]` row, and `2000 ms` skip-unchanged live timer (`app_core.cc`, `audiobooks_screen.cc`).
  - Passed `preserve_aspect = true` for cover slots in `audiobooks_screen.cc`.
  - Bumped `VERSION` and `avocado/hal/avocado_hal.h` to `0.8.23`; added `bounded_audio_ring_no_skip_overflow` (`tests/audio/test_stardict_audio.cc`) and `cover_preserve_aspect_fit` (`tests/epub/test_library_covers.cc`).
- **Files Modified**: `avocado/hal/avocado_hal.h`, `avocado/engine/audio/audiobook_player.cc`, `avocado/engine/audio/voice_recorder.cc`, `avocado/engine/epub/cover_cache.h`, `avocado/engine/epub/cover_cache.cc`, `avocado/ui/avocado_app.h`, `avocado/ui/avocado_ui_helpers.cc`, `avocado/ui/app/app_core.cc`, `avocado/ui/library/library_sheet.cc`, `avocado/ui/audiobook/audiobook_player_screen.cc`, `avocado/ui/audiobook/audiobooks_screen.cc`, `firmware/overlay/main/avocado_esp_hal.h`, `firmware/overlay/main/hal/esp_hal_audio.cc`, `simulator/main_sim.cc`, `tests/audio/test_stardict_audio.cc`, `tests/epub/test_library_covers.cc`, `VERSION`, `CHANGELOG.md`
- **Verification**: `make -j$(nproc) test && make -j$(nproc) test-epub test-audio test-net test-ui` (PASS, all 12 suites + headless simulator smoke test; `test_stardict_audio` 52 assertions incl. `bounded_audio_ring_no_skip_overflow`, `test_library_covers` 65 assertions incl. `cover_preserve_aspect_fit`); `./firmware/tools/build_firmware.sh` (exit 0, `avocado-app-v0.8.23.bin` = `0x373ff0` / `31%` free). Flashed and hash-verified on `/dev/ttyACM0` (`0xd000` + `0x80000`, preserving NVS/SD).

## [v0.8.22] — 2026-12-27
- **Agent / Author**: Antigravity AI (ghosting fix, stats/SD hardening, instant lock/unlock)
- **Summary**: Fixed reader previous-page ghosting by restoring full 18-frame white-push clearing on Sharp/Balanced wipes and anti-aliased GL16 turns, hardened reading-stats/clippings debounced saves, and eliminated the 800 ms USB-JTAG battery-wake stall and redundant wake work.
- **Root Cause**:
  - `v0.8.20` forced all wipes onto the 8-frame `s_short_du_data` / `my_waveform_wipe_gl(2)` LUTs (vs. 18 white-push frames in `my_du_25_0_data`), and `ProfileWaveform()` routed Balanced/Fast Reader AA turns to 10-frame `my_waveform_gray8()` (vs. 18 white-push frames in `GL16-trim`), leaving faint pale-gray ink silhouettes from the previous page.
  - `ReviveUsjAfterSdRestore()` blocked for `kUsjReviveWaitConnectedMs = 800` ms polling USB-Serial-JTAG on every battery unlock, while wake also cleared library/wallpaper/audio caches unnecessarily, hit a missed eager `dict_.open()`, and pre-rendered page `N+1` synchronously before displaying the resumed page.
- **Changes**:
  - Restored profile-aware wipe selection in `firmware/tools/apply_overlay.py` (`Sharp`/`Balanced` → `my_waveform_wipe_gl(profile)` / `my_waveform_wipe_reveal()`, `Fast` → short 8f), removed the `my_waveform_gray8()` shortcut in `ProfileWaveform()`, kept `clean_reveal = false` (no double flash), bumped 1-cycle `epd_clear_checked()` from `5B+8W` to `6B+12W`, and added explicit anchor assertions.
  - Patched `kUsjReviveWaitConnectedMs` from `800` to `0` in `eink4_plus_power_hw.cc` (keeps USB clock/PHY revive intact with zero battery-wake stall).
  - Hardened `flush_pending_saves()` in `app_core.cc` with wraparound-safe signed timestamp diffs, dedicated `clippings_dirty_ms_`, leading-edge `stats_dirty_ms_` (with 5 s backoff on failed save), and `progress_dirty_ = true` when `book_prog_.reading_seconds` advances.
  - Unified Lock (`app_navigation.cc`), SD-park (`app_core.cc`), and Power-Off (`app_core.cc`) on a single `flush_pending_saves(true)` call; removed redundant teardown refreshes on Lock (`close_quickbar(false)` / `close_reader_modal(false)`).
  - Kept `library_cache_valid_`, `wallpapers_cache_valid_`, and `audio_cache_valid_` warm across sleep wake, replaced the missed eager `dict_.open()` fallback in `app_navigation.cc` with `dict_attempted_ = false;`, added `precache_next` to `open_book_path()` (skips page `N+1` pre-render during wake and avoids unnecessary `mark_config_dirty()`), and dropped the duplicate `request_full_refresh()` on Reader resume.
  - Bumped `VERSION` and `avocado/hal/avocado_hal.h` to `0.8.22` and added `dirty_flag_wraparound_and_failed_save` in `tests/core/test_stats_diag.cc`.
- **Files Modified**: `firmware/tools/apply_overlay.py`, `avocado/ui/avocado_app.h`, `avocado/ui/app/app_core.cc`, `avocado/ui/app/app_navigation.cc`, `avocado/ui/quickbar/quickbar_overlay.cc`, `avocado/ui/reader/reader_engine.cc`, `avocado/ui/reader/reader_screen.cc`, `avocado/ui/reader/reader_selection_sync.cc`, `avocado/ui/reader/reader_modal_sheets.cc`, `avocado/hal/avocado_hal.h`, `tests/core/test_stats_diag.cc`, `VERSION`, `CHANGELOG.md`
- **Verification**: `make -j$(nproc) test && make -j$(nproc) test-epub test-net test-ui` (PASS, all 12 suites + UI smoke test); `./firmware/tools/build_firmware.sh` (exit 0, `avocado-app-v0.8.22.bin` = `0x373690` / `31%` free, 1,824 B smaller than `v0.8.21`; verified all stage patches in `epd_refresh.cc`, `render.c`, and `eink4_plus_power_hw.cc`). Flashed to `/dev/ttyACM0` (preserving NVS/SD).

## [v0.8.21] — 2026-12-27
- **Agent / Author**: Antigravity AI (final audit fixes: split animation enums, NVS/SD write cuts, UI/audio speed)
- **Summary**: Split UI and Reader animations into two completely independent enums (`UiAnimation` and `ReaderTurnAnimation`), stopped `EpdSetScreenEffect()` from thrashing NVS flash, eliminated unnecessary SD writes during reading/sleep/power-off, updated Display Settings toggles in-place, cached font list entries, optimized audio ring-buffer draining, made all wake/eject dictionary reloads lazy, and passed Home hero title/author hints directly.
- **Changes**:
  - Split `DeviceConfig` into `UiAnimation { Off, Wipe }` (`ui_animation`) and `ReaderTurnAnimation { Off, Wipe }` (`reader_turn_animation`) with one-way migration from legacy `animations_enabled` / `turn_effect` / `turn_black_flash`.
  - Added `Hal::set_ui_animation(bool)`, `Hal::set_reader_turn_animation(bool)`, and `Hal::request_ui_page_turn(int)` so Library/Apps paging uses `screen_effect` and never overwrites Reader's `reader_effect` slot.
  - Patched `epd_refresh.cc` in `apply_overlay.py` so runtime `EpdSetScreenEffect()` stores atomically without triggering `save_screen_settings` NVS writes.
  - Replaced `stats_store_.save()` every 60 s in `app_core.cc` with `stats_dirty_ms_ = now_ms;` and guarded `save_config_now()` / `stats_store_.save()` / `save_current_progress()` on dirty flags across `begin_power_off()` and Sleep entry/exit.
  - Replaced the 4 remaining eager `dict_.open()` calls on sleep/USB recovery with `dict_attempted_ = false;` in `app_core.cc`, `app_navigation.cc`, and `app_system.cc`.
  - Updated Display Settings `UI animations` and `Clean flash on open` pills in-place without rebuilding the screen, cached `fonts_cache_names_` in `fonts_settings_screen.cc`, stored `home_selected_title_` / `home_selected_author_` for `request_open_book()`, and fixed `esp_hal_system.cc` `priority-12` comment.
  - Optimized `esp_hal_audio.cc` ring-buffer drain to contiguous `insert()` slices and raised paused/empty sleeps to `60 ms` / `20 ms`.
  - Added `UiAnimation` / `ReaderTurnAnimation` roundtrip and legacy-migration assertions in `tests/core/test_config_keys.cc`.
  - Bumped `VERSION` and `avocado/hal/avocado_hal.h` to `0.8.21`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/core/{avocado_config.h,avocado_config.cc}`, `avocado/ui/avocado_app.h`, `avocado/ui/app/{app_core.cc,app_navigation.cc,app_system.cc}`, `avocado/ui/apps/{apps_menu_screen.cc,book_detail_screen.cc}`, `avocado/ui/display/{display_settings_screen.cc,fonts_settings_screen.cc}`, `avocado/ui/home/home_screen.cc`, `avocado/ui/library/library_sheet.cc`, `avocado/ui/reader/{reader_engine.cc,reader_display_sheet.cc}`, `firmware/overlay/main/{avocado_esp_hal.h,hal/esp_hal_display.cc,hal/esp_hal_audio.cc,hal/esp_hal_system.cc}`, `firmware/tools/apply_overlay.py`, `tests/core/test_config_keys.cc`
- **Verification**: `make -j$(nproc) test && make -j$(nproc) test-epub test-net test-ui` (PASS, all 12 suites + UI smoke test); `./firmware/tools/build_firmware.sh` (exit 0, `avocado-app-v0.8.21.bin` = `0x373db0` / `31%` free; verified `EpdSetScreenEffect` no-NVS store, `my_waveform_wipe_gl(2)`, `my_waveform_wipe_reveal_short()`, `clean_reveal = false`, `3000 µs`). Flashed and hash-verified on `/dev/ttyACM0` (`0xd000` + `0x80000`, preserving NVS/SD).

## [v0.8.20] — 2026-12-27
- **Agent / Author**: Antigravity AI (subtle low-power animations & simplified On/Off controls)
- **Summary**: Reduced animation intensity to a gentle single-pass short wipe (no double `clean_reveal` flash, no 2-step `Slide`/`Ripple`), added a global **Animations On/Off** switch in Display Settings, and simplified Reader Display → Turn to a single **Animation On/Off** toggle for lower power draw and calmer reading.
- **Changes**:
  - `apply_overlay.py` (`epd_refresh.cc`): forced `my_waveform_wipe_reveal_short()` and `my_waveform_wipe_gl(2)` for lighter, faster wipes, and set `clean_reveal = false` so screen transitions never stack a white flash + wipe back-to-back.
  - Added `DeviceConfig::animations_enabled` (default `true`, persisted in `config.json`), `Hal::set_animations_enabled(bool)`, and `EspHal::animations_enabled_`.
  - Simplified `EspHal::request_screen_change()` and `request_page_turn_effect()` to single-pass gentle `Wipe` or instant redraw only (legacy `Slide`/`Ripple` values in `config.json` map cleanly to `2`).
  - Added **Animations: On / Off** row + updated **Clean flash on open: On / Off** copy in `display_settings_screen.cc`.
  - Replaced `Wipe | Slide | Ripple | Instant` pills in `reader_display_sheet.cc` with a single **Animation: On / Off** toggle.
  - Gated `library_turn_page()`, `apps_turn_page()`, and `reader_turn_page()` on `cfg_.animations_enabled`.
  - Bumped `VERSION` and `avocado/hal/avocado_hal.h` to `0.8.20`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/core/{avocado_config.h,avocado_config.cc}`, `avocado/ui/app/app_core.cc`, `avocado/ui/apps/apps_menu_screen.cc`, `avocado/ui/display/display_settings_screen.cc`, `avocado/ui/library/library_sheet.cc`, `avocado/ui/reader/{reader_engine.cc,reader_display_sheet.cc}`, `firmware/overlay/main/{avocado_esp_hal.h,hal/esp_hal_display.cc}`, `firmware/tools/apply_overlay.py`
- **Verification**: `make -j$(nproc) test && make -j$(nproc) test-epub test-net test-ui` (PASS, all 12 suites + UI smoke test); `./firmware/tools/build_firmware.sh` (exit 0, `avocado-app-v0.8.20.bin` = `0x373930` / `31%` free; verified `my_waveform_wipe_gl(2)`, `my_waveform_wipe_reveal_short()`, `clean_reveal = false`, `3000 µs`). Flashed and hash-verified on `/dev/ttyACM0` (`0xd000` + `0x80000`, preserving NVS/SD).

## [v0.8.19] — 2026-12-27
- **Agent / Author**: Antigravity AI (post-flash coredump diagnosis & low-power wipe/slide/ripple animations)
- **Summary**: Confirmed `v0.8.18` did not crash (flash coredump SHA mismatch confirmed it was from an older build; post-flash freeze was USB-Serial/JTAG reset state after `esptool --after hard-reset`), fixed `apply_overlay.py` `epd_refresh.cc` coalesce ordering (`60 ms` → `3 ms`), restored low-power directional `Wipe` sweeps on screen transitions & Library/Apps page turns, and added hardware-native `Slide` (`EpdEffect::Page`) and `Ripple` (`EpdEffect::Ripple`) page-turn animations.
- **Changes**:
  - `EspHal::request_screen_change(full_gc)`: uses EPDiy single-pass `EpdEffect::Wipe` (`clean_reveal` clears ghosting first when `one_flash_nav` is On, fast single-pass sweep when Off); restored live `"Clean wipe on open"` toggle in `display_settings_screen.cc`.
  - Added `Hal::request_page_turn_effect(direction, effect)` (defaulting to `request_page_turn(direction, effect == 2)`) supporting `Wipe` (`2`, single-pass default), `Slide` (`3`, 2-step `EpdEffect::Page`), `Ripple` (`4`, 2-step `EpdEffect::Ripple`), `Instant` (`0`), and legacy `Flash` (`1`).
  - Wired directional single-pass `Wipe` sweep into `library_turn_page()` and `apps_turn_page()`.
  - Updated `avocado_config.{h,cc}` clamp (`0..4`) and Reader Display → Turn → Effect pills (`Wipe | Slide | Ripple | Instant`).
  - Fixed `apply_overlay.py` ordering so `epd_refresh.cc` coalesce delay actually becomes `3000 µs`.
  - Bumped `VERSION` and `avocado/hal/avocado_hal.h` to `0.8.19`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/core/{avocado_config.h,avocado_config.cc}`, `avocado/ui/apps/apps_menu_screen.cc`, `avocado/ui/display/display_settings_screen.cc`, `avocado/ui/library/library_sheet.cc`, `avocado/ui/reader/{reader_engine.cc,reader_display_sheet.cc}`, `firmware/overlay/main/{avocado_esp_hal.h,hal/esp_hal_display.cc}`, `firmware/tools/apply_overlay.py`
- **Verification**: `make -j$(nproc) test && make -j$(nproc) test-epub test-net test-ui` (PASS, all 12 suites + UI smoke test); `./firmware/tools/build_firmware.sh` (exit 0, `avocado-app-v0.8.19.bin` = `0x3739a0` / `31%` free, `epd_refresh.cc:561` verified `3000 µs`). Flashed and hash-verified on `/dev/ttyACM0` (`0xd000` + `0x80000`, preserving NVS/SD).

## [v0.8.18] — 2026-12-27
- **Agent / Author**: Antigravity AI (final functionality, caching, shaping & UI audit fixes)
- **Summary**: Fixed chapter-end `15 ms` battery-drain spin, guarded `page_peek` cache swaps, rejected unsupported CFF `.otf` fonts consistently, improved `UiShaper` Arabic/English BiDi ordering, word-wrap speed, and duplicate font handle reuse, cached the Fonts screen live preview, added `weight_boost` to `.pidx` layout signatures, and removed redundant full flashes on `Controls` chapter steps.
- **Root Cause**:
  - `reader_has_pending_cache_work()` returned `true` near chapter end even when `app_core.cc` skipped caching a highlighted or empty next-chapter page 0.
  - `avocado_paths.cc`, `web_drop_validation.cc`, and `gdrive_client.cc` still accepted `.otf` fonts after `cff_driver_class` was stripped in `v0.8.17`.
  - `reader_turn_page()` and `jump_to_chapter()` did not close an active `page_peek` swap before modifying `page_cache_`.
  - `UiShaper` only reversed runs for pure-Arabic strings, wrapped words in `O(N²)`, opened duplicate `FT_Face` handles for shared font paths, and had unreachable `else if` lines in `split_script_runs()`.
  - `fonts_settings_screen.cc` rebuilt/repaginated the 3-script preview on every font-list page turn, `current_layout_sig()` omitted `weight_boost`, Display settings kept a dead `one_flash_nav` toggle, and `open_reader_modal(Controls)` always triggered a full flash via `close_reader_modal()`.
- **Changes**:
  - Matched `reader_has_pending_cache_work()` in `reader_engine.cc` to `app_core.cc` (`!next_hl && !preloaded_chapter_pages_.empty()`), added `reader_end_page_peek()` in `reader_turn_page()` and `jump_to_chapter()`, and added `weight_boost` to `current_layout_sig()`.
  - Restricted font discovery/upload to `.ttf` in `avocado_paths.cc`, `web_drop_validation.cc`, and `gdrive_client.cc` (clear rejection message for `.otf`); updated `harfbuzz/CMakeLists.txt` comment and `tests/core/test_path_resolver.cc`.
  - Updated `shaping_label.cc`: BiDi base-direction reversal for mixed Arabic+English/digits, `O(N)` word-width wrapping, `FontSlot` alias reuse to eliminate duplicate `FT_Face`/FatFS handles, and removed dead duplicate branches.
  - Cached live font preview (`font_preview_cache_key_`, `font_preview_dsc_`) in `fonts_settings_screen.cc`, cleared cleanly on buffer release in `app_navigation.cc` and `library_sheet.cc`.
  - Replaced dead `one_flash_nav` toggle with read-only `"Always ON"` in `display_settings_screen.cc`.
  - Added `bool full_refresh = true` to `close_reader_modal()`, skipped extra full flash when refreshing `Controls` in place, and kept explicit `request_full_refresh()` on `Dark Page`.
  - Renamed `PageRenderer::install_prerendered_buffer(std::vector<uint8_t>&&)` to `swap_prerendered_buffer(std::vector<uint8_t>&)` across callers and tests.
  - Bumped `VERSION` and `avocado/hal/avocado_hal.h` to `0.8.18`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/core/avocado_paths.cc`, `avocado/engine/epub/{page_renderer.h,page_renderer_blit.cc}`, `avocado/engine/transfer/{web_drop_validation.cc,gdrive_client.cc}`, `avocado/ui/{avocado_app.h,shaping_label.cc}`, `avocado/ui/app/app_navigation.cc`, `avocado/ui/display/{display_settings_screen.cc,fonts_settings_screen.cc}`, `avocado/ui/library/library_sheet.cc`, `avocado/ui/reader/{reader_engine.cc,reader_screen.cc,reader_modals.cc,reader_modal_hub.cc}`, `firmware/overlay/components/harfbuzz/CMakeLists.txt`, `tests/core/test_path_resolver.cc`, `tests/epub/test_page_renderer.cc`
- **Verification**: `make -j$(nproc) test && make -j$(nproc) test-epub test-net test-ui` (PASS, all 12 suites + UI smoke test); `./firmware/tools/build_firmware.sh` (exit 0, `avocado-app-v0.8.18.bin` = `0x373880` / `31%` free). Hardware NOT flashed.

## [v0.8.17] — 2026-12-27
- **Agent / Author**: Antigravity AI (audit fixes: ghosting, fonts, responsiveness, battery, size)
- **Summary**: Fixed remaining screen-transition/overlay ghosting, stripped embedded Bengali font (`-71.5 KiB`) plus unused FreeType PS/CFF & FT6336U touch updater blobs, tightened LVGL UI chrome fallbacks to English-only, lazy-loaded StarDict, cut screen-change coalesce delay and idle polling, and lowered release log level to `ERROR` (`0x3b8400` → **`0x3732e0`**, **`26%` → `31%` free**, **−276.3 KiB** in this release; **−781.4 KiB** since `v0.8.15`).
- **Root Cause**:
  - Closing `quickbar_backdrop_`, `reader_modal_backdrop_`, or `library_sheet_backdrop_` did not request a clearing full refresh, and `EspHal::request_screen_change(false)` routed screen changes through non-clearing `EpdEffect::Wipe` / `DU`/`GL16` paths.
  - `EspHal::set_epd_rail_autocut()` was a no-op while `epd_refresh.cc` unconditionally powers off the panel after every waveform.
  - `NotoSansBengali-Regular.ttf.gz` (`71.5 KiB`), `ft_adobe_glyph_list` (`47.4 KiB` from `psnames_module_class`), `ft6336u_v04_app_bin` (`46.1 KiB`), and `ESP_LOGW` warning strings remained in flash; `reload_ui_fonts()` opened up to 21 simultaneous `FT_Face` handles and probed `/usr/share/fonts/noto/...` on ESP32; `dict_.open()` blocked cold boot; `epd_refresh.cc` waited `15 ms` before starting every screen change; `suggested_idle_ms()` polled at `10 ms` for `1.5 s` after every tap.
- **Changes**:
  - Requested clearing `request_full_refresh()` when closing Quickbar, Reader modals, and Library sheet; forced single clearing `GC16` refresh inside `EspHal::request_screen_change()`.
  - Replaced dead `epd_rail_autocut` UI switches with honest read-only hardware auto-off status in `display_settings_screen.cc` and `settings_system.cc`, and updated `EspHal::set_epd_rail_autocut()` comment.
  - Removed embedded `NotoSansBengali-Regular.ttf.gz` from `avocado_sources.cmake`, `app_main.cc`, and `apply_overlay.py` (user supplies custom Bangla/English/Arabic fonts on `/sdcard/fonts/`; HarfBuzz shaping preserved).
  - Updated `app_fonts_chrome.cc`: guarded `/usr/share/fonts/noto/...` probes with `#ifndef ESP_PLATFORM` and simplified LVGL UI fallback chain (`attach_script_fallbacks`) to English-only while keeping custom SD font resolution for HarfBuzz shaping.
  - Added lazy `AvocadoApp::ensure_dict_open()` / `dict_attempted_` and removed eager `dict_.open()` from `AvocadoApp::init()`.
  - Updated `apply_overlay.py`: lowered `epd_refresh.cc` screen-change coalesce delay `15000` → `3000 µs`, stripped `cff`/`psaux`/`psnames`/`pshinter` from staged `freetype_modules.h` (keeping TrueType/SFNT/autofit/smooth/raster1), and gated `BOARD_TOUCH_UPGRADE_ON_BOOT` behind `AVOCADO_TOUCH_FW_UPGRADE=1` (default `0`).
  - Lowered `firmware/sdkconfig.avocado` log level from `WARN` (2) to `ERROR` (1).
  - Shortened `suggested_idle_ms()` post-tap fast-poll window `1500u` → `350u` and fixed stale `priority-24` comment to `priority-12`.
  - Bumped `VERSION` and `avocado/hal/avocado_hal.h` to `0.8.17`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/ui/avocado_app.h`, `avocado/ui/app/{app_core.cc,app_fonts_chrome.cc}`, `avocado/ui/apps/{apps_menu_screen.cc,flashcards_calc_screen.cc}`, `avocado/ui/display/display_settings_screen.cc`, `avocado/ui/library/library_sheet.cc`, `avocado/ui/quickbar/quickbar_overlay.cc`, `avocado/ui/reader/{reader_screen.cc,reader_modal_sheets.cc,reader_selection_sync.cc}`, `avocado/ui/settings/settings_system.cc`, `avocado/ui/transfer/companion_api.cc`, `firmware/sdkconfig.avocado`, `firmware/overlay/main/{app_main.cc,avocado_sources.cmake,hal/esp_hal_display.cc}`, `firmware/tools/apply_overlay.py`
- **Verification**: `make -j$(nproc) test && make -j$(nproc) test-epub test-net test-ui` (PASS, all 12 suites + UI smoke test); `./firmware/tools/build_firmware.sh` (exit 0, `avocado-app-v0.8.17.bin` = `0x3732e0` / `31%` free). Hardware NOT flashed.

## [v0.8.16] — 2026-12-27
- **Agent / Author**: Antigravity AI (firmware size audit & optimization)
- **Summary**: Cut ESP32-S31 firmware image size by **498.5 KiB** (`0x434e30` → `0x3b8400`, `4.21 MiB` → `3.72 MiB`, free space in 5 MiB OTA slot **`16%` → `26%`**) with zero feature loss and full Bangla, English, and Arabic rendering preserved.
- **Root Cause**:
  - `upstream/cloudzao/sdkconfig.defaults` pulled in `CONFIG_FATFS_CODEPAGE=936` (174 KB FatFS GBK table + 49 KB CloudZao `fatfs_cp936.c` duplicate = 218 KB), `CONFIG_COMPILER_CXX_RTTI=y`, level-2 assert strings, FreeRTOS trace/stats profiling, `CONFIG_ESP_ERR_TO_NAME_LOOKUP=y`, LVGL asserts, `lv_font_montserrat_28`, and NimBLE info/error-name logs.
  - `avocado_logo_img.h` defined `static const uint8_t avocado_logo_map[]` (19.6 KB) and `avocado_mini_map[]` in a header, duplicating both in `home_screen.cc` and `sleep_screen.cc`.
  - HarfBuzz compiled at `-O2` without disabling unused APIs (`subset`, `var`, `color`, `draw`, `paint`, `meta`, `style`, `name`, `bitmap`), `avocado_sources.cmake` forced `-O2` on 10 large files instead of only tight hot loops, `freetype_modules.h` included unused `ft_svg_renderer_class`, and WebDrop HTML/CSS/JS (24 KB) was stored uncompressed in `.rodata`.
- **Changes**:
  - Moved `avocado_logo_map` and `avocado_mini_map` into `avocado/ui/theme/avocado_logo_img.cc` (`extern` descriptors in header) and removed 15 unused `#include "avocado_logo_img.h"` lines.
  - Replaced `std::stoull` `try/catch` in `avocado/engine/epub/library_model.cc` with `std::strtoull` + `errno` checks so all `avocado/` + `hal/` sources compile with `-fno-exceptions;-fno-rtti`.
  - Updated `firmware/sdkconfig.avocado`: `CONFIG_FATFS_CODEPAGE=437`, `CONFIG_COMPILER_CXX_RTTI=n`, `CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_SILENT=y`, `CONFIG_ESP_ERR_TO_NAME_LOOKUP=n`, FreeRTOS trace/stats OFF, `CONFIG_BT_NIMBLE_LOG_LEVEL_NONE=y`, `CONFIG_BT_NIMBLE_PRINT_ERR_NAME=n`, LVGL asserts OFF, `CONFIG_LV_FONT_MONTSERRAT_28=n` (fallback -> `lv_font_get_default()`).
  - Updated `firmware/overlay/components/harfbuzz/CMakeLists.txt` to `-Os` + unused-table flags while keeping full Bengali (`bng2`/`beng`), Arabic (`arab`), Latin, and CFF/`.otf` shaping (`libharfbuzz.a`: 361 KB → 251 KB).
  - Updated `firmware/overlay/main/avocado_sources.cmake`: added `avocado_logo_img.cc`, removed obsolete `ff_oem2uni`/`ff_uni2oem` `--undefined` flags, applied `-fno-exceptions;-fno-rtti`, and kept `-O2` only on `page_renderer_blit.cc`, `zip_reader.cc`, and `audiobook_player.cc`.
  - Gzipped `kDropHtml` into `main/assets/web/web_drop.html.gz` at stage time (`apply_overlay.py`, `web_drop_assets.h`, `web_drop_server.cc`), stripped unused `ft_svg_renderer_class` from staged `freetype_modules.h`, and guarded CloudZao `simple_uart.hpp` `try/catch` with `#ifdef __cpp_exceptions`.
  - Bumped `VERSION` and `avocado/hal/avocado_hal.h` to `0.8.16`.
- **Files Modified**: `VERSION`, `Makefile`, `CHANGELOG.md`, `AGENTS.md`, `avocado/hal/avocado_hal.h`, `avocado/engine/epub/library_model.cc`, `avocado/engine/transfer/{web_drop_assets.h,web_drop_server.cc}`, `avocado/ui/avocado_keyboard.cc`, `avocado/ui/theme/{avocado_logo_img.h,avocado_logo_img.cc}`, 15 UI `.cc` files (unused logo includes removed), `firmware/sdkconfig.avocado`, `firmware/overlay/components/harfbuzz/CMakeLists.txt`, `firmware/overlay/main/avocado_sources.cmake`, `firmware/tools/apply_overlay.py`
- **Verification**: `make -j$(nproc) test` (all 12 suites incl. English/Bangla/Arabic EPUB shaping & headless simulator PASS), `make -j$(nproc) test-epub test-net test-ui` (PASS), and `./firmware/tools/build_firmware.sh` (`avocado-app-v0.8.16.bin`: `0x3b8400` bytes / `26%` free, **-498.5 KiB** saved vs `v0.8.15`).

---

## [v0.8.15] — 2026-12-27
- **Agent / Author**: Antigravity AI (modular codebase & test suite refactor)
- **Summary**: Split all monolithic UI, engine, ESP32 HAL, and unit test files into cohesive subsystem folders (`<= 1,000` lines each), expanded unit test coverage to 12 focused suites across 5 groups with `tests/test_common.h`, and codified folder/size/testing rules in `AGENTS.md` and `docs/ARCHITECTURE.md`.
- **Root Cause**: `avocado_app.cc` (9,705 lines), `avocado_reader_ui.cc` (3,660), `avocado_apps_ui.cc` (3,416), `avocado_esp_hal.cc` (2,341), `avocado_settings_ui.cc` (2,097), `page_renderer.cc` (1,730), `epub_book.cc` (1,512), `web_drop_server.cc` (1,439), `avocado_display_ui.cc` (1,387), `test_epub_engine.cc` (1,411), and `test_stage4.cc` (941) were too large for safe navigation, review, and targeted testing, and `avocado/ui/` had unused empty feature directories.
- **Changes**:
  - Split UI into `avocado/ui/{app,home,quickbar,library,reader,audiobook,transfer,apps,display,settings}/` (35 `.cc` files, all `< 1,000` lines) with shared `*_internal.h` headers and expanded `avocado/ui/avocado_ui_helpers.{h,cc}` (`paper/card/rule/muted/ink`, `section_header`, `format_mmss`, `format_bytes_short`, preserving `kShellStatusH = 62` vs `kStatusH = 56`).
  - Extracted `AvocadoApp::build_reader_sub_header()` into `reader_modals.cc` (shared by `reader_modal_hub.cc` and `reader_modal_sheets.cc`).
  - Split `firmware/overlay/main/avocado_esp_hal.cc` into `firmware/overlay/main/hal/{esp_hal_display,esp_hal_radio,esp_hal_system,esp_hal_audio,esp_hal_http_ota}.cc` + `esp_hal_internal.h`.
  - Split `web_drop_server.cc` (`web_drop_assets.h`, `web_drop_validation.cc`, `web_drop_server.cc`), `epub_book.cc` (`epub_internal.h`, `epub_xml.cc`, `epub_book.cc`), and `page_renderer.cc` (`page_renderer_internal.h`, `page_renderer_text.cc`, `page_renderer.cc`, `page_renderer_blit.cc`).
  - Reorganized `tests/` into 12 focused suites under `tests/{core,epub,audio,net,ui}/` sharing `tests/test_common.h` (`TempDir`, `StubHal`, `TEST_CHECK`, `TEST_CASE`), adding tests for `avocado_util.h` JSON/URL/path edge cases, corrupt EPUB/StarDict/WAV resilience, chunked HTTP (`501`) and backslash path-traversal blocking, leap-day serial math, missing-dir scans, empty-string/4-byte-UTF-8 keyboard handling, and glyph-cache eviction under load.
  - Fixed overflow/wraparound bugs caught by the new `test_util_security` suite in `avocado_util.h`: `json_extract_int()` now enforces `errno != ERANGE` and `INT_MIN..INT_MAX`, `json_extract_u64()` rejects leading `'-'` and `ERANGE`, and `json_extract_float()` rejects `ERANGE` / non-finite values.
  - Updated `Makefile` (with `test-core`, `test-epub`, `test-audio`, `test-net`, `test-ui` targets), `firmware/overlay/main/avocado_sources.cmake`, `VERSION`, `avocado/hal/avocado_hal.h`, `AGENTS.md` (Rules 20–23), and `docs/ARCHITECTURE.md`.
- **Files Modified**: `VERSION`, `Makefile`, `AGENTS.md`, `CHANGELOG.md`, `docs/ARCHITECTURE.md`, `avocado/hal/avocado_hal.h`, `avocado/ui/avocado_app.h`, `avocado/ui/avocado_ui_helpers.{h,cc}`, `avocado/ui/{app,home,quickbar,library,reader,audiobook,transfer,apps,display,settings}/*`, `avocado/engine/epub/{epub_internal.h,epub_xml.cc,epub_book.cc,page_renderer_internal.h,page_renderer_text.cc,page_renderer.cc,page_renderer_blit.cc}`, `avocado/engine/transfer/{web_drop_assets.h,web_drop_validation.cc,web_drop_server.cc}`, `firmware/overlay/main/avocado_sources.cmake`, `firmware/overlay/main/hal/*`, `tests/test_common.h`, `tests/{core,epub,audio,net,ui}/*`
- **Verification**: `make -j$(nproc) test`, `make test-asan`, and `./firmware/tools/build_firmware.sh`.

---

## [v0.8.14] — 2026-12-27
- **Agent / Author**: Antigravity AI (`/ponytail:ponytail-audit` + full remediation)
- **Summary**: Moved repository to `/home/fiamanillah/Projects/metalio-minimal-fw` and fixed audited security, OTA, concurrency, storage, parser, audio, deduplication, and performance issues.
- **Root Cause**:
  - `WebDropServer` exposed LAN endpoints (including `/api/ota` and `/config`) with no authentication, `EspHal::ota_apply_file()` rebooted before HTTP 200 was sent and left `ota_update.bin` on SD, and shared caches (`cached_library_books_`, `library_index_`, `progress_store_`, `category_store_`, `ota_pending_msg_`) were mutated across the `web_drop` and UI threads without locking.
  - `BookProgressStore::save()` stamped `updated_ts = now` on disk even for reset (`0%`) books; `.pos`/`.eidx`/`.pidx` and audiobook resume hashes used only `filename()`; reverse Categories sorting returned `!ci_less` (violating strict weak ordering); `atomic_replace_file()` removed `dst` before `rename` on ESP32 FatFS; directory scans reused loop `error_code`.
  - `EspHal` audio/mic stop polled non-atomic `TaskHandle_t` with short timeouts and `http_download_file()` checked stale `errno == EAGAIN` and mixed auto/manual redirects without dropping `Authorization` on cross-host hops.
  - Hand-rolled JSON parsers broke on `\n`, embedded keys, and nested braces; `WebDropServer` rejected `.m3u`/`.m3u8` and used a 4-column grid for 5 tabs; `StarDict` ignored `inflate()` errors and truncated 64-word blocks; `VoiceRecorder` duplicated `parse_wav_chunks()` and accepted non-16-bit PCM; `AudiobookPlayer` hardcoded a 24 KB refill threshold.
- **Changes**:
  - Moved repo to `/home/fiamanillah/Projects/metalio-minimal-fw`, updated path references (`AGENTS.md`, `docs/flashing-and-recovery.md`, `tools/convert_dict_to_bangla.py`), and synced `VERSION` + `avocado_hal.h` to `0.8.14`.
  - Added per-session 6-digit pairing token auth + PIN login page + QR `?token=` + `EspDoneState` refcounted stop + per-request deadline + `.m3u`/`.m3u8` validation + CSS fixes (`web_drop_server.{h,cc}`, `avocado_app.cc`).
  - Added `Hal::reboot()` deferred 1.2 s after OTA HTTP 200, verified `esp_app_desc_t` project name in `EspHal::ota_apply_file()`, deleted staged `ota_update.bin`, locked `companion_mu_` and `incoming_mu_` across shared UI/API paths, added completion semaphores in `EspHal` audio/mic tasks, and fixed `http_request()`/`http_download_file()` redirect & `errno` handling (`avocado_hal.h`, `avocado_esp_hal.{h,cc}`, `avocado_app.{h,cc}`).
  - Fixed reset `updated_ts=0` persistence, switched progress/cache/audio keys to `media_rel_key()` with legacy fallback, fixed strict weak ordering in `library_model.cc`, added `.bak` fallback in `atomic_replace_file()`, and isolated per-entry `std::error_code` across scans (`avocado_paths.cc`, `book_progress.cc`, `book_cache.cc`, `library_model.cc`, `audiobook_player.cc`).
  - Unified JSON/URL/hash/extension helpers in `avocado_util.h`, updated `avocado_config.cc`/`kosync.cc`/`gdrive_client.cc`, fixed `StarDict` dictzip/block handling, removed duplicate `parse_wav_chunks()` + enforced 16-bit PCM, sized `AudiobookPlayer` buffer dynamically for 600 ms, deduplicated `PageRenderer` decoders via `CoverCache::decode_to_gray`, extracted `populate_opf_meta()` + zero-alloc `find_ci()` in `epub_book.cc`, reused `hb_buffer_t`/`hb_font_t` in `UiShaper`, and cached `alpha_lut` + incremental glyph eviction in `PageRenderer`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `AGENTS.md`, `docs/flashing-and-recovery.md`, `tools/convert_dict_to_bangla.py`, `avocado/hal/avocado_hal.h`, `avocado/core/{avocado_util.h,avocado_paths.cc,avocado_config.cc}`, `avocado/engine/transfer/{web_drop_server.h,web_drop_server.cc,gdrive_client.cc}`, `avocado/engine/kosync/kosync.cc`, `avocado/engine/stardict/stardict.cc`, `avocado/engine/audio/{audiobook_player.cc,voice_recorder.cc}`, `avocado/engine/epub/{book_cache.cc,book_progress.cc,cover_cache.h,cover_cache.cc,epub_book.cc,library_model.cc,page_renderer.cc}`, `avocado/ui/{shaping_label.cc,avocado_app.h,avocado_app.cc}`, `firmware/overlay/main/{avocado_esp_hal.h,avocado_esp_hal.cc}`, `tests/{test_epub_engine.cc,test_stage3.cc,test_stage4.cc}`
- **Verification**: `make -j$(nproc) test` (all 4 suites + headless simulator PASS), `make test-asan` (0 errors, 0 leaks, 0 warnings), and `./firmware/tools/build_firmware.sh`.

---

## [v0.8.13] — 2026-12-26
- **Agent / Author**: Antigravity AI (`/ponytail`)
- **Summary**: Fixed Bluetooth Audio discovery/pairing (e.g. QCY MeloBuds TWS), eliminated slow Audio↔BLE tab switching & infinite BLE rescanning, and clarified Audio vs BLE Page Turner UI.
- **Root Cause**:
  - `EspHal::set_bt_audio_mode(HeadphonesTx)` sent `AT+TX=1`/`AT+MODE=2` immediately after lazy `BluetoothAudio_Init()`, racing with `BluetoothAudio`'s background `ModeWorker` which overwrote the chip back to Mode 1 (`AT+RX=2`/`AT+MODE=1`) so `AT+INQUIRING` returned zero devices.
  - `EspHal::on_bt_uart_rx()` checked `CONNECTED` before `DISCONNECT`, causing `"DISCONNECTED"` to falsely set connected state; inquiry waited only 6s (too short for Classic BT TWS discovery); `connect_bt_audio()` stored raw MAC in `bt_audio_name_` and didn't send A2DP music routing (`AT+BTSCO=0` / `AT+PP=1`).
  - `EspHal::scan_ble_devices()` only read the cached snapshot without triggering `BlePageTurnerScan()`, while `render_bluetooth_settings()` pushed duplicate history on tab switches, ran synchronous `disconnect_bt_audio()` / `scan_ble_devices()` on the LVGL UI thread, and auto-restarted BLE scanning in an endless loop whenever `ble_on && ble_devices_.empty()`.
- **Changes**:
  - Synchronized `set_bt_audio_mode(HeadphonesTx)` with `BluetoothAudio_WaitModeReady(3500)`, added `SET MODE ERR` fast-retry + rail recovery, extended Classic BT inquiry wait to 14s (early exit on `INQ COMPLETE`, retry `AT+INQUIRING` at 2.5s if unacknowledged) and connect wait to 15s with A2DP `AT+BTSCO=0`/`AT+PP=1` (`firmware/overlay/main/avocado_esp_hal.{h,cc}`).
  - Added `peek_bt_audio_scan()` & `bt_audio_connected_addr()` (`avocado/hal/avocado_hal.h`) for live 1.2s incremental discovery updates in the Audio tab, and wired `AvocadoTriggerBleScan()` (`firmware/overlay/main/app_main.cc`) into `scan_ble_devices()`.
  - Made Audio↔BLE tab switches non-history in-place redraws, moved Disconnect off the UI thread, removed the endless BLE auto-rescan loop, kept connected BT headphones alive while browsing (`180s` disconnected idle release), and clarified labels (`Audio / Earbuds` vs `Page Turner (BLE)`) (`avocado/ui/avocado_settings_ui.cc`, `avocado/ui/avocado_app.{h,cc}`).
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `firmware/overlay/main/app_main.cc`, `firmware/overlay/main/avocado_esp_hal.{h,cc}`, `avocado/ui/avocado_app.{h,cc}`, `avocado/ui/avocado_settings_ui.cc`
- **Verification**: `make -j$(nproc) test`, `./firmware/tools/build_firmware.sh`, and `esptool` Keep-Settings flash to `/dev/ttyACM0`.

---

## [v0.8.12] — 2026-12-26
- **Agent / Author**: Antigravity AI (`/ponytail`)
- **Summary**: Fixed stale reading progress resurrecting on Home after resetting/marking unread from Book Details (and related cache/sync corner cases), and added low-power native hardware E-Ink directional Wipe page-turn animation (`Wipe` | `Instant` | `Flash`).
- **Root Cause**:
  - `book_detail_reset_progress()` and `book_detail_toggle_finished()` left the open `book_` / `cur_chapter_` / `cur_page_` alive in RAM, so pressing Home (`KeyAction::Home`), Sleep, or Power-Off ran `save_current_progress()` and immediately overwrote `.pos` and `cfg_.current_book_progress` back to the pre-reset percentage.
  - `BookProgressStore::save()` also stamped `updated_ts = now` on reset books (`0%`), sorting them ahead of in-progress books, and `book_detail_reset_progress()` left `finished`/`reading_seconds` intact and kept the reset book pinned as Home's #1 active book.
- **Changes**:
  - Added `close_book_if_matches()` and `select_next_active_book()` (`avocado/ui/avocado_apps_ui.cc`, `avocado/ui/avocado_app.h`) and wired them into `book_detail_reset_progress()`, `book_detail_toggle_finished()`, `book_detail_delete()`, and `/api/sync/delete-book-sync` (`avocado/ui/avocado_app.cc`).
  - Guarded `save_current_progress()` on Home, Sleep, and Power-Off so stale non-Reader RAM state never resurrects cleared progress; preserved `ts = 0` for explicitly reset books in `BookProgressStore::save()` (`avocado/engine/epub/book_progress.cc`).
  - Added `Hal::request_page_turn(direction, wipe_effect)` backed by native single-pass EPDiy `EpdEffect::Wipe` + `EpdRequestPageTurn` (`avocado/hal/avocado_hal.h`, `firmware/overlay/main/avocado_esp_hal.{h,cc}`) with configurable `turn_effect` (`Wipe` | `Instant` | `Flash`) in Reader Page-Turn settings (`avocado/core/avocado_config.{h,cc}`, `avocado/ui/avocado_reader_ui.cc`, `avocado/ui/avocado_app.cc`).
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/core/avocado_config.{h,cc}`, `avocado/engine/epub/book_progress.cc`, `avocado/hal/avocado_hal.h`, `firmware/overlay/main/avocado_esp_hal.{h,cc}`, `avocado/ui/avocado_app.{h,cc}`, `avocado/ui/avocado_apps_ui.cc`, `avocado/ui/avocado_reader_ui.cc`, `tests/test_epub_engine.cc`
- **Verification**: `make -j$(nproc) test`, `./firmware/tools/build_firmware.sh`, and `esptool` Keep-Settings flash to `/dev/ttyACM0`.

---

## [v0.8.11] — 2026-12-26
- **Agent / Author**: Antigravity AI (`/ponytail`)
- **Summary**: Added configurable frontlight auto-off with reading delay, renamed `"EPD HV Rail Auto-Cut"` to `"Screen Power Saver"`, hid lock screen bars completely when overlays are off, added Quick Controls Settings shortcut, sped up chapter transitions via next-chapter page-0 pre-pagination/pre-render + prev-chapter O(1) cache, and preserved reading progress with a `"Resume Reading"` pill when opening a book from Clippings/Highlights.
- **Root Cause**:
  - Frontlight auto-off was hardcoded to 120s across all screens including Reader.
  - `render_sleep()` unconditionally drew `top_pill` over background images even when Clock and Battery overlays were OFF.
  - Chapter-crossing turns cleared `page_cache_`, ran `paginate_begin` for 3 pages synchronously, and rasterized page 0 synchronously.
  - Jumping from Clippings/Highlights called `open_book_path` + `jump_to_chapter`, immediately overwriting `book_prog_` progress.
- **Changes**:
  - Added `fl_auto_off`, `fl_timeout_sec`, and `fl_keep_on_reading` (`avocado/core/avocado_config.{h,cc}`, `avocado/ui/avocado_app.cc`, `avocado/ui/avocado_settings_ui.cc`).
  - Renamed `"EPD HV Rail Auto-Cut"` to `"Screen Power Saver"` (`avocado/ui/avocado_settings_ui.cc`).
  - Gated lock screen `top_pill` and `bcard` strictly on active overlays + added `"Hide All"` shortcut (`avocado/ui/avocado_app.cc`, `avocado/ui/avocado_display_ui.cc`).
  - Added Settings icon button left of Close in Quick Controls (`avocado/ui/avocado_app.cc`).
  - Reduced `paginate_begin` synchronous work to `target_page + 1`, added `preload_chapter_first_page` / `adopt_preloaded_chapter` (`avocado/engine/epub/page_renderer.{h,cc}`), pre-rendered next-chapter page 0 into `page_cache_` (`kPageCacheSlots = 5`), and added O(1) previous-chapter swap cache (`avocado/ui/avocado_app.{h,cc}`, `avocado/ui/avocado_reader_ui.cc`).
  - Added clipping-visit peek mode (`open_book_at_clipping`, `jump_to_clipping_in_reader`, `resume_reading_from_clipping`) keeping real progress intact and displaying a floating `"Resume Reading · XX%"` pill (`avocado/ui/avocado_app.{h,cc}`, `avocado/ui/avocado_reader_ui.cc`, `avocado/ui/avocado_apps_ui.cc`).
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/core/avocado_config.{h,cc}`, `avocado/engine/epub/page_renderer.{h,cc}`, `avocado/ui/avocado_app.{h,cc}`, `avocado/ui/avocado_reader_ui.cc`, `avocado/ui/avocado_apps_ui.cc`, `avocado/ui/avocado_display_ui.cc`, `avocado/ui/avocado_settings_ui.cc`
- **Verification**: `make -j$(nproc) test`, `./firmware/tools/build_firmware.sh`, and `esptool` Keep-Settings flash to `/dev/ttyACM0`.

---

## [v0.8.10] — 2026-12-26
- **Agent / Author**: Antigravity AI (`/ponytail`)
- **Summary**: Added `POST /api/book/meta` sidecar persistence (`/sdcard/metalio/e-ink/settings/book_meta.tsv`) and merged saved sidecar overrides into `GET /api/book/meta` so missing metadata synced from the mobile app persists on the reader safely without mutating EPUB files.
- **Root Cause**: Reader EPUBs missing ISBN/publisher/synopsis/page counts had no write-back channel when the companion app filled missing fields online or via user edits.
- **Changes**:
  - Added `POST /api/book/meta?path=...` writing sanitized TSV records into `settings/book_meta.tsv` and merged non-empty sidecar fields into `GET /api/book/meta` (`avocado/ui/avocado_app.cc`).
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/ui/avocado_app.cc`
- **Verification**: `make -j$(nproc) test`, `./firmware/tools/build_firmware.sh`, and `esptool` flash to `/dev/ttyACM0`.

---

## [v0.8.9] — 2026-12-26
- **Agent / Author**: Antigravity AI (`/ponytail`)
- **Summary**: Extended EPUB OPF metadata extraction (`publisher`, `publish_year`, `isbn`, `description`), added `GET /api/book/meta`, and served accurate image MIME types in `/api/fs/download`.
- **Root Cause**:
  - Device fallback metadata lacked `publisher`, `isbn`, `description`, and `estimated_pages` when public API lookup was unavailable.
  - `/api/fs/download` previously served `.bmp`, `.jpg`, and `.png` wallpapers/screenshots as `application/octet-stream`.
- **Changes**:
  - Extracted `dc:publisher`, `dc:date` year, `dc:identifier` (ISBN), and `dc:description` into `BookMeta` (`avocado/engine/epub/epub_book.{h,cc}`).
  - Added `GET /api/book/meta?path=...` (`avocado/ui/avocado_app.cc`) returning complete OPF metadata + chapter-byte page count estimate.
  - Served `image/bmp`, `image/jpeg`, `image/png`, and `text/plain` MIME types in `WebDropServer` (`/api/fs/download`).
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/engine/epub/epub_book.{h,cc}`, `avocado/engine/transfer/web_drop_server.cc`, `avocado/ui/avocado_app.cc`
- **Verification**: `make -j$(nproc) test`, `./firmware/tools/build_firmware.sh`, and `esptool` flash to `/dev/ttyACM0`.

---

## [v0.8.8] — 2026-12-26
- **Agent / Author**: Antigravity AI (`/ponytail`)
- **Summary**: Added paginated `offset` / `limit` slicing to `GET /api/library` so the Android Companion App loads libraries incrementally without spiking ESP32-S31 heap or SD I/O.
- **Root Cause**: `GET /api/library` previously serialized every book on the SD card in a single response regardless of library size.
- **Changes**:
  - Updated `AvocadoApp::handle_companion_api()` (`avocado/ui/avocado_app.cc`) to accept optional `offset` and `limit` query parameters on `/api/library` (defaulting to full list when omitted for web UI backward compatibility).
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/ui/avocado_app.cc`
- **Verification**: `make -j$(nproc) test`, `./firmware/tools/build_firmware.sh`, and `esptool` flash to `/dev/ttyACM0`.

---

## [v0.8.7] — 2026-12-26
- **Agent / Author**: Antigravity AI (`/ponytail`)
- **Summary**: Fixed Wi-Fi Hotspot (SoftAP) crashes and `WebDropServer` thread/pool bottlenecks, and added KoSync cross-sync progress & hash endpoints for the Android Companion App.
- **Root Cause**:
  - `EspHal::set_wifi_hotspot(true)` called `WifiStation::SetUserEnabled(true)`, launching `WifiStation::Start()` and an async STA scan milliseconds before `WifiRadio::StartAccessPoint()` paused STA and switched to `WIFI_MODE_AP`.
  - `WebDropServer` ran with an 8 KB task stack, reallocated 16 KB socket buffers per request, duplicated response bodies in `send_response()`, and deleted `esp_done_sem_` on stop timeout while `serve_task_entry` could still touch it.
  - `process_transfer_start_tick()` ran store saves (`flush_pending_saves`, `stats_store_.save()`, `library_index_.save()`) inside `transfer_start_job_.worker` concurrently with the LVGL UI thread.
- **Changes**:
  - **Hotspot & Radio Race Fix (`firmware/overlay/main/avocado_esp_hal.cc`, `firmware/tools/apply_overlay.py`)**: Stopped STA cleanly before SoftAP, removed unnecessary `WifiStation::Start()` during SoftAP startup, and bumped `avocado_ntp` stack to 6144 bytes.
  - **WebDropServer Pool & Crash Fixes (`avocado/engine/transfer/web_drop_server.{h,cc}`)**: Bumped `web_drop` task stack to 16384 bytes, pooled one 16 KB socket I/O buffer across `serve_loop()`, streamed HTTP headers/bodies without extra body copy, added safe active-client shutdown + semaphore detach on `stop()`, and fast-closed captive portal probes.
  - **Thread-Safe Transfer Flushes & Cross-Sync API (`avocado/ui/avocado_app.cc`)**: Flushed stores strictly on the UI thread prior to spawning `transfer_start_job_.worker`, paused lazy cover pre-caching during HTTP bursts, exposed `"fn_md5"` in `/api/library`, and added `GET /api/book/hash` and `POST /api/sync/progress`.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/engine/transfer/web_drop_server.{h,cc}`, `avocado/ui/avocado_app.cc`, `firmware/overlay/main/avocado_esp_hal.cc`, `firmware/tools/apply_overlay.py`
- **Verification**: `make -j$(nproc) test`, `make test-asan`, `./firmware/tools/build_firmware.sh`, and `esptool` flash to `/dev/ttyACM0`.

---

## [v0.8.6] — 2026-12-26
- **Agent / Author**: Antigravity AI (`/ponytail`)
- **Summary**: Fixed Audiobooks grid title overlap, upgraded Reader clipping & KOReader `.sdr`/`My Clippings.txt` sync, replaced the Library `Authors` tab with centralized `Categories`, and extended `WebDropServer` with full Companion REST APIs for the Android app.
- **Root Cause**:
  - `AvocadoApp::make_ui_text()` used `LV_LABEL_LONG_WRAP` without height/line clamping when `max_lines > 1`, allowing 3-line audiobook titles like `"Quran - Mishari Rashid al-Afasy (Murattal)"` to spill over `sub` at `y = 260`.
  - `reader_highlight_selection()` truncated clippings at 140 chars and did not mark `.sdr`/`My Clippings.txt` for automatic deferred export.
- **Changes**:
  - **Multi-Line Label Clamping & Audiobooks Overlap Fix (`avocado/ui/avocado_app.cc`)**:
    - Updated `make_ui_text()` to measure wrapped text height via `lv_text_get_size()` and switch to `LV_LABEL_LONG_DOT` with exact `max_lines` height when overflowing, keeping 1–2 line cards naturally sized with zero overlap.
    - Adjusted `render_audiobooks()` grid `sub` anchor to `y = 264`.
  - **Clippings Fix & KOReader Sync (`avocado/engine/epub/book_progress.{h,cc}`, `avocado/ui/avocado_reader_ui.cc`, `avocado/ui/avocado_apps_ui.cc`)**:
    - Raised highlight/clipping cap from 140 to 2048 chars, added `created_ts`/`note` fields (`highlight_c=` backward-compatible format), renamed the reader selection action to `Clip`, and added deferred `clippings_dirty_` flushing to `My Clippings.txt` + `<book>.sdr/metadata.epub.lua` gated on `!hal_.epd_busy()`.
    - Added `BookProgressStore::remove_record_and_sdr()` and `list_all_records()`.
  - **Centralized Categories & Genres (`avocado/engine/epub/epub_book.{h,cc}`, `library_model.{h,cc}`, `avocado/ui/avocado_app.{h,cc}`)**:
    - Replaced `LibraryTab::Authors` with `LibraryTab::Categories` (`Books | Categories | Folders`), added `CategoryStore` (`settings/categories.tsv`) with fallback resolution (`categories.tsv` -> `series` -> `dc:subject` -> subfolder -> `"Uncategorized"`), and added `dc:subject` genre extraction into `library_index.tsv` (`v3`).
  - **Companion REST APIs (`avocado/engine/transfer/web_drop_server.{h,cc}`, `avocado/ui/avocado_app.cc`)**:
    - Added `WebDropServer::ApiCallback` and `AvocadoApp::handle_companion_api()` exposing `/api/library`, `/api/book/cover`, `/api/categories`, `/api/clippings`, `/api/clippings/delete`, `/api/sync/delete-book-sync`, `/api/stats`, and `/api/settings` (GET/POST), with zero idle radio or background CPU cost.
- **Files Modified**: `VERSION`, `CHANGELOG.md`, `avocado/hal/avocado_hal.h`, `avocado/engine/epub/epub_book.{h,cc}`, `avocado/engine/epub/book_progress.{h,cc}`, `avocado/engine/epub/library_model.{h,cc}`, `avocado/engine/transfer/web_drop_server.{h,cc}`, `avocado/ui/avocado_app.{h,cc}`, `avocado/ui/avocado_reader_ui.cc`, `avocado/ui/avocado_apps_ui.cc`, `simulator/main_sim.cc`, `tests/test_epub_engine.cc`, `tests/test_stage4.cc`.
- **Verification**: `make -j$(nproc) test`, `make test-asan` (0 warnings, 0 leaks/UB), visual PNG check of `audiobooks_grid_preview.png`, `library_categories_preview.png`, `reader_selection_preview.png`, and `./firmware/tools/build_firmware.sh`.

---

## [v0.8.5] — 2026-12-25
- **Agent / Author**: Antigravity AI (`/ponytail`)
- **Summary**: Rendered a clear "Powered Off" status badge & wake hint over the user's wallpaper on deep-sleep/manual power-off, and eliminated new-book page-turn stalls by replacing UI-blocking whole-book indexing with a priority-ordered 4-page (`+1, -1, +2, -2`) race-to-sleep pre-render cache.
- **Root Cause**:
  - Auto power-off and manual `KeyAction::PowerOff` called `hal_.power_off()` immediately without painting a Powered Off state, leaving either a stale Sleep clock or a frozen active screen.
  - On new books without `.pidx`, `AvocadoApp::tick()` ran synchronous full-chapter `renderer_.paginate()` (`next_bg_index_chapter_`) directly on `lv_epdiy_tick` (often at 53 MHz), blocking touch/page turns for 1–4 s and wasting battery on unread chapters.
  - The old 2-slot `page_cache_` only started filling *after* the entire current chapter finished paginating (`if (!pagination_complete()) ... else if (...)`), causing 100% cache misses on long chapters, and `suggested_idle_ms()` dropped to 500 ms before the cache filled.
- **Changes**:
  - **Powered Off Wallpaper & Message (`avocado/ui/avocado_app.{h,cc}`)**:
    - Added shared `begin_power_off()` used by both auto power-off and `KeyAction::PowerOff` (remounting SD/fonts cleanly if waking from parked standby sleep), rendering `render_sleep()` with `sleep_is_poweroff_ = true` and deferring `hal_.power_off()` until EPD commit completes (`>= 350 ms` and `!hal_.epd_busy()`).
    - Updated `render_sleep()` to keep the user's wallpaper/book cover while displaying `POWERED OFF` (no stale clock) in the top capsule and `"Powered Off · Hold Power to turn on"` in the bottom card (and fallback minimal styles).
  - **4-Page Cache & Race-to-Sleep Speed Boost (`avocado/ui/avocado_app.{h,cc}`, `avocado/ui/avocado_reader_ui.cc`)**:
    - Removed the UI-blocking whole-book `next_bg_index_chapter_` pagination loop; `.pidx` now records exact page counts naturally per visited chapter while `estimate_book_page_progress()` computes O(1) total pages from ZIP byte sizes.
    - Expanded `page_cache_` to 4 slots (`+1, -1, +2, -2`), prioritizing adjacent pre-renders *before* finishing long-chapter pagination and reusing the consumed slot for `(last_rendered_chapter_, last_rendered_page_)` on every cache hit.
    - Added `reader_has_pending_cache_work()` to `suggested_idle_ms()` (`15 ms` burst while filling the 4 adjacent pages inside the existing 1.5 s 320 MHz active window, then dropping immediately to `500 ms` / 40–53 MHz idle for better battery life).
    - Fixed `render_reader()` to check `page_cache_` and use incremental `paginate_begin()` on size mismatch, and generalized `reader_start_page_peek()` across all 4 cache slots.
- **Files Modified**:
  - `CHANGELOG.md`
  - `VERSION`
  - `avocado/hal/avocado_hal.h`
  - `avocado/ui/avocado_app.h`
  - `avocado/ui/avocado_app.cc`
  - `avocado/ui/avocado_reader_ui.cc`
  - `simulator/main_sim.cc`
- **Verification**: `make -j$(nproc) test`, `make test-asan` (0 warnings, 0 leaks/UB), visual check of `poweroff_wallpaper_preview.bmp`, `./firmware/tools/build_firmware.sh`, and Keep-Settings flash (`v0.8.5`) to `/dev/ttyACM0`.

---

## [v0.8.4] — 2026-12-25
- **Agent / Author**: Antigravity AI
- **Summary**: Fixed recurring rapid-flashing & black-inverted screen lockup (`epd_lcd: stream fault reason=2`), eliminated post-sleep CPU/EPD bus hazards, gated periodic I2C/SD work during EPD scans, cleaned all `-Wall -Wextra` warnings, and established mandatory agent change tracking.
- **Root Cause**:
  - Live `/dev/ttyACM0` serial logs captured `E epd_lcd: stream fault reason=2 phase=6/48 line=575/684` (physical scanline 575/684 on the 90°-rotated 1216×684 panel matches the ~16–25% vertical band; `phase=6/48` of GC16 is the black-inversion phase).
  - `reason=2` (`EPD_DRAW_EMPTY_LINE_QUEUE`) occurred because `VibrationWorker` (`vibe_output`, `vibration.cc`) ran at FreeRTOS priority **24** (`== epd_prep`) with `tskNO_AFFINITY`, waking via `ESP_TIMER_ISR` 35–70 ms after a tap and running blocking I2C writes (`pca9555_set_value`), starving `epd_prep`.
  - Compounding factors: `epd_prep` task stacks lived in PSRAM competing with ~74 MB/s framebuffer DMA reads; `line_queue` had only 32 lines (~1 ms cushion); `epd_clear_checked()` executed 3×23 = **69** violent strobe flashes on every underrun recovery (up to 138 if recovery also underran) with no fast `MODE_DU` fallback; `avocado_s31_standby_sleep_once()` restored the EPD bus before waking `PowerPolicy` and `power_policy_cpu.cc` trusted cached `s_cpu_applied_mhz` without checking real hardware frequency; periodic SD flushes, `set_power_mode()` config saves, and RTC/battery I2C polls ran concurrently with active EPD scans.
- **Changes**:
  - **EPD Real-Time Hardening (`firmware/tools/apply_overlay.py`)**:
    - Lowered `VibrationWorker` (`vibe_output`) priority from `24` to `12` (well below `epd_prep` 24, `epd_refresh` 23, `esp_timer` 22).
    - Moved `epd_prep` task stacks (4 KB × 2) from PSRAM (`MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT`) to internal DRAM (`MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT`, matching `vTaskDeleteWithCaps`).
    - Doubled `epd_prep` `line_queue` depth from `32` to `64` lines per core (keeping `s_prefill_lines = 63` deadlock-free).
    - Marked `lookup_pixels_2ppB_1k` in `lut.c` as `static inline ... IRAM_ATTR`.
    - Reduced `epd_clear_checked()` from 3 cycles × 23 scans (69 strobe flashes) to 1 clean cycle × 13 scans (`5 dark + 6 white + 2 neutral`).
    - Hardened `epd_refresh.cc` scan-underrun recovery with a clean white clear + fast `MODE_DU` fallback if GC16 recovery underruns, preventing the panel from ever remaining stuck inverted black.
  - **Light-Sleep Clock & Bus Recovery (`firmware/tools/apply_overlay.py`)**:
    - In `power_policy_cpu.cc`, verified `power_hw_cpu_freq_get() == mhz` whenever boosting `mhz > 80` so stale cached `s_cpu_applied_mhz` can never leave CPU at 40/53 MHz after light sleep.
    - In `avocado_s31_standby_sleep_once()` (`eink4_plus_power_hw.cc`), called `PowerPolicy::GetInstance().NotifyCpuActivity()` before `epd_board_adapter_bus_restore()` and recorded `S31SleepCheckpoint(S31SleepPhase::Restored, applied)`.
  - **EPD-Busy Contention Gating (`avocado/ui/avocado_app.cc`)**:
    - Deferred non-forced `flush_pending_saves(false)` SD writes when `hal_.epd_busy()` is true.
    - Switched `set_power_mode()` from synchronous `save_config()` to debounced `mark_config_dirty()`.
    - Gated the 15 s RTC clock poll and 60 s I2C battery poll in `AvocadoApp::tick()` on `!hal_.epd_busy()`.
  - **Compiler Warning Cleanup & Version Bump**:
    - Resolved `-Wmissing-field-initializers` (added default initializers to `Paragraph::anchor_ids`/`links` in `avocado/engine/epub/epub_book.h`) and `-Wunused-variable` in `avocado/ui/avocado_reader_ui.cc`.
    - Bumped firmware version to `0.8.4` (`VERSION`, `avocado/hal/avocado_hal.h`).
  - **Documentation & Agent Tracking**:
    - Created `CHANGELOG.md`; updated `AGENTS.md` (Rules 16–19, ESP32-S31 build/flash workflow, Stage 6 completion) and `docs/ARCHITECTURE.md` (full module map + ESP32-S31 EPD real-time & sleep architecture).
- **Files Modified**:
  - `CHANGELOG.md` (new)
  - `AGENTS.md`
  - `docs/ARCHITECTURE.md`
  - `VERSION`
  - `avocado/hal/avocado_hal.h`
  - `avocado/engine/epub/epub_book.h`
  - `avocado/ui/avocado_app.cc`
  - `avocado/ui/avocado_reader_ui.cc`
  - `firmware/overlay/main/avocado_esp_hal.cc`
  - `firmware/tools/apply_overlay.py`
- **Verification**: `make -j$(nproc) test`, `make test-asan` (0 warnings, 0 leaks/UB), `./firmware/tools/build_firmware.sh` (staged patch verification + ESP32-S31 build), and Keep-Settings flash (`0xd000` + `0x80000`) to connected Metalio E-Ink 4 Plus (`/dev/ttyACM0`).

---

## [v0.8.3] — 2026-12-25
- **Agent / Author**: Antigravity AI
- **Summary**: Fixed Library → Folders view displaying *"No matching items. Try resetting filters or transferring new books."* when books are organized in SD card subfolders.
- **Root Cause**:
  - `AvocadoApp::refresh_library_cache()` populated `cached_library_books_` without always populating `cached_library_root_dirs_`, and `PathResolver::list_books()` relied on `std::filesystem::relative(..., ec)` which can fail or drop subfolder paths on ESP-IDF FatFS.
- **Changes**:
  - Updated `AvocadoApp::refresh_library_cache()` so `cached_library_root_dirs_` is always populated alongside `cached_library_books_` across `init()`, `set_usb_msc_enabled(false)`, `render_library()`, and `request_open_library()`.
  - Replaced `std::filesystem::relative(..., ec)` with zero-syscall `lexical_rel_path`, isolated per-entry `std::error_code`, and enabled legacy subfolder lookup in `PathResolver::list_books(sub_dir)`.
  - Added top-level folder synthesis and nested folder deduplication/filtering in `build_library_page()`.
  - Added regression tests in `tests/test_epub_engine.cc` and folder previews in `simulator/main_sim.cc`.
- **Files Modified**:
  - `VERSION`
  - `avocado/hal/avocado_hal.h`
  - `avocado/ui/avocado_app.h`
  - `avocado/ui/avocado_app.cc`
  - `avocado/core/avocado_paths.cc`
  - `avocado/engine/epub/library_model.cc`
  - `avocado/engine/audio/audiobook_player.cc`
  - `avocado/engine/transfer/web_drop_server.cc`
  - `tests/test_epub_engine.cc`
  - `simulator/main_sim.cc`
- **Verification**: `make -j$(nproc) test`, `make test-asan`, visual check of `library_folders_preview.bmp` (5 Folders) and `library_folder_english_preview.bmp` (3 Books), `./firmware/tools/build_firmware.sh`, and Keep-Settings flash (`v0.8.3`) to `/dev/ttyACM0`.
