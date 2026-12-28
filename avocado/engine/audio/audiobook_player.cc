#include "avocado/engine/audio/audiobook_player.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_EX_IMPLEMENTATION
#include "minimp3_ex.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace avocado {

namespace {

size_t file_read_cb(void* buf, size_t size, void* user_data) {
    FILE* f = static_cast<FILE*>(user_data);
    return f ? std::fread(buf, 1, size, f) : 0;
}

int file_seek_cb(uint64_t position, void* user_data) {
    FILE* f = static_cast<FILE*>(user_data);
    if (!f) return -1;
    return ::fseeko(f, static_cast<off_t>(position), SEEK_SET) == 0 ? 0 : -1;
}

}  // namespace

struct AudiobookPlayer::Impl {
    FILE* fp = nullptr;
    uint64_t file_size = 0;
    uint64_t audio_start = 0;
    mp3dec_io_t io{};
    mp3dec_ex_t dec{};
    bool dec_open = false;
    int sample_rate = 44100;
    int channels = 2;
    uint64_t total_samples = 0;
    uint64_t played_samples = 0;
    double speed_pos = 0.0;
    std::vector<int16_t> raw_buf;
    std::vector<int16_t> out_buf;
};

AudiobookPlayer::AudiobookPlayer(Hal& hal, std::string settings_dir)
    : impl_(new Impl()), hal_(hal), settings_dir_(std::move(settings_dir)) {}

AudiobookPlayer::~AudiobookPlayer() {
    close();
    delete impl_;
}

int AudiobookPlayer::natural_compare(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[j]);
        if (std::isdigit(ca) && std::isdigit(cb)) {
            while (i < a.size() && a[i] == '0') ++i;
            while (j < b.size() && b[j] == '0') ++j;
            size_t si = i, sj = j;
            while (i < a.size() && std::isdigit(static_cast<unsigned char>(a[i]))) ++i;
            while (j < b.size() && std::isdigit(static_cast<unsigned char>(b[j]))) ++j;
            size_t len_a = i - si, len_b = j - sj;
            if (len_a != len_b) return (len_a < len_b) ? -1 : 1;
            for (size_t k = 0; k < len_a; ++k) {
                if (a[si + k] != b[sj + k]) return (a[si + k] < b[sj + k]) ? -1 : 1;
            }
        } else {
            int la = std::tolower(ca);
            int lb = std::tolower(cb);
            if (la != lb) return (la < lb) ? -1 : 1;
            ++i;
            ++j;
        }
    }
    if (i < a.size()) return 1;
    if (j < b.size()) return -1;
    return 0;
}

std::string AudiobookPlayer::find_folder_cover(const std::string& dir_path) {
    std::error_code ec;
    fs::path d(dir_path);
    if (!fs::exists(d, ec) || !fs::is_directory(d, ec)) return "";
    static const char* kNames[] = {
        "cover.jpg", "cover.jpeg", "cover.png",
        "folder.jpg", "folder.jpeg", "folder.png",
        "album.jpg", "album.jpeg", "album.png",
    };
    for (const auto& entry : fs::directory_iterator(d, ec)) {
        if (ec || !entry.is_regular_file(ec)) continue;
        std::string lname = lower_ascii(entry.path().filename().string());
        for (const char* cand : kNames) {
            if (lname == cand) return entry.path().string();
        }
    }
    return "";
}

std::string AudiobookPlayer::resume_file_path(const std::string& key_dir) const {
    return settings_dir_ + "/audio/" + fnv1a_64_hex(media_rel_key(key_dir)) + ".pos";
}

void AudiobookPlayer::save_resume() const {
    if (state_.book_dir.empty()) return;
    std::error_code ec;
    fs::create_directories(settings_dir_ + "/audio", ec);
    std::string dst = resume_file_path(state_.book_dir);
    std::string tmp = dst + ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        if (!f.good()) return;
        f << "track=" << state_.track_idx << "\n";
        f << "sec=" << state_.elapsed_sec << "\n";
        f << "speed=" << state_.speed_x100 << "\n";
        if (!f.good()) {
            f.close();
            fs::remove(tmp, ec);
            return;
        }
    }
    if (!atomic_replace_file(tmp, dst)) {
        fs::remove(tmp, ec);
    }
}

bool AudiobookPlayer::load_resume(const std::string& key_dir, int& out_track, int& out_sec, int& out_speed) const {
    std::ifstream f(resume_file_path(key_dir));
    if (!f.good()) {
        std::string legacy = settings_dir_ + "/audio/" + fnv1a_64_hex(fs::path(key_dir).filename().string()) + ".pos";
        f.open(legacy);
        if (!f.good()) return false;
    }
    std::string line;
    while (std::getline(f, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        int v = std::atoi(line.substr(eq + 1).c_str());
        if (k == "track") out_track = std::max(0, v);
        else if (k == "sec") out_sec = std::max(0, v);
        else if (k == "speed") out_speed = std::clamp(v, 75, 200);
    }
    return true;
}

AudioResumeSummary AudiobookPlayer::read_resume_summary(const std::string& key_dir) const {
    AudioResumeSummary out;
    out.has_resume = load_resume(key_dir, out.track_idx, out.elapsed_sec, out.speed_x100);
    return out;
}

std::string AudiobookPlayer::current_track_path() const {
    if (state_.tracks.empty() || state_.track_idx < 0 ||
        state_.track_idx >= static_cast<int>(state_.tracks.size())) {
        return "";
    }
    return state_.tracks[static_cast<size_t>(state_.track_idx)].full_path;
}

std::string AudiobookPlayer::current_track_group() const {
    if (state_.tracks.empty() || state_.track_idx < 0 ||
        state_.track_idx >= static_cast<int>(state_.tracks.size())) {
        return "";
    }
    return state_.tracks[static_cast<size_t>(state_.track_idx)].group;
}

void AudiobookPlayer::close_decoder() {
    if (impl_->dec_open) {
        mp3dec_ex_close(&impl_->dec);
        impl_->dec_open = false;
    }
    if (impl_->fp) {
        std::fclose(impl_->fp);
        impl_->fp = nullptr;
    }
    impl_->file_size = 0;
    impl_->audio_start = 0;
    hal_.audio_stop();
}

void AudiobookPlayer::close() {
    if (is_open()) save_resume();
    close_decoder();
    impl_->raw_buf.clear();
    impl_->raw_buf.shrink_to_fit();
    impl_->out_buf.clear();
    impl_->out_buf.shrink_to_fit();
    state_ = AudiobookState{};
    last_timer_ms_ = 0;
    last_save_ms_ = 0;
}

bool AudiobookPlayer::open_book(const std::string& path, const std::string& start_track_path) {
    close();
    std::error_code ec;
    fs::path p(path);
    if (!fs::exists(p, ec)) return false;

    state_.book_dir = path;
    state_.book_name = p.filename().string();

    if (fs::is_directory(p, ec)) {
        // Recursively collect MP3s so multi-folder audiobooks (Part 1/, Disc 2/, etc.) play seamlessly
        auto it = fs::recursive_directory_iterator(
            p, fs::directory_options::skip_permission_denied, ec);
        for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            const auto name = it->path().filename().string();
            std::error_code eec;
            if (name.empty() || name[0] == '.') {
                if (it->is_directory(eec) && !eec) it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(eec) || eec || lower_ext(it->path().string()) != ".mp3") continue;

            fs::path rel_parent = it->path().parent_path().lexically_relative(p);
            std::string grp = (!rel_parent.empty() && rel_parent != ".") ? rel_parent.generic_string() : "";
            state_.tracks.push_back({it->path().stem().string(), it->path().string(), std::move(grp)});
        }
        std::sort(state_.tracks.begin(), state_.tracks.end(),
                  [](const AudioTrack& a, const AudioTrack& b) {
                      int g = natural_compare(a.group, b.group);
                      if (g != 0) return g < 0;
                      int t = natural_compare(a.title, b.title);
                      if (t != 0) return t < 0;
                      return a.full_path < b.full_path;
                  });
    } else if (lower_ext(p.string()) == ".mp3") {
        state_.book_name = p.stem().string();
        state_.tracks.push_back({p.stem().string(), path, ""});
    }

    if (state_.tracks.empty()) {
        state_ = AudiobookState{};
        return false;
    }

    int tr = 0, sec = 0, spd = 100;
    load_resume(path, tr, sec, spd);
    state_.speed_x100 = spd;

    if (!start_track_path.empty()) {
        for (size_t i = 0; i < state_.tracks.size(); ++i) {
            if (state_.tracks[i].full_path == start_track_path) {
                tr = static_cast<int>(i);
                sec = 0;
                break;
            }
        }
    }

    tr = std::clamp(tr, 0, static_cast<int>(state_.tracks.size()) - 1);
    return open_track(tr, sec);
}

bool AudiobookPlayer::open_track(int idx, int resume_sec) {
    if (idx < 0 || idx >= static_cast<int>(state_.tracks.size())) return false;
    close_decoder();

    const auto& tr = state_.tracks[static_cast<size_t>(idx)];
    impl_->fp = std::fopen(tr.full_path.c_str(), "rb");
    if (!impl_->fp) {
        hal_.log("audio", "Failed to open MP3 file: " + tr.full_path);
        return false;
    }
    std::setvbuf(impl_->fp, nullptr, _IOFBF, 32 * 1024);
    if (::fseeko(impl_->fp, 0, SEEK_END) == 0) {
        off_t sz = ::ftello(impl_->fp);
        impl_->file_size = (sz > 0) ? static_cast<uint64_t>(sz) : 0;
        ::fseeko(impl_->fp, 0, SEEK_SET);
    }

    impl_->io.read = file_read_cb;
    impl_->io.read_data = impl_->fp;
    impl_->io.seek = file_seek_cb;
    impl_->io.seek_data = impl_->fp;

    // Constant 32 KB streaming buffer; avoids full-file RAM map and multi-MB frame index allocation.
    if (mp3dec_ex_open_cb(&impl_->dec, &impl_->io, MP3D_SEEK_TO_BYTE | MP3D_DO_NOT_SCAN) != 0 ||
        impl_->dec.info.hz <= 0 || impl_->dec.info.channels <= 0) {
        mp3dec_ex_close(&impl_->dec);
        std::fclose(impl_->fp);
        impl_->fp = nullptr;
        hal_.log("audio", "Failed to decode MP3 header: " + tr.full_path);
        return false;
    }

    impl_->dec_open = true;
    impl_->audio_start = impl_->dec.start_offset;
    impl_->sample_rate = impl_->dec.info.hz;
    impl_->channels = impl_->dec.info.channels;
    impl_->played_samples = 0;
    impl_->speed_pos = 0.0;

    const uint64_t sps = static_cast<uint64_t>(impl_->sample_rate) * static_cast<uint64_t>(impl_->channels);
    if (impl_->dec.vbr_tag_found && impl_->dec.samples > 0 && sps > 0) {
        impl_->total_samples = impl_->dec.samples;
        state_.duration_sec = static_cast<int>(impl_->total_samples / sps);
    } else {
        // shortcut: CBR/tagless VBR estimate from first frame bitrate, ±1-2s on tagless VBR
        uint64_t audio_bytes = (impl_->file_size > impl_->audio_start)
                                   ? (impl_->file_size - impl_->audio_start)
                                   : 0;
        int kbps = impl_->dec.info.bitrate_kbps > 0 ? impl_->dec.info.bitrate_kbps : 128;
        state_.duration_sec = static_cast<int>((audio_bytes * 8ull) / (static_cast<uint64_t>(kbps) * 1000ull));
        impl_->total_samples = static_cast<uint64_t>(std::max(0, state_.duration_sec)) * sps;
    }

    state_.track_idx = idx;
    state_.elapsed_sec = 0;

    if (resume_sec > 0 && resume_sec < state_.duration_sec) {
        seek_absolute(resume_sec);
    }

    if (hal_.bt_audio_mode() == BtAudioMode::Off) {
        hal_.set_bt_audio_mode(BtAudioMode::Speaker);
    }
    hal_.audio_open(impl_->sample_rate, impl_->channels);
    hal_.audio_pause(!state_.playing);
    hal_.log("audio", "Loaded '" + tr.title + "' (" + std::to_string(impl_->sample_rate) +
                          " Hz, " + std::to_string(impl_->channels) + "ch, " +
                          std::to_string(state_.duration_sec) + "s)");
    return true;
}

void AudiobookPlayer::play() {
    if (!impl_->dec_open) return;
    state_.playing = true;
    last_timer_ms_ = 0;
    hal_.audio_pause(false);
}

void AudiobookPlayer::pause() {
    state_.playing = false;
    hal_.audio_pause(true);
    save_resume();
}

void AudiobookPlayer::toggle_play() {
    if (state_.playing) pause();
    else play();
}

void AudiobookPlayer::seek_absolute(int sec) {
    if (!impl_->dec_open) return;
    sec = std::clamp(sec, 0, std::max(0, state_.duration_sec - 1));
    uint64_t audio_bytes = (impl_->file_size > impl_->audio_start)
                               ? (impl_->file_size - impl_->audio_start)
                               : 0;
    uint64_t byte_pos = impl_->audio_start;
    if (state_.duration_sec > 0 && audio_bytes > 0) {
        byte_pos = impl_->audio_start +
                   (audio_bytes * static_cast<uint64_t>(sec)) / static_cast<uint64_t>(state_.duration_sec);
    }
    if (mp3dec_ex_seek(&impl_->dec, byte_pos) == 0) {
        const uint64_t sps = static_cast<uint64_t>(impl_->sample_rate) * static_cast<uint64_t>(impl_->channels);
        impl_->played_samples = static_cast<uint64_t>(sec) * sps;
        impl_->speed_pos = 0.0;
        state_.elapsed_sec = sec;
        hal_.audio_clear_queue();
        save_resume();
    }
}

void AudiobookPlayer::seek_relative(int delta_sec) {
    seek_absolute(state_.elapsed_sec + delta_sec);
}

void AudiobookPlayer::next_track() {
    if (state_.track_idx + 1 < static_cast<int>(state_.tracks.size())) {
        bool was_playing = state_.playing;
        if (open_track(state_.track_idx + 1, 0)) {
            if (was_playing) play();
            save_resume();
        }
    }
}

void AudiobookPlayer::prev_track() {
    if (state_.elapsed_sec > 4) {
        seek_absolute(0);
    } else if (state_.track_idx > 0) {
        bool was_playing = state_.playing;
        if (open_track(state_.track_idx - 1, 0)) {
            if (was_playing) play();
            save_resume();
        }
    }
}

void AudiobookPlayer::select_track(int idx) {
    bool was_playing = state_.playing;
    if (open_track(idx, 0)) {
        if (was_playing) play();
        save_resume();
    }
}

void AudiobookPlayer::cycle_speed() {
    static const int kSpeeds[] = {75, 100, 125, 150, 175, 200};
    for (size_t i = 0; i < 6; ++i) {
        if (state_.speed_x100 == kSpeeds[i]) {
            state_.speed_x100 = kSpeeds[(i + 1) % 6];
            impl_->speed_pos = 0.0;
            save_resume();
            return;
        }
    }
    state_.speed_x100 = 100;
}

void AudiobookPlayer::cycle_sleep_timer() {
    static const int kTimers[] = {0, 15 * 60, 30 * 60, 45 * 60, 60 * 60};
    for (size_t i = 0; i < 5; ++i) {
        if (state_.sleep_timer_sec <= kTimers[i]) {
            state_.sleep_timer_sec = kTimers[(i + 1) % 5];
            return;
        }
    }
    state_.sleep_timer_sec = 0;
}

void AudiobookPlayer::tick(uint32_t now_ms) {
    if (!state_.playing) return;

    // Sleep timer countdown (1-second resolution)
    if (state_.sleep_timer_sec > 0) {
        if (last_timer_ms_ == 0) last_timer_ms_ = now_ms;
        if (now_ms - last_timer_ms_ >= 1000) {
            last_timer_ms_ = now_ms;
            if (--state_.sleep_timer_sec == 0) {
                hal_.log("audio", "Sleep timer expired -> pausing audio");
                pause();
                return;
            }
        }
    }

    if (!impl_->dec_open) return;

    // Periodic checkpoint every 30s so unexpected power loss keeps resume progress without SD wear
    if (last_save_ms_ == 0) last_save_ms_ = now_ms;
    if (now_ms - last_save_ms_ >= 30000) {
        last_save_ms_ = now_ms;
        save_resume();
    }

    // Keep ~2.2 s buffered in HAL output units (survives full GC16/swipe E-ink refreshes with zero underrun).
    // Never decode more input frames than fit in the HAL ring — prevents overflow skips & racing clocks.
    constexpr uint32_t kTargetQueuedMs = 2200u;
    int refills = 0;
    while (hal_.audio_queued_ms() < kTargetQueuedMs && refills < 16) {
        const uint32_t free_in = hal_.audio_free_input_frames();
        const uint32_t max_in = (static_cast<uint64_t>(free_in) *
                                 static_cast<uint64_t>(std::max(75, state_.speed_x100))) / 100u;
        if (max_in < 1152u) break;  // Less than 1 MP3 frame of headroom -> wait for next tick
        ++refills;
        const size_t want_frames = std::min<size_t>(2048u, max_in);
        const size_t want_samples = static_cast<size_t>(impl_->channels) * want_frames;
        impl_->raw_buf.resize(want_samples);
        size_t read = mp3dec_ex_read(&impl_->dec, impl_->raw_buf.data(), want_samples);
        if (read == 0) {
            if (state_.track_idx + 1 < static_cast<int>(state_.tracks.size())) {
                next_track();
            } else {
                pause();
            }
            return;
        }

        impl_->played_samples += read;
        const uint64_t sps = static_cast<uint64_t>(impl_->sample_rate) * static_cast<uint64_t>(impl_->channels);
        if (sps > 0) {
            int el = static_cast<int>(impl_->played_samples / sps);
            state_.elapsed_sec = (state_.duration_sec > 0) ? std::min(el, state_.duration_sec) : el;
        }

        if (state_.speed_x100 == 100) {
            impl_->speed_pos = 0.0;
            hal_.audio_queue_pcm(impl_->raw_buf.data(), read);
        } else {
            const int ch = impl_->channels;
            const size_t in_frames = read / static_cast<size_t>(ch);
            if (in_frames == 0) continue;
            const double rate = static_cast<double>(state_.speed_x100) / 100.0;
            impl_->out_buf.clear();
            impl_->out_buf.reserve((static_cast<size_t>(in_frames / rate) + 2) * static_cast<size_t>(ch));
            double src_f = impl_->speed_pos;
            while (static_cast<size_t>(src_f) < in_frames) {
                size_t i0 = static_cast<size_t>(src_f);
                size_t i1 = std::min(in_frames - 1, i0 + 1);
                double frac = src_f - static_cast<double>(i0);
                for (int c = 0; c < ch; ++c) {
                    double s0 = impl_->raw_buf[i0 * ch + c];
                    double s1 = impl_->raw_buf[i1 * ch + c];
                    impl_->out_buf.push_back(static_cast<int16_t>(s0 + (s1 - s0) * frac));
                }
                src_f += rate;
            }
            impl_->speed_pos = src_f - static_cast<double>(in_frames);
            if (!impl_->out_buf.empty()) {
                hal_.audio_queue_pcm(impl_->out_buf.data(), impl_->out_buf.size());
            }
        }
    }
}

}  // namespace avocado
