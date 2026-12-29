#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "lvgl.h"
#include "avocado/engine/epub/page_renderer.h"
#include "avocado/engine/kosync/kosync.h"
#include "avocado/engine/plugins/plugin_manager.h"
#include "avocado/engine/transfer/gdrive_client.h"
#include "avocado/hal/avocado_hal.h"

namespace avocado {

enum class ScreenId : uint8_t {
    Boot = 0,
    Home,
    AppsMenu,
    Library,
    BookDetail,
    BookLoading,
    Reader,
    DictionaryApp,
    HighlightsApp,
    Flashcards,
    Audiobooks,
    AudiobookPlayer,
    Transfer,
    ReadingSync,
    Recorder,
    Stats,
    Calculator,
    Loading,
    Settings,
    SettingsDetail,
    LockScreenSettings,
    WallpaperPicker,
    Sleep,
};

enum class AudioLibraryTab : uint8_t {
    All = 0,
    Folders,
    Tracks,
};

enum class ReaderModal : uint8_t {
    None = 0,
    Controls,
    Display,
    StatusLines,
    Toc,
    Marks,
    Search,
    Dictionary,
    Footnote,
    FinishPrompt,
    PagePeek,
};

struct PendingCoverSlot {
    std::string book_path;
    int target_w = 0;
    int target_h = 0;
    lv_obj_t* slot_obj = nullptr;
    uint32_t render_gen = 0;
    bool preserve_aspect = false;
    lv_obj_t* frame_obj = nullptr;
};

struct NavEntry {
    ScreenId screen = ScreenId::Home;
    int detail = 0;
};

struct AudioBrowseItem {
    bool is_container_folder = false;
    bool is_playable_book = false;
    std::string title;
    std::string subtitle;
    std::string full_path;
    std::string parent_book_dir;
    std::string cover_source_path;
    int track_count = 0;
    int resume_track = 0;
    uint8_t progress_pct = 0;
    bool is_playing_now = false;
};

struct ReaderStatusZoneWidgets {
    lv_obj_t* box = nullptr;
    lv_obj_t* ic1 = nullptr;
    lv_obj_t* ic2 = nullptr;
    lv_obj_t* lbl = nullptr;
    int max_w = 0;
    lv_text_align_t align = LV_TEXT_ALIGN_LEFT;
    const char* last_ic1 = nullptr;
    const char* last_ic2 = nullptr;
    std::string last_txt;
};

struct PrerenderSlot {
    int chapter = -1;
    int page = -1;
    std::vector<uint8_t> pixels;
    std::vector<WordBox> words;
};

struct PrecacheJob {
    std::string path;
    int w = 0;
    int h = 0;
    bool preserve_aspect = false;
};

struct AsyncTransferStartJob {
    std::thread worker;
    std::atomic<bool> active{false};
    std::atomic<bool> done{false};
    std::atomic<bool> cancel{false};
    int mode = 0;
    bool radio_ok = false;
    bool server_ok = false;
    std::string error;
};

struct GDriveDownloadJob {
    std::thread worker;
    std::atomic<bool> active{false};
    std::atomic<bool> done{false};
    std::atomic<bool> cancel{false};
    std::atomic<uint64_t> dl_bytes{0};
    std::atomic<uint64_t> total_bytes{0};
    std::mutex mu;
    GDriveFile file;
    bool ok = false;
    std::string saved_path;
    std::string error;
};

struct GDriveListJob {
    std::thread worker;
    std::atomic<bool> active{false};
    std::atomic<bool> done{false};
    std::atomic<bool> cancel{false};
    std::mutex mu;
    std::string folder_id;
    bool ok = false;
    std::vector<GDriveFile> files;
    std::string error;
};

struct KoSyncPullJob {
    std::atomic<bool> active{false};
    std::atomic<bool> done{false};
    std::atomic<bool> cancel{false};
    std::string book_path;
    bool ok = false;
    KoSyncProgress remote{};
    std::thread worker;
};

struct KoSyncPushJob {
    std::atomic<bool> active{false};
    std::atomic<bool> done{false};
    std::atomic<bool> cancel{false};
    std::string status;
    std::thread worker;
};

struct AsyncWifiScanJob {
    std::atomic<bool> active{false};
    std::atomic<bool> done{false};
    std::vector<WifiNetwork> results;
    std::thread worker;
};

struct AsyncWifiConnectJob {
    std::atomic<bool> active{false};
    std::atomic<bool> done{false};
    bool ok = false;
    bool save_creds = false;
    bool from_saved = false;
    std::string ssid;
    std::string pass;
    std::vector<WifiNetwork> scan_after;
    bool did_scan_after = false;
    std::thread worker;
};

struct AsyncBtJob {
    std::atomic<bool> active{false};
    std::atomic<bool> done{false};
    int kind = 0;  // 0=audio_mode, 1=audio_scan, 2=audio_connect, 3=ble_toggle, 4=ble_scan, 5=ble_connect
    BtAudioMode target_mode = BtAudioMode::Off;
    bool ble_enable = false;
    BtDevice dev;
    bool ok = false;
    std::vector<BtDevice> results;
    std::thread worker;
};

struct AsyncNtpJob {
    std::atomic<bool> active{false};
    std::atomic<bool> done{false};
    bool ok = false;
    std::thread worker;
};

struct AsyncStorageStatsJob {
    std::atomic<bool> active{false};
    std::atomic<bool> done{false};
    std::atomic<bool> cancel{false};
    StorageStats result{};
    std::thread worker;
};

struct LibraryProbedMeta {
    std::string full_path;
    uint64_t size_bytes = 0;
    uint64_t mtime_sec = 0;
    BookMeta meta;
};

struct AsyncLibraryProbeJob {
    std::atomic<bool> active{false};
    std::atomic<bool> done{false};
    std::atomic<bool> cancel{false};
    std::atomic<bool> open_library_on_done{false};
    bool refresh_dir_scan = false;
    std::vector<MediaEntry> input_books;
    std::vector<MediaEntry> scanned_books;
    std::vector<MediaEntry> scanned_root_dirs;
    std::vector<LibraryProbedMeta> probed;
    std::thread worker;
};

struct AsyncPluginJob {
    std::atomic<bool> active{false};
    std::atomic<bool> done{false};
    std::atomic<bool> cancel{false};
    int kind = 0;  // 0=fetch_catalog, 1=install_plugin
    std::vector<RemotePluginEntry> catalog;
    std::string status;
    bool ok = false;
    std::thread worker;
};

}  // namespace avocado
