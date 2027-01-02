#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "avocado/hal/avocado_hal.h"

namespace avocado {

enum class RecorderState : uint8_t {
    Idle = 0,
    Recording,
    Paused,
    Playing,
};

// O(1)-RAM 16 kHz 16-bit mono WAV voice recorder & clip player.
// Streams straight to/from FILE* using a fixed 2 KB stack/member PCM buffer.
class VoiceRecorder {
public:
    static constexpr int kSampleRate = 16000;
    static constexpr uint16_t kChannels = 1;
    static constexpr uint16_t kBitsPerSample = 16;

    explicit VoiceRecorder(Hal& hal);
    ~VoiceRecorder();

    VoiceRecorder(const VoiceRecorder&) = delete;
    VoiceRecorder& operator=(const VoiceRecorder&) = delete;

    bool start_recording(const std::string& recordings_dir, const RtcDateTime& now);
    void toggle_pause();
    // Finalizes WAV header, closes file, and returns saved path (empty if not recording).
    std::string stop_recording();

    bool start_playback(const std::string& wav_path);
    void stop_playback();
    void stop_all();

    void tick(uint32_t now_ms);

    RecorderState state() const { return state_; }
    uint32_t elapsed_sec() const;
    uint32_t playback_duration_sec() const { return play_duration_sec_; }
    uint8_t playback_progress_pct() const;
    uint8_t level_pct() const { return level_pct_; }
    const std::string& active_path() const { return active_path_; }
    const std::string& last_error() const { return last_error_; }

    static uint32_t wav_duration_sec(const std::string& wav_path);

private:
    bool write_wav_header(FILE* fp, uint32_t data_bytes) const;

    Hal& hal_;
    RecorderState state_ = RecorderState::Idle;
    FILE* fp_ = nullptr;
    std::string active_path_;
    std::string last_error_;
    uint32_t rec_samples_ = 0;
    uint32_t rec_flushed_samples_ = 0;
    uint32_t play_data_bytes_ = 0;
    uint32_t play_bytes_read_ = 0;
    uint32_t play_sample_rate_ = kSampleRate;
    uint16_t play_channels_ = kChannels;
    uint32_t play_duration_sec_ = 0;
    uint8_t level_pct_ = 0;
    int16_t pcm_buf_[1024]{};
};

}  // namespace avocado
