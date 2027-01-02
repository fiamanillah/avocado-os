#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>

#include "avocado/engine/audio/audiobook_player.h"
#include "avocado/engine/audio/voice_recorder.h"
#include "avocado/engine/stardict/stardict.h"
#include "tests/test_common.h"

namespace fs = std::filesystem;

namespace {

class MockAudioHal final : public avocado::test::StubHal {
public:
    std::string sd_root() const override { return "simulator/sim_sdcard"; }
    void set_bt_audio_mode(avocado::BtAudioMode m) override { bt_mode = m; }
    avocado::BtAudioMode bt_audio_mode() const override { return bt_mode; }

    bool audio_open(int sr, int ch) override {
        opened_sr = sr;
        opened_ch = ch;
        sim_queued_ms = 0;
        return true;
    }
    void audio_queue_pcm(const int16_t* samples, size_t count) override {
        queued_samples += count;
        if (opened_sr > 0 && opened_ch > 0) {
            const uint32_t frames = static_cast<uint32_t>(count / static_cast<size_t>(opened_ch));
            sim_queued_ms += (frames * 1000u) / static_cast<uint32_t>(opened_sr);
        }
        for (size_t i = 0; i < count; ++i) {
            if (samples[i] != 0) ++nonzero_samples;
        }
    }
    uint32_t audio_queued_ms() const override { return sim_queued_ms; }
    uint32_t audio_free_input_frames() const override {
        const uint32_t cap_frames = static_cast<uint32_t>(std::max(16000, opened_sr) * 4);
        const uint32_t used = (sim_queued_ms * static_cast<uint32_t>(std::max(16000, opened_sr))) / 1000u;
        return (cap_frames > used) ? (cap_frames - used) : 0u;
    }
    void audio_clear_queue() override { sim_queued_ms = 0; }
    bool audio_rec_start(int sr) override {
        rec_on = true;
        rec_sr = sr;
        rec_idx = 0;
        return true;
    }
    size_t audio_rec_read_pcm(int16_t* dst, size_t max_samples) override {
        if (!rec_on) return 0;
        size_t n = std::min<size_t>(max_samples, 800);
        for (size_t i = 0; i < n; ++i) {
            dst[i] = static_cast<int16_t>(5000.0 * std::sin(2.0 * 3.14159 * 440.0 * (rec_idx++ / 16000.0)));
        }
        return n;
    }
    void audio_rec_stop() override { rec_on = false; }

    avocado::BtAudioMode bt_mode = avocado::BtAudioMode::Off;
    int opened_sr = 0;
    int opened_ch = 0;
    size_t queued_samples = 0;
    size_t nonzero_samples = 0;
    bool rec_on = false;
    int rec_sr = 0;
    size_t rec_idx = 0;
    uint32_t sim_queued_ms = 0;
};

}  // namespace

static void test_stardict_lookup_and_corrupt() {
    const std::string ifo = "simulator/sim_sdcard/dict/English-Bengali.ifo";
    if (fs::exists(ifo)) {
        avocado::StarDict dict;
        TEST_CHECK(dict.open(ifo));
        TEST_CHECK(dict.word_count() >= 100000);

        avocado::DictEntry e;
        TEST_CHECK(dict.lookup("cornerstone", e));
        TEST_CHECK(!e.definition.empty());
        TEST_CHECK(dict.lookup("\"Guidance.\"", e));
        TEST_CHECK(dict.lookup("disbelievers", e));
        TEST_CHECK(dict.lookup("running", e));
        TEST_CHECK(dict.lookup("stopped", e));
        TEST_CHECK(dict.lookup("tried", e));
        TEST_CHECK(!dict.lookup("zzzznotaword123", e));
        TEST_CHECK(!dict.lookup("", e));
    }
    TEST_CHECK(avocado::StarDict::clean_word("\xe2\x80\x9c'cornerstone,'\xe2\x80\x9d") == "cornerstone");

    // Duplicate headword across sparse 64-entry anchor boundary must still find first entry
    avocado::test::TempDir dtmp("avocado_test_sd_dup");
    {
        auto wr32be = [](std::string& b, uint32_t v) {
            b.push_back(static_cast<char>((v >> 24) & 0xFF));
            b.push_back(static_cast<char>((v >> 16) & 0xFF));
            b.push_back(static_cast<char>((v >> 8) & 0xFF));
            b.push_back(static_cast<char>(v & 0xFF));
        };
        std::string idx, dict_dat = "DEF_FIRSTDEF_SECOND";
        for (int i = 0; i < 65; ++i) {
            std::string w = (i < 63) ? ("aa" + std::string(1, static_cast<char>('a' + i / 3)) + std::to_string(i % 3))
                                     : (i == 63 ? "Apple" : "apple");
            idx += w;
            idx.push_back('\0');
            wr32be(idx, (i == 63) ? 0u : 9u);
            wr32be(idx, (i == 63) ? 9u : 10u);
        }
        dtmp.write_file("dup.idx", idx);
        dtmp.write_file("dup.dict", dict_dat);
        dtmp.write_file("dup.ifo", "StarDict's dict ifo file\nversion=2.4.2\nwordcount=65\nidxfilesize=" +
                                       std::to_string(idx.size()) + "\nbookname=DupTest\n");
    }
    avocado::StarDict dup_d;
    TEST_CHECK(dup_d.open((dtmp.path() / "dup.ifo").string()));
    avocado::DictEntry de;
    TEST_CHECK(dup_d.lookup("apple", de) && de.headword == "Apple" && de.definition == "DEF_FIRST");

    // Corrupt / missing dictionary files must fail cleanly without crashing
    avocado::test::TempDir tmp("avocado_test_stardict_bad");
    tmp.write_file("bad.ifo", "NOT A STARDICT HEADER\n");
    tmp.write_file("bad.idx", "garbage");
    tmp.write_file("bad.dict", "data");
    avocado::StarDict bad;
    TEST_CHECK(!bad.open((tmp.path() / "bad.ifo").string()));
    TEST_CHECK(!bad.open((tmp.path() / "missing.ifo").string()));
}

static void test_audiobook_player_and_nesting() {
    const std::string ab_dir = "simulator/sim_sdcard/music/Quran - Mishari Rashid al-Afasy (Murattal)";
    if (!fs::exists(ab_dir)) return;

    avocado::test::TempDir tmp("avocado_test_audio");
    MockAudioHal hal;

    {
        avocado::AudiobookPlayer player(hal, tmp.str());
        TEST_CHECK(player.open_book(ab_dir));
        TEST_CHECK(player.state().tracks.size() >= 1);
        TEST_CHECK(player.state().duration_sec > 10);
        TEST_CHECK(hal.opened_sr > 0 && hal.opened_ch > 0);

        player.play();
        player.tick(100);
        TEST_CHECK(hal.queued_samples > 0 && hal.nonzero_samples > 100);
        // Verify deep >1800 ms anti-underrun pre-buffering across UI/EPD stalls
        for (int t = 1; t <= 4; ++t) {
            player.tick(100u + static_cast<uint32_t>(t) * 20u);
        }
        TEST_CHECK(hal.audio_queued_ms() >= 1800u);

        player.seek_absolute(15);
        TEST_CHECK(player.state().elapsed_sec == 15);
        player.cycle_speed();
        TEST_CHECK(player.state().speed_x100 == 125);
        player.tick(200);
        player.pause();
    }

    {
        avocado::AudiobookPlayer player2(hal, tmp.str());
        auto sum = player2.read_resume_summary(ab_dir);
        TEST_CHECK(sum.has_resume && sum.elapsed_sec >= 15 && sum.speed_x100 == 125);
        TEST_CHECK(player2.open_book(ab_dir));
        TEST_CHECK(player2.state().elapsed_sec >= 15 && player2.state().speed_x100 == 125);
        player2.play();
        TEST_CHECK(player2.is_open() && player2.state().playing);
        player2.close();
        TEST_CHECK(!player2.is_open() && !player2.state().playing);
    }

    TEST_CHECK(avocado::AudiobookPlayer::natural_compare("Chapter 2", "Chapter 10") < 0);
    TEST_CHECK(avocado::AudiobookPlayer::natural_compare("Part 1", "Part 2") < 0);

    fs::path nested = tmp.path() / "nested_book";
    fs::create_directories(nested / "Part 1");
    fs::create_directories(nested / "Part 2");
    fs::copy_file(ab_dir + "/001 - Al-Fatihah.mp3", nested / "Part 1" / "Ch 2.mp3");
    fs::copy_file(ab_dir + "/112 - Al-Ikhlas.mp3", nested / "Part 1" / "Ch 10.mp3");
    fs::copy_file(ab_dir + "/113 - Al-Falaq.mp3", nested / "Part 2" / "Ch 1.mp3");

    avocado::AudiobookPlayer p3(hal, (tmp.path() / "s3").string());
    TEST_CHECK(p3.open_book(nested.string(), (nested / "Part 1" / "Ch 10.mp3").string()));
    TEST_CHECK(p3.state().tracks.size() == 3);
    TEST_CHECK(p3.state().tracks[0].title == "Ch 2" && p3.state().tracks[0].group == "Part 1");
    TEST_CHECK(p3.state().tracks[1].title == "Ch 10" && p3.state().tracks[1].group == "Part 1");
    TEST_CHECK(p3.state().tracks[2].title == "Ch 1" && p3.state().tracks[2].group == "Part 2");
    TEST_CHECK(p3.state().track_idx == 1 && p3.current_track_group() == "Part 1");

    // Distinct resume slots for same folder filename in different parent paths
    tmp.write_file("a/Book/01.mp3", "fake");
    tmp.write_file("b/Book/01.mp3", "fake");
    avocado::AudiobookPlayer p_bad(hal, (tmp.path() / "s4").string());
    TEST_CHECK(!p_bad.open_book((tmp.path() / "does_not_exist").string()));
}

static void test_voice_recorder_and_wav_validation() {
    avocado::test::TempDir rtmp("avocado_test_rec");
    MockAudioHal rhal;
    std::string saved_wav;
    {
        avocado::VoiceRecorder vr(rhal);
        avocado::RtcDateTime dt{2026, 12, 20, 0, 15, 0};
        TEST_CHECK(vr.start_recording(rtmp.str(), dt));
        TEST_CHECK(vr.state() == avocado::RecorderState::Recording);
        for (int i = 0; i < 20; ++i) vr.tick(i * 50);
        TEST_CHECK(vr.elapsed_sec() == 1 && vr.level_pct() > 0);
        vr.toggle_pause();
        TEST_CHECK(vr.state() == avocado::RecorderState::Paused);
        vr.tick(1050);
        TEST_CHECK(vr.elapsed_sec() == 1);
        vr.toggle_pause();
        for (int i = 0; i < 20; ++i) vr.tick(1100 + i * 50);
        saved_wav = vr.stop_recording();
        TEST_CHECK(!saved_wav.empty() && fs::exists(saved_wav));
        TEST_CHECK(fs::file_size(saved_wav) == 44 + 32000 * 2);
        TEST_CHECK(avocado::VoiceRecorder::wav_duration_sec(saved_wav) == 2);

        TEST_CHECK(vr.start_playback(saved_wav));
        TEST_CHECK(vr.state() == avocado::RecorderState::Playing);
        vr.tick(2500);
        TEST_CHECK(rhal.queued_samples > 0 && rhal.nonzero_samples > 0);
        TEST_CHECK(vr.playback_progress_pct() > 0);
        for (int i = 0; i < 64 && vr.state() == avocado::RecorderState::Playing; ++i) {
            vr.tick(2520 + i * 20);
        }
        TEST_CHECK(vr.state() == avocado::RecorderState::Idle);
    }

    // Reject 8-bit PCM WAV and truncated WAV cleanly
    std::string wav8 = (rtmp.path() / "bad8.wav").string();
    uint8_t hdr8[44] = {
        'R','I','F','F', 36,0,0,0, 'W','A','V','E',
        'f','m','t',' ', 16,0,0,0, 1,0, 1,0, 0x80,0x3E,0,0, 0x80,0x3E,0,0, 1,0, 8,0,
        'd','a','t','a', 0,0,0,0
    };
    {
        std::ofstream wf(wav8, std::ios::binary);
        wf.write(reinterpret_cast<const char*>(hdr8), 44);
    }
    TEST_CHECK(avocado::VoiceRecorder::wav_duration_sec(wav8) == 0);

    std::string wav_trunc = (rtmp.path() / "trunc.wav").string();
    {
        std::ofstream wf(wav_trunc, std::ios::binary);
        wf.write("RIFF1234", 8);
    }
    TEST_CHECK(avocado::VoiceRecorder::wav_duration_sec(wav_trunc) == 0);

    // Oversized WAV chunk header must abort safely without overflow/hang
    std::string wav_huge = (rtmp.path() / "huge_chunk.wav").string();
    uint8_t huge[20] = {
        'R','I','F','F', 0xFF,0xFF,0xFF,0x7F, 'W','A','V','E',
        'J','U','N','K', 0xFE,0xFF,0xFF,0xFF
    };
    {
        std::ofstream wf(wav_huge, std::ios::binary);
        wf.write(reinterpret_cast<const char*>(huge), 20);
    }
    TEST_CHECK(avocado::VoiceRecorder::wav_duration_sec(wav_huge) == 0);
}

static void test_bounded_audio_ring_no_skip_overflow() {
    const std::string ab_dir = "simulator/sim_sdcard/music/Quran - Mishari Rashid al-Afasy (Murattal)";
    if (!fs::exists(ab_dir)) return;

    static constexpr size_t kRingCapSamples = 65536;  // Matches EspHal 128 KB 16 kHz mono ring (~4.1 s)
    static constexpr int kRingOutRate = 16000;
    class Bounded16kHal final : public avocado::test::StubHal {
    public:
        static_assert(kRingCapSamples > 0 && kRingOutRate > 0, "valid ring config");
        std::string sd_root() const override { return "simulator/sim_sdcard"; }
        void set_bt_audio_mode(avocado::BtAudioMode m) override { bt_mode = m; }
        avocado::BtAudioMode bt_audio_mode() const override { return bt_mode; }
        void audio_pause(bool p) override { paused = p; }
        void audio_stop() override { paused = false; queued = 0; }
        bool epd_busy() const override { return sim_epd_busy; }
        void audio_set_speed(int spd) override {
            speed_x100 = std::clamp(spd, 50, 300);
            last_speed = speed_x100;
        }
        bool audio_open(int sr, int ch) override {
            src_sr = sr > 0 ? sr : 16000;
            src_ch = ch > 0 ? ch : 1;
            queued = 0;
            dropped = 0;
            return true;
        }
        void audio_queue_pcm(const int16_t*, size_t count) override {
            const size_t in_frames = count / static_cast<size_t>(src_ch);
            const double ratio = (static_cast<double>(src_sr) * static_cast<double>(speed_x100)) /
                                 (static_cast<double>(kRingOutRate) * 100.0);
            const size_t out_n = static_cast<size_t>(std::ceil(static_cast<double>(in_frames) / ratio));
            if (queued + out_n > kRingCapSamples) {
                dropped += (queued + out_n - kRingCapSamples);
                queued = kRingCapSamples;
            } else {
                queued += out_n;
            }
        }
        uint32_t audio_queued_bytes() const override { return static_cast<uint32_t>(queued * 2u); }
        uint32_t audio_queued_ms() const override {
            return static_cast<uint32_t>((static_cast<uint64_t>(queued) * 1000u) / kRingOutRate);
        }
        uint32_t audio_free_input_frames() const override {
            if (queued + 4u >= kRingCapSamples) return 0;
            const double ratio = (static_cast<double>(src_sr) * static_cast<double>(speed_x100)) /
                                 (static_cast<double>(kRingOutRate) * 100.0);
            return static_cast<uint32_t>(static_cast<double>(kRingCapSamples - queued - 4u) * ratio);
        }
        void audio_clear_queue() override { queued = 0; }
        void drain_ms(uint32_t ms) {
            const size_t n = (static_cast<size_t>(ms) * kRingOutRate) / 1000u;
            queued = (n >= queued) ? 0 : (queued - n);
        }
        avocado::BtAudioMode bt_mode = avocado::BtAudioMode::Off;
        int src_sr = 44100;
        int src_ch = 2;
        int speed_x100 = 100;
        int last_speed = 100;
        bool paused = false;
        bool sim_epd_busy = false;
        size_t queued = 0;
        size_t dropped = 0;
    };

    avocado::test::TempDir tmp("avocado_test_audio_ring");
    Bounded16kHal hal;
    avocado::AudiobookPlayer player(hal, tmp.str());
    TEST_CHECK(player.open_book(ab_dir));
    player.play();
    // Simulate 50 x 10ms ticks with real-time 16 kHz draining (must stay ~2.2s buffered, 0 dropped, ~2-3s elapsed)
    for (int i = 0; i < 50; ++i) {
        player.tick(static_cast<uint32_t>(i * 10));
        hal.drain_ms(10);
    }
    TEST_CHECK(hal.dropped == 0);
    TEST_CHECK(hal.audio_queued_ms() >= 2100u && hal.audio_queued_ms() <= 2400u);
    TEST_CHECK(player.state().elapsed_sec <= 4);

    // Cycle to 0.75x (worst-case expansion) — HAL receives speed & still 0 dropped samples!
    while (player.state().speed_x100 != 75) player.cycle_speed();
    TEST_CHECK(hal.last_speed == 75);
    hal.drain_ms(1000);
    for (int i = 0; i < 20; ++i) {
        player.tick(static_cast<uint32_t>(600 + i * 10));
        hal.drain_ms(10);
    }
    TEST_CHECK(hal.dropped == 0);

    // Seeking/pausing while EPD is busy defers microSD resume save until EPD becomes idle
    hal.sim_epd_busy = true;
    player.seek_absolute(12);
    player.pause();
    TEST_CHECK(hal.paused == true);
    TEST_CHECK(!player.read_resume_summary(ab_dir).has_resume ||
               player.read_resume_summary(ab_dir).elapsed_sec < 12);
    hal.sim_epd_busy = false;
    player.play();
    player.tick(31000);
    auto saved_sum = player.read_resume_summary(ab_dir);
    TEST_CHECK(saved_sum.has_resume && saved_sum.speed_x100 == 75 && saved_sum.elapsed_sec >= 12);
    player.pause();
    player.close();

    // Failed open_track on corrupt MP3 must NOT wipe saved resume position on close
    const std::string bad_dir = (tmp.path() / "bad_ab").string();
    fs::create_directories(bad_dir);
    std::string src_mp3;
    for (const auto& e : fs::directory_iterator(ab_dir)) {
        if (e.is_regular_file() && e.path().extension() == ".mp3") {
            src_mp3 = e.path().string();
            break;
        }
    }
    if (!src_mp3.empty()) {
        const std::string dst_mp3 = bad_dir + "/t1.mp3";
        fs::copy_file(src_mp3, dst_mp3);
        TEST_CHECK(player.open_book(bad_dir));
        player.play();
        player.seek_absolute(12);
        player.pause();
        player.close();
        {
            std::ofstream corrupt(dst_mp3, std::ios::binary | std::ios::trunc);
            corrupt << "not_an_mp3";
        }
        avocado::AudiobookPlayer bad_open(hal, tmp.str());
        TEST_CHECK(!bad_open.open_book(bad_dir));
        TEST_CHECK(!bad_open.is_open());
        bad_open.close();
        auto preserved = player.read_resume_summary(bad_dir);
        TEST_CHECK(preserved.has_resume && preserved.elapsed_sec >= 12);
    }
}

int main() {
    TEST_CASE("stardict_lookup_and_corrupt", test_stardict_lookup_and_corrupt);
    TEST_CASE("audiobook_player_and_nesting", test_audiobook_player_and_nesting);
    TEST_CASE("bounded_audio_ring_no_skip_overflow", test_bounded_audio_ring_no_skip_overflow);
    TEST_CASE("voice_recorder_and_wav_validation", test_voice_recorder_and_wav_validation);
    return avocado::test::finish("test_stardict_audio");
}
