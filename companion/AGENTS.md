# Avocado Companion (Android) — Agent & Developer Guide

Android Jetpack Compose companion app and offline EPUB/TXT e-reader for **Metalio E-Ink 4 Plus (Avocado OS)**.
Version is read automatically from root `../VERSION` in `app/build.gradle.kts`.

## Directory Layout

- `app/src/main/java/com/avocado/companion/`
  - `AvocadoApp.kt` — Room DB, Coil `ImageLoader` (routing local LAN requests with `X-Avocado-Token`), `coverCacheDir`, repository wiring.
  - `MainActivity.kt` — Root Compose shell & 4-tab navigation (`Library`, `Clippings`, `Stats`, `Device`) plus full-screen `BookDetailScreen` and `ReaderScreen`.
  - `data/local/`
    - `Entities.kt` & `AppDatabase.kt` — Room tables (`books`, `categories`, `clippings`, `daily_stats`) & DAOs.
    - `CompanionPrefs.kt` — Typed `SharedPreferences` wrapper for Wi-Fi/USB/SAF folder URIs, KoSync credentials & hashes, offline caches, `ReaderPrefs`, per-book `ReaderBookmark`s, and `pending_clip_deletes`.
  - `data/remote/`
    - `MetadataClient.kt` — Open Library / Google Books fallback when device metadata is missing.
  - `data/sync/`
    - `DeviceTransport.kt` — `DeviceTransport` interface and sync DTOs (`DeviceStatus`, `DeviceSettingsSnapshot`, `PendingClipDelete`, etc.).
    - `WifiDeviceTransport.kt` — LAN/AP HTTP client targeting ESP32 Web Manager (`/api/library`, `/api/sync/progress`, `/api/clippings/*`, `/api/ota`, etc.).
    - `UsbOtgDeviceTransport.kt` — Android SAF (`DocumentFile`) transport directly reading/writing the reader's TinyUSB SD card.
    - `LocalLibraryStore.kt` — Manages the user-picked phone library folder (`OpenDocumentTree`):
      - Stores formatted books under `<UserFolder>/<Category>/<Title - Author>.<ext>` (or `<Title>.<ext>`).
      - Stores cached metadata, `.nomedia`, `catalog.tsv`, and covers in `<UserFolder>/Metadata/` (`covers/`, `books/`).
      - Auto-discovers newly dropped EPUB/TXT files cleanly using `size` + `mtime` fingerprinting.
    - `KoSyncClient.kt` — Standalone KOReader Sync HTTP client.
    - `BookSyncRepository.kt` — Bidirectional reconciliation (Device <-> Phone Folder/Room <-> KoSync), streaming downloads, sequential EPUB-to-phone sync (`syncRemoteEpubsToPhone`), and queued highlight delete replay.
    - `DeviceDiscovery.kt` & `TsvSyncCodec.kt` — Subnet/USB discovery, FNV-1a 64-bit hash & KOReader partial MD5 codecs matching firmware C++.
  - `engine/`
    - `EpubReaderEngine.kt` — Lazy chapter-on-demand EPUB reader, streaming TXT reader, in-book search, viewport pagination (`paginateChapter`), and progress mapping.
    - `EpubOptimizer.kt` — E-Ink EPUB compression (grayscale/downscale images, optional font strip) + `probeMetaAndCover()`.
    - `MediaImageDecoder.kt` — Bounded cover/BMP decoder.
  - `ui/`
    - `MainViewModel.kt` — StateFlows, transport switching, folder scan/sync actions, and mutex-serialized reader progress writes.
    - `theme/Theme.kt` — Editorial Folio palette & typography.
    - `components/` — Reusable UI building blocks (`Buttons`, `Card`, `Chips`, `Dialogs`, `Feedback`, `Fields`, `Layout`, `NavBar`, `Rows`, `BookCover`, `CategoryPicker`).
    - `screens/library/` — `LibraryTopBar.kt` (compact 2-line header + category dropdown), `LibraryItems.kt`, `LibraryScreen.kt`, `LibraryDialogs.kt`.
    - `screens/reader/` — `ReaderDialogs.kt` (Contents/Bookmarks/Highlights + progress scrubber, Typography/Mode sheet, In-book Search, Highlight Note/Delete dialog) and `ReaderScreen.kt` (Scroll + Paged Tap/Swipe modes, Immersive fullscreen, Keep Screen On).
    - `screens/` — `BookDetailScreen.kt`, `BookEditDialog.kt`, `ClippingsScreen.kt`, `StatsScreen.kt`, `DeviceScreen.kt`, `DeviceWorkspaces.kt`, `DeviceMediaSheets.kt`.

## Key Contracts & Invariants

0. **Firmware Low-Power Gate (`../AGENTS.md` Section 2.0)**: The Metalio E-Ink 4 Plus is a constrained, battery-first ESP32-S31 device. **Do all heavy lifting (Manifest `HashMap` diffing, book search/sorting, online metadata scraping, cover decoding/caching, ZIP optimization) on Android's CPU**, keep device sync strictly priority-staged (`Status -> Manifest TSV -> Clipping/Stats -> Opt-in throttled media`), and **STOP + warn the user** before adding any phone feature that triggers polling storms, unthrottled Coil `/api/book/cover` bursts, or heavy FatFS scans on the e-reader.
1. **Cross-device reading position**: Android uses paragraph indices (`pageIdx`) while firmware E-Ink uses rendered page indices. Always pass normalized `chapterFrac` (`cfrac` in `0..1`) when pushing from Android Reader, and check `CompanionPrefs.getSavedReaderParagraphIfCurrent()` when opening so device progress maps cleanly via `EpubReaderEngine.mapProgressPctToChapterAndFrac()`.
2. **Reading time tracking**: `updateReaderProgress()` adds incremental `addSeconds` inside a `Mutex`; never pass cumulative session elapsed seconds.
3. **Highlight deletion**: Always pass `(bookRelPath, highlightIdx, chapterIdx, text)` so firmware (`remove_highlight_match`) and USB SAF match by chapter+text even when indices shift, and enqueue failed/offline deletes in `pending_clip_deletes` before pulling clippings from device.
4. **Low-pressure ESP32 sync**: Keep book downloads/uploads sequential (never parallel fan-out), stream straight to disk (`downloadFsToFile`), avoid automatic online scraping on reconnect, and prefer local partial MD5 when resolving KoSync hashes.

## Build & Install Commands

```bash
cd companion
JAVA_HOME=/home/fiamanillah/Android/jdk21 ./gradlew testDebugUnitTest assembleDebug
adb install -r app/build/outputs/apk/debug/avocado-companion-v$(cat ../VERSION)-debug.apk
```
