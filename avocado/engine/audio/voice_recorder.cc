#include "avocado/engine/audio/voice_recorder.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace avocado {

namespace {

inline void wr16le(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

inline void wr32le(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

inline uint32_t rd32le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline uint16_t rd16le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

}  // namespace

bool parse_wav_chunks(FILE* f, uint16_t& ch_out, uint32_t& sr_out,
                      uint32_t& data_offset_out, uint32_t& data_sz_out);

VoiceRecorder::VoiceRecorder(Hal& hal) : hal_(hal) {}

VoiceRecorder::~VoiceRecorder() { stop_all(); }

bool VoiceRecorder::write_wav_header(FILE* fp, uint32_t data_bytes) const {
    uint8_t hdr[44]{};
    std::memcpy(hdr, "RIFF", 4);
    wr32le(hdr + 4, 36u + data_bytes);
    std::memcpy(hdr + 8, "WAVE", 4);
    std::memcpy(hdr + 12, "fmt ", 4);
    wr32le(hdr + 16, 16u);
    wr16le(hdr + 20, 1u);  // PCM
    wr16le(hdr + 22, kChannels);
    wr32le(hdr + 24, static_cast<uint32_t>(kSampleRate));
    uint32_t byte_rate = static_cast<uint32_t>(kSampleRate) * kChannels * (kBitsPerSample / 8);
    wr32le(hdr + 28, byte_rate);
    wr16le(hdr + 32, static_cast<uint16_t>(kChannels * (kBitsPerSample / 8)));
    wr16le(hdr + 34, kBitsPerSample);
    std::memcpy(hdr + 36, "data", 4);
    wr32le(hdr + 40, data_bytes);
    if (std::fseek(fp, 0, SEEK_SET) != 0) return false;
    return std::fwrite(hdr, 1, sizeof(hdr), fp) == sizeof(hdr);
}

bool VoiceRecorder::start_recording(const std::string& recordings_dir, const RtcDateTime& now) {
    stop_all();
    last_error_.clear();
    std::error_code ec;
    fs::create_directories(recordings_dir, ec);

    char name[64];
    std::snprintf(name, sizeof(name), "REC_%04d%02d%02d_%02d%02d%02d.wav",
                  now.year, now.month, now.day, now.hour, now.minute, now.second);
    std::string dst = recordings_dir + "/" + name;
    // Avoid overwriting if multiple recordings happen in the same second
    for (int seq = 1; fs::exists(dst, ec) && seq < 100; ++seq) {
        std::snprintf(name, sizeof(name), "REC_%04d%02d%02d_%02d%02d%02d_%02d.wav",
                      now.year, now.month, now.day, now.hour, now.minute, now.second, seq);
        dst = recordings_dir + "/" + name;
    }

    if (!hal_.audio_rec_start(kSampleRate)) {
        last_error_ = "Microphone capture failed to start";
        hal_.log("recorder", last_error_);
        return false;
    }

    fp_ = std::fopen(dst.c_str(), "wb");
    if (!fp_) {
        hal_.audio_rec_stop();
        last_error_ = "Cannot open recording file";
        return false;
    }
    if (!write_wav_header(fp_, 0)) {
        std::fclose(fp_);
        fp_ = nullptr;
        hal_.audio_rec_stop();
        last_error_ = "Failed writing WAV header";
        return false;
    }
    active_path_ = dst;
    rec_samples_ = 0;
    rec_flushed_samples_ = 0;
    level_pct_ = 0;
    state_ = RecorderState::Recording;
    hal_.log("recorder", "Recording -> " + fs::path(dst).filename().string());
    return true;
}

void VoiceRecorder::toggle_pause() {
    if (state_ == RecorderState::Recording) {
        state_ = RecorderState::Paused;
        level_pct_ = 0;
    } else if (state_ == RecorderState::Paused) {
        state_ = RecorderState::Recording;
    }
}

std::string VoiceRecorder::stop_recording() {
    if (state_ != RecorderState::Recording && state_ != RecorderState::Paused) return "";
    hal_.audio_rec_stop();
    std::string saved = active_path_;
    if (fp_) {
        uint32_t data_bytes = rec_samples_ * sizeof(int16_t);
        const bool hdr_ok = write_wav_header(fp_, data_bytes);
        const bool flush_ok = (std::fflush(fp_) == 0);
        const bool close_ok = (std::fclose(fp_) == 0);
        fp_ = nullptr;
        if ((!hdr_ok || !flush_ok || !close_ok) && last_error_.empty()) {
            last_error_ = "SD write error finalizing recording";
            hal_.log("recorder", last_error_);
        }
    }
    state_ = RecorderState::Idle;
    level_pct_ = 0;
    hal_.log("recorder", "Saved " + fs::path(saved).filename().string() +
                             " (" + std::to_string(rec_samples_ / kSampleRate) + "s)");
    active_path_.clear();
    return saved;
}

bool VoiceRecorder::start_playback(const std::string& wav_path) {
    stop_all();
    FILE* f = std::fopen(wav_path.c_str(), "rb");
    if (!f) return false;
    uint16_t ch = 1;
    uint32_t sr = kSampleRate;
    uint32_t data_off = 44;
    uint32_t data_sz = 0;
    if (!parse_wav_chunks(f, ch, sr, data_off, data_sz) ||
        std::fseek(f, static_cast<long>(data_off), SEEK_SET) != 0) {
        std::fclose(f);
        return false;
    }

    if (!hal_.audio_open(static_cast<int>(sr), static_cast<int>(ch))) {
        std::fclose(f);
        return false;
    }
    hal_.audio_pause(false);

    fp_ = f;
    active_path_ = wav_path;
    play_sample_rate_ = sr;
    play_channels_ = ch;
    play_data_bytes_ = data_sz;
    play_bytes_read_ = 0;
    uint32_t bytes_per_sec = sr * ch * 2u;
    play_duration_sec_ = bytes_per_sec ? std::max<uint32_t>(1, (data_sz + bytes_per_sec / 2) / bytes_per_sec) : 0;
    level_pct_ = 0;
    state_ = RecorderState::Playing;
    return true;
}

void VoiceRecorder::stop_playback() {
    if (state_ != RecorderState::Playing) return;
    hal_.audio_stop();
    if (fp_) {
        std::fclose(fp_);
        fp_ = nullptr;
    }
    state_ = RecorderState::Idle;
    active_path_.clear();
    play_bytes_read_ = 0;
    play_data_bytes_ = 0;
    level_pct_ = 0;
}

void VoiceRecorder::stop_all() {
    if (state_ == RecorderState::Recording || state_ == RecorderState::Paused) {
        stop_recording();
    } else if (state_ == RecorderState::Playing) {
        stop_playback();
    }
}

void VoiceRecorder::tick(uint32_t now_ms) {
    (void)now_ms;
    if (state_ == RecorderState::Paused) {
        // Drain & discard mic PCM while paused so buffers don't stall/dump stale audio on resume
        hal_.audio_rec_read_pcm(pcm_buf_, sizeof(pcm_buf_) / sizeof(pcm_buf_[0]));
        return;
    }
    if (state_ == RecorderState::Recording && fp_) {
        size_t got = hal_.audio_rec_read_pcm(pcm_buf_, sizeof(pcm_buf_) / sizeof(pcm_buf_[0]));
        if (got > 0) {
            size_t wrote = std::fwrite(pcm_buf_, sizeof(int16_t), got, fp_);
            rec_samples_ += static_cast<uint32_t>(wrote);
            if (wrote < got) {
                last_error_ = "SD card full or write error";
                hal_.log("recorder", "SD write short -> stopping recording cleanly");
                stop_recording();
                return;
            }
            uint32_t peak = 0;
            for (size_t i = 0; i < got; ++i) {
                uint32_t a = static_cast<uint32_t>(std::abs(static_cast<int>(pcm_buf_[i])));
                if (a > peak) peak = a;
            }
            level_pct_ = static_cast<uint8_t>(std::min<uint32_t>(100, (peak * 100u) / 16000u));
            // Checkpoint WAV header + flush every 5s so power loss mid-recording preserves audio up to last checkpoint.
            if (rec_samples_ - rec_flushed_samples_ >= static_cast<uint32_t>(kSampleRate * 5)) {
                if (write_wav_header(fp_, rec_samples_ * static_cast<uint32_t>(sizeof(int16_t)))) {
                    (void)std::fflush(fp_);
                    (void)std::fseek(fp_, 0, SEEK_END);
                }
                rec_flushed_samples_ = rec_samples_;
            }
        }
    } else if (state_ == RecorderState::Playing && fp_) {
        // Keep ~600 ms buffered so E-ink VU/timer refreshes never starve WAV playback (Speaker & BT!)
        int refills = 0;
        while (hal_.audio_queued_bytes() < 24000u && refills < 6) {
            const uint32_t free_in = hal_.audio_free_input_frames();
            if (free_in == 0) break;
            ++refills;
            uint32_t rem_bytes = (play_data_bytes_ > play_bytes_read_)
                                     ? (play_data_bytes_ - play_bytes_read_)
                                     : 0;
            size_t want = std::min<size_t>(sizeof(pcm_buf_) / sizeof(pcm_buf_[0]),
                                           rem_bytes / sizeof(int16_t));
            want = std::min<size_t>(want, static_cast<size_t>(free_in) * std::max<uint16_t>(1, play_channels_));
            size_t got = (want > 0) ? std::fread(pcm_buf_, sizeof(int16_t), want, fp_) : 0;
            if (got > 0) {
                hal_.audio_queue_pcm(pcm_buf_, got);
                play_bytes_read_ += static_cast<uint32_t>(got * sizeof(int16_t));
                uint32_t peak = 0;
                for (size_t i = 0; i < got; ++i) {
                    uint32_t a = static_cast<uint32_t>(std::abs(static_cast<int>(pcm_buf_[i])));
                    if (a > peak) peak = a;
                }
                level_pct_ = static_cast<uint8_t>(std::min<uint32_t>(100, (peak * 100u) / 16000u));
            } else if (hal_.audio_queued_bytes() == 0) {
                stop_playback();
                break;
            } else {
                break;
            }
        }
    }
}

uint32_t VoiceRecorder::elapsed_sec() const {
    if (state_ == RecorderState::Recording || state_ == RecorderState::Paused) {
        return rec_samples_ / kSampleRate;
    }
    if (state_ == RecorderState::Playing && play_sample_rate_ > 0 && play_channels_ > 0) {
        return play_bytes_read_ / (play_sample_rate_ * play_channels_ * 2u);
    }
    return 0;
}

uint8_t VoiceRecorder::playback_progress_pct() const {
    if (state_ != RecorderState::Playing || play_data_bytes_ == 0) return 0;
    uint64_t pct = (static_cast<uint64_t>(play_bytes_read_) * 100ull) / play_data_bytes_;
    return static_cast<uint8_t>(std::min<uint64_t>(100, pct));
}

uint32_t VoiceRecorder::wav_duration_sec(const std::string& wav_path) {
    FILE* f = std::fopen(wav_path.c_str(), "rb");
    if (!f) return 0;
    uint16_t ch = 1;
    uint32_t sr = kSampleRate;
    uint32_t data_off = 0;
    uint32_t data_sz = 0;
    bool ok = parse_wav_chunks(f, ch, sr, data_off, data_sz);
    std::fclose(f);
    if (!ok) return 0;
    uint32_t byte_rate = sr * ch * 2u;
    if (byte_rate == 0) return 0;
    return (data_sz + byte_rate / 2) / byte_rate;
}

bool parse_wav_chunks(FILE* f, uint16_t& ch_out, uint32_t& sr_out,
                      uint32_t& data_offset_out, uint32_t& data_sz_out) {
    uint8_t riff[12]{};
    if (std::fseek(f, 0, SEEK_SET) != 0 || std::fread(riff, 1, 12, f) != 12) return false;
    if (std::memcmp(riff, "RIFF", 4) != 0 || std::memcmp(riff + 8, "WAVE", 4) != 0) return false;

    bool got_fmt = false;
    bool got_data = false;
    uint16_t ch = 1;
    uint32_t sr = 16000;
    uint32_t data_off = 0;
    uint32_t data_sz = 0;

    for (int iter = 0; iter < 32; ++iter) {
        uint8_t chdr[8]{};
        if (std::fread(chdr, 1, 8, f) != 8) break;
        uint32_t csz = rd32le(chdr + 4);
        long body_pos = std::ftell(f);
        if (body_pos < 0) break;

        if (std::memcmp(chdr, "fmt ", 4) == 0 && csz >= 16) {
            uint8_t fbuf[16]{};
            if (std::fread(fbuf, 1, 16, f) != 16) break;
            uint16_t fmt_tag = rd16le(fbuf + 0);
            uint16_t bits_per_sample = rd16le(fbuf + 14);
            if (fmt_tag != 1 || bits_per_sample != 16) return false;  // 16-bit PCM only
            ch = std::clamp<uint16_t>(rd16le(fbuf + 2), 1, 2);
            sr = std::clamp<uint32_t>(rd32le(fbuf + 4), 8000, 96000);
            got_fmt = true;
        } else if (std::memcmp(chdr, "data", 4) == 0) {
            data_off = static_cast<uint32_t>(body_pos);
            data_sz = csz;
            got_data = true;
            if (got_fmt) break;
        }
        if (csz > 0x7FFFFFFEu) break;
        uint64_t skip = static_cast<uint64_t>(csz) + (csz & 1u);
        if (body_pos < 0 || static_cast<uint64_t>(body_pos) + skip > 0x7FFFFFFFu) break;
        if (std::fseek(f, static_cast<long>(static_cast<uint64_t>(body_pos) + skip), SEEK_SET) != 0) break;
    }

    if (!got_fmt || !got_data) return false;
    ch_out = ch;
    sr_out = sr;
    data_offset_out = data_off;
    data_sz_out = data_sz;
    return true;
}

}  // namespace avocado
