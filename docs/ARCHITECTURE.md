# `avocado.` Technical Architecture & Module Reference

This document describes the complete codebase structure, data flows, SD card conventions, rendering pipeline, and Stage 6 hardware porting boundary for **`avocado.`**.

---

## 1. Repository Layout

```text
metalio-minimal-fw/
├── AGENTS.md                        # AI agent rules, hardware pitfalls, commands, and handoff guide
├── CHANGELOG.md                     # Mandatory chronological agent change-tracking ledger
├── VERSION                          # Single source of truth for firmware version (synced with avocado_hal.h)
├── Makefile                         # Linux SDL2 simulator + 13 modular unit tests + ASan/UBSan target
├── docs/
│   ├── ARCHITECTURE.md              # This technical architecture reference
│   └── flashing-and-recovery.md     # Metalio E-Ink 4 Plus backup, flashing, and recovery safety guide
├── assets/
│   ├── fonts/                       # Bundled fallback TTFs (Noto Sans/Serif, Bengali, Naskh Arabic)
│   ├── icons/avocado_icons.ttf       # 69-icon Lucide subset (23.1 KB); codepoints in avocado_icons.h
│   └── logo/avocado_logo.jpg         # Brand artwork (compiled into avocado_logo_img.h)
├── avocado/
│   ├── hal/
│   │   └── avocado_hal.{h,cc}        # Abstract Hal interface (display, VCOM, frontlight, Wi-Fi, BT, audio, HTTP, RTC, power, epd_busy)
│   ├── core/
│   │   ├── avocado_paths.{h,cc}      # Duoreader-compatible SD card path resolver & FatFS-safe lexical scanner
│   │   ├── avocado_config.{h,cc}     # DeviceConfig struct + INI persistence + safe range clamping
│   │   ├── avocado_diag.{h,cc}       # Lightweight diagnostic logging & memory/runtime counters
│   │   ├── avocado_util.h            # Shared string/path/clamp utilities
│   │   ├── key_bindings.{h,cc}       # 7-key short/long press map + SleepWake hardware safety guardrails
│   │   └── reading_stats.{h,cc}      # Daily reading time, streaks, and lock-screen calendar stats
│   ├── engine/
│   │   ├── epub/
│   │   │   ├── zip_reader.{h,cc}     # Minimal streaming ZIP reader (zlib) for EPUB containers
│   │   │   ├── epub_internal.h       # Shared internal XML/CSS/XHTML helper declarations
│   │   │   ├── epub_xml.cc           # XML/CSS/OPF metadata helpers & entity decoding
│   │   │   ├── epub_xhtml.cc         # XHTML chapter-to-paragraphs & footnote link parser
│   │   │   ├── epub_book.{h,cc}      # BookDocument API (EPUB/TXT open, TOC, chapters, footnotes, search)
│   │   │   ├── book_cache.{h,cc}     # Parsed book metadata & chapter pagination cache
│   │   │   ├── page_renderer_internal.h # Shared FontSlot, Impl, glyph/word/image cache types
│   │   │   ├── page_renderer_text.cc # UTF-8, script segmentation, dimension probe, line drawing helpers
│   │   │   ├── page_renderer.{h,cc}  # FreeType + HarfBuzz configure & incremental pagination
│   │   │   ├── page_renderer_blit.cc # Page rasterization, highlights, frames, pre-rendered buffer install
│   │   │   ├── reader_settings.{h,cc}# 3-zone StatusBarConfig (Left/Center/Right) + reading time estimator
│   │   │   ├── book_progress.{h,cc}  # Per-book progress, bookmarks, word-exact highlights, VocabularyStore
│   │   │   ├── cover_cache.{h,cc}    # JPEG/PNG -> 4-bit Bayer-dithered .athm SD cache + bounded LRU + pin safety
│   │   │   └── library_model.{h,cc}  # LibraryIndex (TSV 0-probe cache) + Books/Authors/Folders/Filter/Sort/Search/Pagination
│   │   ├── stardict/
│   │   │   └── stardict.{h,cc}       # StarDict v2.4.2 sparse-index offline dictionary engine
│   │   ├── audio/
│   │   │   ├── audiobook_player.{h,cc}# minimp3 streaming player, folder playlists, sleep timer, resume state
│   │   │   └── voice_recorder.{h,cc} # WAV voice memo recorder
│   │   ├── kosync/
│   │   │   └── kosync.{h,cc}         # KOReader sync client (RFC 1321 MD5 + partial MD5 + push/pull)
│   │   └── transfer/
│   │       ├── web_drop_assets.h     # Embedded HTML/CSS/JS for LAN manager & pairing PIN login page
│   │       ├── web_drop_validation.cc# Upload destination routing, path sanitization, format validation
│   │       ├── web_drop_server.{h,cc}# Embedded HTTP server (auth, routing, deadlines, OTA staging)
│   │       └── gdrive_client.{h,cc}  # Google Drive public/API folder browser + atomic file download router
│   └── ui/
│       ├── avocado_app_types.h       # Shared screen/modal enums, cover/status structs & async job state
│       ├── avocado_app.h             # AvocadoApp class declaration
│       ├── avocado_ui_helpers.{h,cc} # Shared palette, section_header, toggle_pill, format_mmss/bytes
│       ├── shaping_label.{h,cc}      # HarfBuzz-shaped Bangla/Arabic bitmap label widget for LVGL
│       ├── avocado_keyboard.{h,cc}   # 5-row on-screen keyboard (top 1–0 number row, single lv_buttonmatrix)
│       ├── app/                      # Core lifecycle, tick, system/USB/RTC, fonts/chrome, navigation
│       ├── home/                     # Home dashboard, boot view, sleep/lock screen
│       ├── quickbar/                 # Pull-down frontlight/radio/stepper Quick Bar overlay
│       ├── library/                  # Library grid/list, search, filter sheet, lazy cover precache
│       ├── reader/                   # Reader engine, screen, selection/sync, display sheet, hub & modals
│       ├── audiobook/                # Audiobook library model/scanner, grid/list & player screens
│       ├── transfer/                 # Companion API, async radio jobs, GDrive UI/browser, Transfer screen
│       ├── apps/                     # Apps menu, dictionary, highlights, sync, recorder, stats, book detail, flashcards, calculator
│       ├── display/                  # Display & frontlight, lock screen, wallpaper picker, global fonts
│       ├── settings/                 # Categorized settings home, Wi-Fi/BT, keys/owner/storage, datetime/power/about
│       └── theme/
│           ├── avocado_icons.h       # UTF-8 icon macros matching assets/icons/avocado_icons.ttf
│           └── avocado_logo_img.h    # Embedded LVGL image descriptor for Boot/Sleep logo
├── simulator/
│   ├── lv_conf.h                     # LVGL 9.5 config (FreeType, BiDi, Arabic/Persian, QR code, L8/ARGB8888)
│   ├── main_sim.cc                   # SDL2 E-Ink simulator (SimHal, 16-level quantization, VCOM tint, headless tests)
│   └── sim_sdcard/                   # Virtual SD card mirroring Duoreader layout (books, dict, fonts, music, wallpapers)
├── tests/
│   ├── test_common.h                 # Shared TEST_CHECK / TEST_CASE macros, RAII TempDir, StubHal
│   ├── core/                         # test_path_resolver, test_util_security, test_config_keys, test_stats_diag
│   ├── epub/                         # test_epub_book, test_page_renderer, test_library_covers, test_highlights_vocab
│   ├── audio/                        # test_stardict_audio (StarDict, AudiobookPlayer, VoiceRecorder)
│   ├── net/                          # test_kosync_gdrive, test_web_drop (auth, chunked 501, traversal, CRUD, OTA)
│   └── ui/                           # test_keyboard, test_app_refresh (refresh routing, AA sync, Companion thread safety)
├── tools/
│   └── convert_dict_to_bangla.py     # 3-tier Banglish -> authentic Unicode Bengali StarDict converter
└── firmware/
    ├── sdkconfig.avocado             # Trimmed ESP-IDF v6.1 sdkconfig defaults for ESP32-S31
    ├── overlay/
    │   ├── components/harfbuzz/      # HarfBuzz 10.2.0 ESP-IDF component CMakeLists
    │   └── main/
    │       ├── app_main.cc           # ESP-IDF boot entry, board init, AvocadoApp wiring
    │       ├── avocado_esp_hal.h     # Real ESP32-S31 EspHal class declaration
    │       ├── hal/                  # esp_hal_{display,radio,system,audio,http_ota}.cc + esp_hal_internal.h
    │       ├── avocado_sources.cmake # Portable avocado/ source manifest for ESP-IDF
    │       └── ui/application_ui.cc  # Display tick bridge into AvocadoApp
    └── tools/
        ├── apply_overlay.py          # Stages CloudZao + Monoleaf + HarfBuzz + avocado/ + real-time/IDF 6.1 patches
        ├── build_firmware.sh         # Builds ESP32-S31 images into build-fw/out/
        └── backup_and_flash.sh       # Full backup & safe flash workflow
```

---

## 2. Duoreader-Compatible SD Card Structure

`AvocadoPaths` (`avocado/core/avocado_paths.{h,cc}`) discovers content from the existing Duoreader card layout without requiring users to reorganize files:

| SD Path | Purpose | Notes |
|---|---|---|
| `/books/` | EPUB & TXT books (recursive subfolders supported) | Subfolders appear directly in Library -> Folders tab |
| `/music/` and `/audiobooks/` | MP3 audiobook folders | Both roots scanned cleanly |
| `/fonts/` | User `.ttf` / `.otf` fonts | Selectable as Book Font and/or System UI Font |
| `/dict/` | StarDict `.ifo` / `.idx` / `.dict` packs | Sparse binary index built in ~3–9 ms |
| `/wallpapers/` | `.jpg` / `.jpeg` / `.png` lock screen wallpapers | Lazy-cached via `CoverCache` into `.athm` |
| `/metalio/e-ink/settings/` | `config.ini`, `keys.ini`, per-book `.prog`, `vocab.tsv` | Persisted cleanly on config/progress save |
| `/metalio/e-ink/temp/books/cache/` | `.athm` dithered cover & wallpaper thumbnails | Contrast-keyed; bounded RAM LRU (`18` entries) |
| `/metalio/e-ink/temp/books/library_index.tsv` | Incremental book metadata index | Avoids ZIP probing on unchanged files (`size + mtime`) |

---

## 3. Core Subsystems

### 3.1 `Hal` Abstraction (`avocado/hal/avocado_hal.h`)
All platform-specific I/O sits behind `avocado::Hal`:
- **Display & Frontlight**: `set_frontlight()`, `get_frontlight()`, `request_full_refresh()`, `set_refresh_mode()`, `set_vcom_mv(int16_t)`, `get_vcom_mv()`, `set_epd_rail_autocut(bool)`, `epd_busy()`.
- **Radios**: `set_wifi_enabled()`, `scan_wifi()`, `connect_wifi()`, `set_bt_audio_mode()`, `set_ble_pager_enabled()`.
- **System**: `sd_root()`, `get_time()`, `set_time()`, `get_battery()`, `trigger_haptic()`, `enter_sleep()`, `power_off()`.
- **Audio**: `audio_open()`, `audio_queue_pcm()`, `audio_queued_bytes()`, `audio_clear_queue()`, `audio_pause()`, `audio_stop()`.
- **HTTP**: `http_request()`, `http_download_file()` (used by KoSync & GDrive).

`SimHal` (`simulator/main_sim.cc`) implements `Hal` using SDL2 + libcurl, while `EspHal` (`firmware/overlay/main/avocado_esp_hal.{h,cc}`) implements the exact same interface on ESP32-S31 via ESP-IDF v6.1 + CloudZao board drivers while keeping 100% of `avocado/` portable.

### 3.2 `PageRenderer` (`avocado/engine/epub/page_renderer.{h,cc}`)
Renders full-page `LV_COLOR_FORMAT_L8` grayscale buffers for the Reader, Dictionary bottom sheet, and Font Specimen preview:
- **Multi-script shaping**: FreeType + HarfBuzz with script detection (`Latin`, `Bengali`, `Arabic`, pre-shaped `UnifiedReader-AllInOne` `U+1400..U+167F`). Uses `FT_LOAD_NO_HINTING` + 26.6 subpixel pen positioning to eliminate Bangla matra vertical wobble.
- **Typography controls**: Real vector `FT_Outline_Embolden` font weight (`0..5`), E-Ink gamma contrast LUT (`0..3`), 1-bit vs 4-bit AA toggle, 4 alignments (`Left | Justify | Center | Right`), letter/word/line/paragraph spacing, independent first-line indent + paragraph gap, Light/Dark mode, ruled lines, and inset-safe single/double page frames.
- **Embedded EPUB images**: Decodes JPEG (`libjpeg`) & PNG (`libpng`) images referenced by `<img>` or `<svg image>` into a bounded 6-entry cache and applies `RenderStyle::image_contrast (0..10)` during blitting.
- **Interactive geometry**: Outputs per-word `WordBox` hit rectangles for tap/drag multi-word selection, word-exact highlight rendering, and adaptive Top/Bottom action bar placement.

### 3.3 `CoverCache` (`avocado/engine/epub/cover_cache.{h,cc}`)
Unified thumbnail & full-bleed image cache powering Library covers, Wallpaper Grid thumbnails, and Sleep screen backgrounds:
- Supports both **EPUB embedded covers** (via `ZipReader` + OPF cover lookup) and **direct `.jpg`/`.jpeg`/`.png` files**.
- Aspect-fill crops, applies contrast gain (`set_contrast_level(0..10)`), and 4×4 Bayer-dithers to 16-level `L8` grayscale.
- Saves binary `.athm` cache files keyed by path hash, size, mtime, target `W×H`, and contrast level.
- Enforces a bounded RAM LRU (`max_mem_entries = 18`) and **pin safety**: active `lv_image_dsc_t*` pointers on screen are pinned until `clear_pins()` is called right after `lv_obj_clean(root_)`, preventing dangling LVGL image descriptors.

### 3.4 UI Architecture (`avocado/ui/`)
- **`AvocadoApp`** (`avocado_app.{h,cc}`): Owns `root_`, persistent top-layer `status_bar_` (tap or swipe down from anywhere opens `QuickBar`), `AvocadoKeyboard`, modals, and screen routing across `ScreenId`:
  `Boot`, `Home`, `Library`, `Reader`, `Audiobooks`, `AudiobookPlayer`, `Transfer`, `Settings`, `SettingsDetail`, `LockScreenSettings`, `WallpaperPicker`, `Sleep`.
- **`avocado_reader_ui.cc`**: All reader-specific overlays (`Controls`, `Display`, `StatusLines`, `Toc`, `Marks`, `Search`, `Dictionary` bottom sheet, selection action bar).
- **`avocado_display_ui.cc`**: `render_display_settings()` (2 tabs), `render_lockscreen_settings()`, `render_wallpaper_picker()`, and `render_fonts_settings()`.
- **`AvocadoKeyboard`** (`avocado_keyboard.{h,cc}`): Pure-logic state machine (`apply_keyboard_key()`, tested independently in `test_stage4.cc`) + single-widget LVGL `lv_buttonmatrix` renderer with dedicated `1–0` top number row, ShiftOnce/CapsLock/Symbols layers, and hardware keyboard pass-through in simulator.

### 3.5 Offline Unicode Bengali Dictionary (`tools/convert_dict_to_bangla.py`)
- Converts romanized Banglish StarDict packs into authentic Unicode Bengali (`U+0980–U+09FF`) while keeping StarDict v2.4.2 binary index compatibility (`175,000` entries).
- Note: Native Unicode Bengali renders accurately in **`avocado.`** via HarfBuzz + `NotoSansBengali-Regular.ttf`, whereas stock Duoreader's dictionary UI font lacks Bengali glyphs.

### 3.6 ESP32-S31 Real-Time EPD Pipeline, Task Priorities & Standby Sleep (`firmware/tools/apply_overlay.py`)
The `ED047TC2` parallel EPD (physical `1216×684` rotated 90° to Portrait `684×1216`) streams waveform scanlines via GDMA + LCD peripheral at ~85 Hz. Missing a single scanline deadline triggers `epd_lcd: stream fault reason=2` (`EPD_DRAW_EMPTY_LINE_QUEUE`), which can leave the panel stuck mid-waveform (inverted black with a vertical band at the interrupted scanline). The firmware enforces strict real-time isolation:
- **FreeRTOS Task Priority Hierarchy**:
  | Task | Priority | Core / Stack | Responsibility |
  |---|---|---|---|
  | `epd_prep` (×2) | **24** | Core 0 & Core 1, **internal DRAM** (4 KB × 2) | Real-time LUT line preparation (`lookup_pixels_2ppB_1k` in `IRAM_ATTR`) into **64-line** queues per core (`s_prefill_lines = 63`) |
  | `epd_refresh` | **23** | 12 KB stack | Orchestrates partial/GL16/GC16 frames, PMIC power-on/off, and scan-underrun recovery |
  | `esp_timer` | **22** | System default | High-resolution timer callbacks (never blocks) |
  | `vibe_output` | **12** | `tskNO_AFFINITY` | Haptic motor TCA9555 I2C driver (kept well below EPD tasks so tap haptics never preempt scanline feeders) |
  | `lv_epdiy_tick` | **2** | Core 1, 32 KB stack | Touch-first `AvocadoOnDisplayTick()` + LVGL rendering (`kDrawRows = 128`) |
- **Clean Recovery Without Violent Strobing**: `epd_clear_checked()` runs **1 clean cycle** (`5 dark + 6 white + 2 neutral = 13` scans instead of upstream's `3×23 = 69`). If `epd_refresh.cc` detects `EPD_DRAW_EMPTY_LINE_QUEUE`, it performs a single clean clear + `MODE_GC16` redraw, and if GC16 still underruns, clears to white and falls back to fast `MODE_DU` so the display never stays inverted.
- **EPD-Busy Contention Gating**: `AvocadoApp` defers non-forced SD writes (`flush_pending_saves(false)`, debounced `set_power_mode()`) and periodic 15 s RTC / 60 s battery I2C polls whenever `hal_.epd_busy()` is true.
- **Standby Light Sleep & Clock Verification**: `avocado_s31_standby_sleep_once()` keeps FatFS mounted, hibernates `FT6336U`, cuts P0.5 (and optional BT P1.4 rail), enters `S31SleepLightSleep()` with the Espressif MPLL wake workaround, then calls `PowerPolicy::NotifyCpuActivity()` **before** `epd_board_adapter_bus_restore()` and records `S31SleepPhase::Restored`. `power_policy_cpu.cc` verifies real hardware frequency (`power_hw_cpu_freq_get() == mhz`) on every `> 80 MHz` boost so CPU frequency never stays stale at 40/53 MHz after wake.

---

## 4. Test Suite Coverage

| Test Target | Scope |
|---|---|
| `test-core` (`test_path_resolver`, `test_util_security`, `test_config_keys`, `test_stats_diag`) | Duoreader SD layout + missing dirs + atomic replace, `avocado_util.h` JSON/URL/path/CRLF edge cases, `DeviceConfig` + VCOM clamp + migrations + crash recovery, 7-key `KeyBindings` guardrails, `ReadingStatsStore` streaks/heatmap/leap-day/clock shift, `DiagLogger` |
| `test-epub` (`test_epub_book`, `test_page_renderer`, `test_library_covers`, `test_highlights_vocab`) | Real & corrupt EPUB/TXT, links/footnotes, `.eidx`/`.pidx`, subfolder hashes & reset `ts=0`, `PageRenderer` multi-script/images/embolden/cache eviction, `CoverCache` LRU/pins/corrupt/large cap/MP3 art, `LibraryModel` filters/sorts/SWO/folders, `StatusBarConfig`, cross-book highlights, `.sdr`/`My Clippings`, `VocabularyStore` SM-2 SRS |
| `test-audio` (`test_stardict_audio`) | `StarDict` sparse index + Unicode Bengali 175k + corrupt rejection, `AudiobookPlayer` MP3 decode/seek/resume/nesting, `VoiceRecorder` 16 kHz WAV record/pause/playback + 8-bit/truncated rejection |
| `test-net` (`test_kosync_gdrive`, `test_web_drop`) | `KoSync` MD5/auth/CRLF/URL validation/push/pull, `GDriveClient` balanced-brace JSON/share links/download/cancel/security, live `WebDropServer` pairing PIN auth, chunked `501`, traversal (`../`, `%2e%2e`, backslash), uploads, OTA, `/api/fs/*`, companion API |
| `test-ui` (`test_keyboard`) | `AvocadoKeyboard` state machine (ShiftOnce, CapsLock, Symbols, icons, empty/4-byte UTF-8 backspace, `max_len`) |
| `avocado-sim --headless-test` | End-to-end LVGL render & navigation smoke test across Home, Library, Keyboard, Settings, Reader (all tabs/modals/selection/dict/Bangla/Arabic/images), Audiobooks, Web Transfer QR, Display, Lock Screen, Wallpaper Grid, Global Fonts (+ runtime UI font reload), and Sleep Wallpaper |
