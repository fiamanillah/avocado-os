# AGENTS.md — AI Agent Guide & Project Rules for `avocado.`

> Read this file first before modifying any code in `/home/fiamanillah/Projects/metalio-minimal-fw/`.
> For the full subsystem and file-by-file map, see [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).
> For the chronological agent change log, see [`CHANGELOG.md`](CHANGELOG.md) (mandatory update on every change — Rule 16).

---

## 1. Project Identity & Hardware Target

**`avocado.`** is a minimal, ultra-low-power, editorial-grade custom E-Ink OS built in C++17 + LVGL 9.5 for the **Metalio E-Ink 4 Plus** (frontlight + Wi-Fi + Bluetooth variant).

| Component | Spec / Driver | Notes |
|---|---|---|
| MCU | **ESP32-S31** | Tight RAM & battery budget — avoid bloat, keep caches bounded |
| Display | **ED047TC2** 4.7" parallel E-Ink, **684 × 1216** (297 PPI), 4-bit (16-level gray) | Portrait native |
| E-Ink PMIC | **TPS65185** | VCOM calibration (`-1600 mV` factory), rail auto-cut after refresh |
| Frontlight | Dual PWM (Warm + Cool) | Global enable + 0–100% brightness + 0–100% warmth |
| Touch | **FT6336U** capacitive | Tap, drag/selection, swipe gestures |
| Buttons | 7 keys (**TCA9555** GPIO expander): Power, Boot/AI, Vol+, Vol−, Bezel Left/Home/Right | Short + Long press remappable with safety guardrails |
| RTC | **PCF8563** | Hardware clock + timezone offset |
| Audio / BT | UART1 BT audio (`AT+MODE=4` sleep, `AT+RX=2` speaker, `AT+TX=1` headphones) + BLE HID page turner | Radios stay **OFF by default** |
| Storage | MicroSD card (**Duoreader-compatible** folder layout) | Virtual SD card at `simulator/sim_sdcard/` |

Development runs inside a high-fidelity **Linux SDL2 simulator** (`build-sim/avocado-sim`) with 16-level grayscale quantization, warm/cool frontlight tint, VCOM calibration simulation, and full-refresh flash emulation, and compiles directly for **ESP32-S31** via ESP-IDF v6.1 (`firmware/tools/build_firmware.sh`).

---

## 2. Non-Negotiable Rules & Regulations

### 0. Mandatory ESP32-S31 Low-Power & Performance Feasibility Gate (Priority #1 — Read Before Coding!)
The **Metalio E-Ink 4 Plus** runs on a single constrained battery-powered **ESP32-S31** MCU over slow SPI/SDMMC microSD (FatFS) and high-latency E-Ink refreshes. **Battery life, responsiveness, and low power always take maximum priority over feature richness.** Before planning or implementing ANY new feature or firmware change, EVERY agent MUST evaluate:
1. **CPU & wakeup budget**: Does it add polling intervals `< 500 ms` while idle, busy-waits (`sleep_for` / spinning loops), or `10 ms` tick wakes during passive audio/network idle? If yes, reject or replace with event-driven wakes or `>= 250 ms` intervals.
2. **microSD / FatFS & RAM budget**: Does it scan directories recursively, open EPUB ZIPs, parse XML/images, or rewrite whole TSV/clipping files synchronously on LVGL UI ticks or hot HTTP handlers? If yes, offload indexing/diffing to the Android companion (`companion/`) or cache compact in-RAM fingerprints (`books_sig`, `state_sig`, `clip_sig`) with deferred atomic writes.
3. **Radio & E-Ink refresh budget**: Keep Wi-Fi/BLE/BT OFF unless explicitly active, throttle HTTP bursts, make all teardowns cooperatively cancellable within `< 500 ms`, and never add extra partial/full panel flashes per user action.
4. **Hard Stop / Pushback Rule**: If a requested feature is fundamentally unsuited for ESP32-S31 hardware constraints (excessive battery drain, sustained Wi-Fi polling, heavy background rendering, unbounded RAM/SD churn, or un-offloadable work), **STOP immediately, warn the user clearly why it harms battery life or responsiveness, and propose a phone-offloaded or low-power alternative instead of implementing it blindly.**

### A. Hardware & Safety Guardrails
1. **Do NOT touch or flash physical hardware** unless the user explicitly asks to enter Stage 6 hardware flashing. Always read `docs/flashing-and-recovery.md` first.
2. **TPS65185 VCOM hard clamp**: VCOM must ALWAYS be clamped to **`[-2400, -1200] mV`** (`-1600 mV` factory default) in both `avocado_config.cc` and `Hal::set_vcom_mv()`. Never allow arbitrary voltages.
3. **7-Key safety guardrails** (`avocado/core/key_bindings.cc`): At least one physical button must retain `KeyAction::SleepWake`, and capacitive bezel keys (`BezelPrev/Home/Next`) must NEVER hold `SleepWake`.
4. **Low-power first**: Wi-Fi, BLE, and BT audio stay **OFF** unless actively used; entering Sleep must stop `WebDropServer`, cut BT audio (`AT+MODE=4`) when idle, and save progress/config.

### B. Performance & Memory Discipline
5. **Zero UI stalls**: Never decode JPEG/PNG covers, wallpapers, or probe EPUB ZIPs synchronously on the UI render path for lists/grids.
   - `LibraryIndex` (`library_index.tsv`) caches book metadata (0 ZIP probes on reload).
   - `CoverCache` caches dithered 4-bit thumbnails to SD `.athm` files with a bounded RAM LRU (`max_mem_entries = 18`) and pin safety (`clear_pins()` on screen teardown).
   - `AvocadoApp::process_lazy_covers_tick()` decodes **at most 1 cover/wallpaper per `tick()`** for `ScreenId::Library` and `ScreenId::WallpaperPicker`.
6. **Button pagination — NO infinite scroll**: Lists with many items (Library, TOC, Marks, Wallpapers, Fonts) MUST use clean button pagination (`‹ Prev | X / Y | Next ›`) + hardware `PrevPage` / `NextPage` keys.
7. **Zero leaks, zero UB, zero compiler warnings & ZERO unused code/variables**:
   - **Never keep unused variables, write-only fields, silenced `(void)var;` locals, dead lambdas/functions, unused `#include`s, or unused named parameters.** Always delete them completely (or omit/comment unused virtual-override parameter names in C++ like `int /*delta*/`) instead of suppressing warnings — unused variables waste ESP32-S31 RAM/flash, cause unexpected compiler errors/warnings across toolchains, and mask disconnected logic or performance regressions.
   - Remove `-Wno-unused-parameter` in C++ verification checks (`-Wall -Wextra -Wunused-variable -Wunused-but-set-variable -Wunused-function`) and verify **0 warnings** before finishing.
   - Every code change MUST pass BOTH:
     ```bash
     cd /home/fiamanillah/Projects/metalio-minimal-fw
     make -j$(nproc) test
     make test-asan
     ```
     ASan/UBSan (`make test-asan`) must report **0 errors/leaks**.

### C. LVGL & E-Ink UI Engineering Rules (Solved Pitfalls — Do Not Regress!)
8. **`st_btn_solid_` vs `st_row_` padding trap**: `st_btn_solid_` sets `pad_ver = 12`, whereas `st_row_` has `pad_ver = 0`. Any tall row using `active ? &st_btn_solid_ : &st_row_` with top/bottom-aligned stacked labels **MUST** call `lv_obj_set_style_pad_ver(row, 0, 0)` explicitly, or the labels on the active black row will collide in the center.
9. **Crisp 2px borders**: Always use `border_width = 2` on cards, boxes, steppers, and buttons, and keep `SDL_HINT_RENDER_SCALE_QUALITY = "1"` in `simulator/main_sim.cc` so 1px edges never drop out at `0.72×` window scaling.
10. **Title Bar geometry**: `kStatusH = 56`, `kTitleBarH = 84` (bottom hairline at `y = 140`). All screen body content MUST start at `y >= 156` (`kBodyTop`) so cards never cross the title divider.
11. **LVGL FreeType fallback wrapper & safe font reload**:
    - LVGL's FreeType driver returns `true` for `.notdef` (`gid.index == 0`), blocking `font->fallback`. `AvocadoApp::reload_ui_fonts()` wraps `get_glyph_dsc` to return `false` when `gid.index == 0 && font->fallback != nullptr`, chaining an English-only fallback (`NotoSans-Regular.ttf` -> built-in default) to avoid opening 15 extra FreeType file handles, while `UiShaper` and `PageRenderer` resolve Bangla/Arabic OpenType fonts via HarfBuzz. It also wraps `get_glyph_bitmap` to threshold A8 glyphs to 1-bit monochrome without mutating FreeType's cache when UI or Reader anti-aliasing is Off.
    - **Never free old `lv_font_t*` handles while widgets still reference them.** `reload_ui_fonts()` loads new handles first, cleans `root_` & overlays, rebinds `clock_label_` / `status_right_`, and ONLY THEN calls `lv_freetype_font_delete()` on the old handles.
12. **Bangla & Arabic typography**:
    - `PageRenderer` uses FreeType + HarfBuzz with `FT_LOAD_NO_HINTING` and 26.6 subpixel pen advancement to eliminate Bangla matra vertical jitter.
    - Keep `LV_USE_BIDI = 1` and `LV_USE_ARABIC_PERSIAN_CHARS = 1` in `simulator/lv_conf.h`.
    - Pure RTL Arabic paragraphs must have `Paragraph::is_rtl = true` so words flow right-to-left.
13. **Simulator full-refresh transition**: Keep `was_flashing` tracking in `simulator/main_sim.cc` so the display always repaints normal ink immediately after the 140 ms flash ends (fixes stuck black/inverted screen bug).
14. **Visual verification is mandatory**: After any UI change, run `make test`, convert the affected `build-sim/*_preview.bmp` screenshots to PNG, and inspect them visually for alignment, overlaps, border integrity, and script shaping before reporting done.
15. **Minimalist design ethos**: Keep UI calm, crisp, monochrome E-Ink, uncluttered (avoid redundant status text on tiles; use Lucide icons from `assets/icons/avocado_icons.ttf` selectively for visual balance).

### D. Mandatory Agent Change Tracking & ESP32-S31 Hardware Pitfalls (Do Not Regress!)
16. **Mandatory Agent Change Tracking (`CHANGELOG.md`)**: Every agent making code, overlay, build, or configuration changes **MUST** append a dated entry to [`CHANGELOG.md`](CHANGELOG.md) (including Version, Agent/Author, Summary, Root Cause, Technical Changes, Files Modified, and Verification) and keep `AGENTS.md` and `docs/ARCHITECTURE.md` synchronized whenever architecture, build/flash procedures, or hardware rules change. Bump `VERSION` and `kFirmwareVersion` in `avocado/hal/avocado_hal.h` in lockstep for firmware releases.
17. **EPD Real-Time Priority & Feeder Discipline (`stream fault reason=2` prevention)**:
    - FreeRTOS task priorities must strictly keep EPD feeders on top: `epd_prep` (**24**) > `epd_refresh` (**23**) > `esp_timer` (**22**) > `vibe_output` (**12**) > `lv_epdiy_tick` (**2**). **Never** schedule blocking I2C or non-EPD tasks (e.g., haptics `VibrationWorker`) at priority `>= 23`, or `epd_prep` will starve mid-scan and leave the panel inverted black with a vertical band.
    - Keep `epd_prep` task stacks (4 KB × 2) in **internal DRAM** (`MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT`, matching `vTaskDeleteWithCaps()`, never `MALLOC_CAP_SPIRAM`), `line_queue` depth at **`64`** per core (`s_prefill_lines = 63`), and `lookup_pixels_2ppB_1k` marked `static inline ... IRAM_ATTR`.
    - Keep `epd_clear_checked()` at **1 clean cycle** (`10 dark + 16 white + 3 rest = 29` scans, never `3×23 = 69` strobe flashes) and retain the `MODE_DU` fallback in `epd_refresh.cc` scan-underrun recovery so a fault can never leave the display stuck black/inverted.
18. **Gate Periodic I2C/SD Work on `!hal_.epd_busy()` & Verify Post-Sleep CPU Clock**:
    - Defer non-forced SD writes (`flush_pending_saves(false)`, `set_power_mode()` via `mark_config_dirty()`) and periodic RTC/battery I2C polls in `AvocadoApp::tick()` whenever `hal_.epd_busy()` is true.
    - In `avocado_s31_standby_sleep_once()` (`eink4_plus_power_hw.cc`), call `PowerPolicy::GetInstance().NotifyCpuActivity()` before `epd_board_adapter_bus_restore()` and log `S31SleepCheckpoint(S31SleepPhase::Restored, applied)`. In `power_policy_cpu.cc`, verify `power_hw_cpu_freq_get() == mhz` whenever boosting above `80 MHz`.
19. **ESP-IDF FatFS Paths & Library Folder Cache Sync**:
    - Never use `std::filesystem::relative(..., ec)` on ESP-IDF FatFS; use zero-syscall lexical path helpers (`lexical_rel_path`) and isolate per-entry `std::error_code` during directory scans.
    - Always refresh `cached_library_root_dirs_` alongside `cached_library_books_` in `AvocadoApp::refresh_library_cache()`.

### E. Repository Structure, File Size Budgets & Modular Splitting Rules
20. **Hard File Size Budgets (keep every file maintainable for humans and AI agents)**:
    - `.cc` implementation files: **soft cap 800 lines, hard cap 1,000 lines**. If adding a feature pushes a `.cc` file over ~900 lines, split it into a cohesive sibling file in the same subsystem folder before finishing.
    - Unit test files (`tests/<group>/test_*.cc`): **target <= 500 lines**, organized by subsystem with `TEST_CASE()` / `TEST_CHECK()` from [`tests/test_common.h`](tests/test_common.h).
    - Embedded HTML/CSS/JS or large binary tables belong in dedicated `*_assets.h` headers (gzipped on ESP32-S31 when > 4 KB), never inline inside server/logic `.cc` files.
    - Embedded LVGL bitmap arrays (e.g., `avocado_logo_img.cc`) MUST be defined once in a `.cc` file with `extern` descriptors in the header — never `static const` arrays in a `.h` file.
21. **Strict Folder Placement & Naming Conventions**:
    - `avocado/core/` — portable OS utilities (`avocado_util.h`), paths, config, diagnostics, stats, key bindings.
    - `avocado/hal/` — abstract `Hal` interface (`avocado_hal.{h,cc}`).
    - `avocado/engine/<domain>/` — domain engines (`epub/`, `stardict/`, `audio/`, `kosync/`, `transfer/`). Share non-public declarations via `<domain>_internal.h` (e.g., `epub_internal.h`, `page_renderer_internal.h`).
    - `avocado/ui/<feature>/` — feature-scoped `AvocadoApp` screens and overlays:
      - `app/` (`app_core.cc`, `app_system.cc`, `app_fonts_chrome.cc`, `app_navigation.cc`)
      - `home/` (`home_screen.cc`, `sleep_screen.cc`)
      - `quickbar/` (`quickbar_overlay.cc`)
      - `library/` (`library_screen.cc`, `library_sheet.cc`)
      - `reader/` (`reader_engine.cc`, `reader_screen.cc`, `reader_selection_sync.cc`, `reader_display_sheet.cc`, `reader_modals.cc`, `reader_modal_hub.cc`, `reader_modal_sheets.cc`, `reader_internal.h`)
      - `audiobook/` (`audiobooks_screen.cc`, `audiobook_player_screen.cc`)
      - `transfer/` (`companion_api.cc`, `transfer_async.cc`, `gdrive_ui.cc`, `transfer_screen.cc`)
      - `apps/` (`apps_menu_screen.cc`, `highlights_sync_screen.cc`, `recorder_screen.cc`, `stats_screen.cc`, `book_detail_screen.cc`, `flashcards_calc_screen.cc`, `apps_internal.h`)
      - `display/` (`display_settings_screen.cc`, `lockscreen_wallpaper_screen.cc`, `fonts_settings_screen.cc`, `display_internal.h`)
      - `settings/` (`settings_home_screen.cc`, `settings_network.cc`, `settings_keys_owner.cc`, `settings_system.cc`, `settings_internal.h`)
      - Cross-UI palette/widget/format helpers live in `avocado/ui/avocado_ui_helpers.{h,cc}` (`kShellStatusH = 62` for shell/chrome screens vs `kStatusH = 56` for Apps/Display/Settings subpages — do NOT mix them without visually verifying every affected screenshot).
    - `firmware/overlay/main/hal/` — ESP32-S31 `EspHal` implementation split by subsystem (`esp_hal_display.cc`, `esp_hal_radio.cc`, `esp_hal_system.cc`, `esp_hal_audio.cc`, `esp_hal_http_ota.cc`, `esp_hal_internal.h`).
    - `tests/<group>/` — `core/`, `epub/`, `audio/`, `net/`, `ui/` unit tests sharing `tests/test_common.h` (`TempDir`, `StubHal`, `TEST_CHECK`, `TEST_CASE`).
22. **Multi-Angle Testing Mandate**:
    - Every new feature, refactor, or bug fix MUST add focused tests in the matching `tests/<group>/test_*.cc` file covering: (a) happy path, (b) boundary/empty/zero values, (c) malformed/corrupt/truncated input resilience, and (d) security/path-traversal/injection checks whenever touching parsing, config, filesystem, or network code.
    - Prefer `make test-core`, `make test-epub`, `make test-audio`, `make test-net`, `make test-ui` for fast inner-loop checks, and always run `make -j$(nproc) test && make test-asan` before finishing.
23. **Build Manifest Lockstep**:
    - Whenever adding, splitting, renaming, or removing any `.cc` file, update **both** [`Makefile`](Makefile) and [`firmware/overlay/main/avocado_sources.cmake`](firmware/overlay/main/avocado_sources.cmake) in the same turn (and keep `-O2` properties on hot engine files in `avocado_sources.cmake`).
    - Never re-create giant catch-all files like `avocado_app.cc`, `avocado_reader_ui.cc`, `avocado_esp_hal.cc`, or monolithic `tests/test_stage*.cc`.

---

## 3. Build, Test & Run Commands

```bash
cd /home/fiamanillah/Projects/metalio-minimal-fw

# Interactive SDL2 E-Ink Simulator (684x1216 scaled 0.72x)
make -j$(nproc) run

# Run all 4 unit test suites + headless simulator self-test & screenshot export
make -j$(nproc) test

# Run all 4 unit test suites under AddressSanitizer + UndefinedBehaviorSanitizer
make test-asan

# Headless simulator directly
./build-sim/avocado-sim --headless-test --shot build-sim/home_preview.bmp

# Build ESP32-S31 hardware firmware (stages CloudZao + Monoleaf + HarfBuzz + avocado/ + patches)
./firmware/tools/build_firmware.sh

# Keep-Settings OS update to connected Metalio E-Ink 4 Plus (preserves NVS/Wi-Fi/VCOM/SD; requires --no-stub!)
# ONLY run when explicitly authorized by the user (see Rule 1 and docs/flashing-and-recovery.md)
source /home/fiamanillah/esp/esp-idf-v6.1/export.sh >/dev/null
python -m esptool --chip esp32s31 --port /dev/ttyACM0 -b 460800 \
  --before default-reset --after hard-reset --no-stub write-flash \
  --flash-mode dio --flash-size 16MB --flash-freq 80m \
  0xd000 build-fw/out/ota_data_initial.bin \
  0x80000 build-fw/out/avocado-app-v$(cat VERSION).bin
```

**Simulator Keyboard Controls**:
- Mouse click/drag: FT6336U touchscreen (tap, swipe, drag text selection)
- `Up` / `Down`: Side Volume + / − (Page Turn)
- `Left` / `H` / `Right`: Bottom Bezel Prev / Home / Next
- `B` or `Q`: Side Boot/AI key (Quick Frontlight & Radio Bar)
- `Shift + B`: Force E-Ink full refresh
- `P` (`Shift + P`): Power key (Sleep/Wake, Long = Power Off)
- `[` / `]`: Simulated BLE page turner Prev / Next
- `S`: Save 684×1216 screenshot (`avocado_shot.bmp`)

---

## 4. Current Implementation Status

### Completed & Verified (Simulator + Unit Tests + ASan)
- **Stage 1 — Core Shell & Simulator**: `AvocadoHal`, `AvocadoPaths` (Duoreader SD structure), `DeviceConfig` persistence (`config.ini`), `KeyBindings` (7 keys + guardrails), Home screen, Quick Bar (frontlight + Wi-Fi + refresh), 69-icon subset (`avocado_icons.ttf`), custom `avocado.` brand logo.
- **Stage 2 — EPUB/TXT Reader & Library Redesign**:
  - `ZipReader`, `BookDocument` (EPUB + TXT + TOC + embedded `<img>`/`<svg image>` + streaming in-book search).
  - `PageRenderer` (FreeType + HarfBuzz, real `FT_Outline_Embolden` font weight, contrast LUT, 4 alignments, word/letter/line/paragraph spacing, independent indent & gap, non-overlapping page frames, Bangla & Arabic shaping, embedded JPEG/PNG image rendering with image contrast).
  - Reader Command Hub (center tap): chapter stepper, Brightness / Warmth / Text Size 10-box steppers, 5×3 icon grid, 4-tab Display sheet (`Text | Layout | Page | Turn`), live 3-zone (`Left | True Center | Right`) Status Bar Customizer, paginated Contents (TOC), 3-tab Marks (`Bookmarks | Highlights | Vocab`), Book Search.
  - Multi-word interactive text selection + adaptive Top/Bottom Action Bar (`Dictionary | Highlight/Remove | + Vocab | Cancel`) + word-exact `Highlight` persistence.
  - Library redesign: `LibraryIndex` (0-probe reload), `LibraryModel` (Books / Authors / Folders drill-down, filters, sorts, in-memory search, pagination), `CoverCache` (`.athm` lazy 1/tick decoding), Filter & Sort bottom sheet, and 5-row `AvocadoKeyboard` with top `1–0` number row.
- **Stage 3 — Offline Dictionary & MP3 Audiobooks**:
  - `StarDict` sparse binary index (~3–9 ms startup, 175,000-word Unicode Bengali `English-Bengali.{ifo,idx,dict}` converted via `tools/convert_dict_to_bangla.py`) rendered in a 560px HarfBuzz bottom sheet with `+ Vocab` & `[×]` close.
  - `AudiobookPlayer` (`minimp3` streaming, folder chapter playlist, sleep timer, resume state, UART1 BT audio modes).
- **Stage 4 — Sync & Transfer**:
  - `KoSyncClient` (RFC 1321 MD5 + KOReader partial MD5 + push/pull).
  - `WebDropServer` (LAN/Hotspot HTTP drag-and-drop upload + QR code + background cover pre-cache hook) and `GDriveClient` (folder listing + atomic file routing).
- **Stage 5 — Display, Frontlight, Lock Screen, Fonts & Categorized Settings**:
  - 2-tab **Display & Frontlight** (`Frontlight & Refresh` + `Calibration & Image` with Image Contrast & TPS65185 VCOM 3-swatch calibrator).
  - Dedicated **Lock Screen** settings (`Book Cover | Wallpaper | Calendar & Stats | Minimal Clock`, 4 independent overlays, Owner Info via keyboard, live `render_sleep()`).
  - **Wallpaper Picker** (`Grid | List` toggle, 3×2 lazy `.athm` thumbnails, button + hardware-key pagination).
  - **Global Fonts** (3-line Latin/Bangla/RTL-Arabic live specimen preview, global weight & contrast, `Book Font | System UI Font`, 5/page button pagination, UAF/leak-free `reload_ui_fonts()`).
  - **2-Column Categorized Settings** (`Display & Reading`, `Connectivity & Sync`, `Device & System` — clean icon + name tiles, zero cluttered subtitles).

- **Stage 6 — ESP32-S31 Hardware Bring-Up & Production Firmware (`v0.8.16`)**:
  - Full `EspHal : public Hal` (`firmware/overlay/main/avocado_esp_hal.{h,cc}`) running on physical Metalio E-Ink 4 Plus (`ESP32-S31NRV16`, `ED047TC2`, `TPS65185`, `FT6336U`, `TCA9555`, `PCF8563`, `BQ27220`, dual PWM frontlight with perceptual gamma curve, SDMMC FATFS, USB MSC virtual disk, UART1 BT audio with 3-stage wake/reset recovery, Wi-Fi STA/AP + WebDrop, BLE HID page turner, HarfBuzz 10.2.0 Bangla/Arabic shaping, and S31 standby light sleep).
  - Real-time EPD scanline hardening (`vibe_output` priority `12`, internal-DRAM `epd_prep` stacks, 64-line queues, IRAM LUT lookup, 29-scan clean clear + `MODE_DU` underrun fallback, `!epd_busy()` I2C/SD gating, post-sleep 320 MHz clock verification).
  - Library folder cache sync + FatFS lexical path resolution (`v0.8.3`).

### Ongoing / Optional Polish
1. **Hardware Telemetry & Power Tuning**: Continue verifying multi-day standby battery drain, RTC alarm wake, and cover-cache SD speed on real hardware.
2. **Settings & Reader UX Refinements**: Keep all Settings sub-screens, Apps, and Reader sheets aligned with the minimalist E-Ink card/stepper design language.

---

## 5. How the Next Agent Should Resume

1. Read this `AGENTS.md`, check recent entries in [`CHANGELOG.md`](CHANGELOG.md), and skim [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) to locate exact files.
2. Run `cd /home/fiamanillah/Projects/metalio-minimal-fw && make -j$(nproc) test` first to confirm a green baseline.
3. Keep edits minimal and focused (avoid duplicating caches, renderers, or UI helpers — reuse `CoverCache`, `PageRenderer`, `AvocadoKeyboard`, `st_row_`, `st_btn_solid_`).
4. Add unit tests in the matching `tests/<group>/test_*.cc` file (`core/`, `epub/`, `audio/`, `net/`, `ui/`) using `tests/test_common.h` for any new logic, config key, parser, or bug fix (happy path + boundary + malformed/corrupt + security angles).
5. Run `make -j$(nproc) test && make test-asan` (must pass with 0 warnings, 0 leaks, 0 UB). When adding/splitting/renaming `.cc` files, update both `Makefile` and `firmware/overlay/main/avocado_sources.cmake`. For firmware/overlay changes, also run `./firmware/tools/build_firmware.sh` and confirm all `apply_overlay.py` patches applied cleanly in `build-fw/stage/`.
6. For UI changes, add/refresh headless screenshot exports in `simulator/main_sim.cc`, convert to PNG, and inspect every affected screen visually before finishing.
7. **Before reporting done**, append a structured change-tracking entry to [`CHANGELOG.md`](CHANGELOG.md) and update `AGENTS.md` / `docs/ARCHITECTURE.md` if architecture, commands, or rules changed.
