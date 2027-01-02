#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "avocado/hal/avocado_hal.h"

namespace avocado {

struct AudioTrack {
    std::string title;
    std::string full_path;
    std::string group;  // Optional subfolder/disc/part label for nested multi-folder books
};

struct AudioResumeSummary {
    int track_idx = 0;
    int elapsed_sec = 0;
    int speed_x100 = 100;
    bool has_resume = false;
};

struct AudiobookState {
    std::string book_name;
    std::string book_dir;
    std::vector<AudioTrack> tracks;
    int track_idx = 0;
    int elapsed_sec = 0;
    int duration_sec = 0;
    int speed_x100 = 100;       // 75..200 (0.75x..2.0x)
    int sleep_timer_sec = 0;    // 0 = Off, >0 countdown
    bool playing = false;
};

// Streaming MP3 audiobook engine reusing upstream CloudZao minimp3 (O(1) 32 KB streaming RAM).
class AudiobookPlayer {
public:
    AudiobookPlayer(Hal& hal, std::string settings_dir);
    ~AudiobookPlayer();

    AudiobookPlayer(const AudiobookPlayer&) = delete;
    AudiobookPlayer& operator=(const AudiobookPlayer&) = delete;

    // Open a folder of MP3s (including nested chapter subfolders) or a single MP3 file.
    // If start_track_path is non-empty, starts directly at that track; otherwise resumes saved pos.
    bool open_book(const std::string& path, const std::string& start_track_path = "");
    void close();
    bool is_open() const { return !state_.tracks.empty(); }

    void play();
    void pause();
    void toggle_play();
    void seek_relative(int delta_sec);
    void seek_absolute(int sec);
    void next_track();
    void prev_track();
    void select_track(int idx);
    void cycle_speed();
    void cycle_sleep_timer();

    // Pump audio frames cleanly from the main loop (non-blocking, bounded work).
    void tick(uint32_t now_ms);

    const AudiobookState& state() const { return state_; }
    std::string current_track_path() const;
    std::string current_track_group() const;

    // Fast metadata/resume helpers (zero MP3 decoding).
    AudioResumeSummary read_resume_summary(const std::string& key_dir) const;
    static int natural_compare(const std::string& a, const std::string& b);
    static std::string find_folder_cover(const std::string& dir_path);

private:
    bool open_track(int idx, int resume_sec);
    void close_decoder();
    void save_resume() const;
    void mark_or_save_resume();
    bool load_resume(const std::string& key_dir, int& out_track, int& out_sec, int& out_speed) const;
    std::string resume_file_path(const std::string& key_dir) const;

    struct Impl;
    Impl* impl_ = nullptr;
    Hal& hal_;
    std::string settings_dir_;
    AudiobookState state_;
    uint32_t last_timer_ms_ = 0;
    uint32_t last_save_ms_ = 0;
    mutable bool resume_dirty_ = false;
};

}  // namespace avocado
