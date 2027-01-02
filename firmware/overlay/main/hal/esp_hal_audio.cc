#include "hal/esp_hal_internal.h"

namespace avocado {

using namespace esp_hal_internal;

// ============================================================================
// Audio PCM Playback & Microphone Recording (I2S Duplex)
// ============================================================================

void EspHal::audio_tx_task_entry(void* arg) {
    auto* self = static_cast<EspHal*>(arg);
    self->audio_tx_loop();
    {
        std::lock_guard<std::mutex> lk(self->audio_mu_);
        self->audio_task_.store(nullptr, std::memory_order_release);
    }
    if (self->audio_done_sem_) xSemaphoreGive(self->audio_done_sem_);
    vTaskDelete(nullptr);
}

void EspHal::audio_tx_loop() {
    constexpr size_t kDmaFrame = AUDIO_CODEC_DMA_FRAME_NUM;       // 240 frames (15 ms @ 16 kHz)
    constexpr size_t kChunkFrames = kDmaFrame * 4;                // 960 frames (60 ms) DMA-aligned burst
    constexpr size_t kPrePrimeFrames = kDmaFrame * 8;             // 1920 frames (120 ms) before starting DMA
    constexpr uint16_t kFadeSamples = 96;                         // 6 ms ramp to prevent switch/underrun pops
    std::vector<int16_t> chunk;
    chunk.reserve(kChunkFrames);
    bool pa_on = false;
    bool primed = false;
    int applied_vol = -1;
    int16_t last_sample = 0;
    uint8_t prime_waits = 0;
    bool logged_first_write = false;

    auto flush_fade_zero = [&](AudioCodec* codec) {
        if (last_sample == 0 || codec == nullptr || !codec->HardwareReady()) {
            last_sample = 0;
            return;
        }
        chunk.resize(kDmaFrame);
        for (size_t i = 0; i < kDmaFrame; ++i) {
            if (i < kFadeSamples) {
                chunk[i] = static_cast<int16_t>(
                    (static_cast<int32_t>(last_sample) * static_cast<int32_t>(kFadeSamples - 1 - i)) /
                    static_cast<int32_t>(kFadeSamples));
            } else {
                chunk[i] = 0;
            }
        }
        codec->OutputData(chunk);
        last_sample = 0;
    };

    while (audio_running_.load(std::memory_order_acquire)) {
        if (audio_paused_.load(std::memory_order_relaxed)) {
            if (pa_on) {
                flush_fade_zero(BluetoothAudio_GetCodec());
                BluetoothAudio_SetPa(false);
                pa_on = false;
            } else {
                last_sample = 0;
            }
            if (!rec_active_.load(std::memory_order_acquire)) {
                release_codec_if_idle(/*ignore_audio_task=*/true);
            }
            applied_vol = -1;
            primed = false;
            prime_waits = 0;
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        const bool tx_mode = (bt_mode_.load(std::memory_order_acquire) == BtAudioMode::HeadphonesTx);
        if (tx_mode) {
            // Mode 2 (BT A2DP TX): BluetoothAudio_ModeReady() is Mode-1-only!
            // Stream directly through I2S BTAudioCodec with onboard speaker PA suppressed.
            epd_board_adapter_pa_set_suppressed(true);
            auto* codec = BluetoothAudio_GetCodec();
            if (!codec) {
                vTaskDelay(pdMS_TO_TICKS(25));
                continue;
            }
            if (!codec->HardwareReady()) {
                std::lock_guard<std::mutex> clk(codec_hw_mu_);
                if (!codec->HardwareReady()) {
                    codec->Start();
                    codec->EnableOutput(true);
                }
                applied_vol = -1;
                vTaskDelay(pdMS_TO_TICKS(15));
                continue;
            }
            const int target_vol = static_cast<int>(audio_volume_.load(std::memory_order_relaxed));
            if (applied_vol != target_vol) {
                std::lock_guard<std::mutex> clk(codec_hw_mu_);
                codec->SetOutputVolume(target_vol);
                applied_vol = target_vol;
            }
            pa_on = false;
        } else {
            // Mode 1 (Onboard Speaker)
            epd_board_adapter_pa_set_suppressed(false);
            if (!BluetoothAudio_ModeReady()) {
                applied_vol = -1;
                pa_on = false;
                auto st = BluetoothAudio_GetState();
                if (st == BluetoothAudioState::Failed) {
                    recover_bt_chip_once();
                } else if (st == BluetoothAudioState::NotReady) {
                    BluetoothAudio_RequestModeInit();
                }
                vTaskDelay(pdMS_TO_TICKS(40));
                continue;
            }
            if (!BluetoothAudio_EnsureStarted()) {
                applied_vol = -1;
                pa_on = false;
                vTaskDelay(pdMS_TO_TICKS(25));
                continue;
            }
            const int target_vol = static_cast<int>(audio_volume_.load(std::memory_order_relaxed));
            if (applied_vol != target_vol) {
                if (auto* codec = BluetoothAudio_GetCodec()) {
                    std::lock_guard<std::mutex> clk(codec_hw_mu_);
                    codec->SetOutputVolume(target_vol);
                }
                applied_vol = target_vol;
            }
        }
        chunk.clear();
        size_t avail = 0;
        {
            std::lock_guard<std::mutex> lk(audio_mu_);
            avail = pcm_count_;
            if (!primed && avail < kPrePrimeFrames && prime_waits < 6) {
                avail = 0;  // let loop wait up to ~60 ms for initial pre-buffer
            } else {
                size_t n = 0;
                if (avail >= kChunkFrames) {
                    n = kChunkFrames;
                } else if (avail >= kDmaFrame) {
                    n = (avail / kDmaFrame) * kDmaFrame;
                } else if (avail > 0 && !primed) {
                    n = avail;
                }
                if (n > 0) {
                    const size_t cap = pcm_ring_.size();
                    const size_t first = std::min(n, cap - pcm_head_);
                    chunk.insert(chunk.end(), pcm_ring_.begin() + static_cast<std::ptrdiff_t>(pcm_head_),
                                 pcm_ring_.begin() + static_cast<std::ptrdiff_t>(pcm_head_ + first));
                    if (n > first) {
                        chunk.insert(chunk.end(), pcm_ring_.begin(),
                                     pcm_ring_.begin() + static_cast<std::ptrdiff_t>(n - first));
                    }
                    pcm_head_ = (pcm_head_ + n) % cap;
                    pcm_count_ -= n;
                    primed = true;
                    prime_waits = 0;
                }
            }
        }
        if (chunk.empty()) {
            if (!primed) {
                ++prime_waits;
                (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
                continue;
            }
            // Wait up to 10 ms for next chunk before treating it as an underrun
            (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
            bool call_fade = false;
            {
                std::lock_guard<std::mutex> lk(audio_mu_);
                if (pcm_count_ == 0) {
                    primed = false;
                    prime_waits = 0;
                    audio_fade_in_rem_.store(kFadeSamples, std::memory_order_relaxed);
                    call_fade = true;
                } else if (pcm_count_ > 0 && pcm_count_ < kDmaFrame) {
                    // Drain final sub-block tail cleanly and pad to full DMA descriptor
                    const size_t n = pcm_count_;
                    const size_t cap = pcm_ring_.size();
                    const size_t first = std::min(n, cap - pcm_head_);
                    chunk.insert(chunk.end(), pcm_ring_.begin() + static_cast<std::ptrdiff_t>(pcm_head_),
                                 pcm_ring_.begin() + static_cast<std::ptrdiff_t>(pcm_head_ + first));
                    if (n > first) {
                        chunk.insert(chunk.end(), pcm_ring_.begin(),
                                     pcm_ring_.begin() + static_cast<std::ptrdiff_t>(n - first));
                    }
                    pcm_head_ = (pcm_head_ + n) % cap;
                    pcm_count_ -= n;
                    chunk.resize(kDmaFrame, 0);
                }
            }
            if (call_fade) {
                flush_fade_zero(BluetoothAudio_GetCodec());
            }
            if (chunk.empty()) continue;
        }
        uint16_t fade_rem = audio_fade_in_rem_.load(std::memory_order_relaxed);
        if (fade_rem > 0) {
            const size_t n = chunk.size();
            size_t step_idx = kFadeSamples > fade_rem ? (kFadeSamples - fade_rem) : 0;
            for (size_t i = 0; i < n && step_idx < kFadeSamples; ++i, ++step_idx) {
                chunk[i] = static_cast<int16_t>(
                    (static_cast<int32_t>(chunk[i]) * static_cast<int32_t>(step_idx)) /
                    static_cast<int32_t>(kFadeSamples));
            }
            const uint16_t new_rem = (step_idx >= kFadeSamples) ? 0 : static_cast<uint16_t>(kFadeSamples - step_idx);
            audio_fade_in_rem_.store(new_rem, std::memory_order_relaxed);
        }
        if (!chunk.empty()) {
            last_sample = chunk.back();
        }
        if (auto* codec = BluetoothAudio_GetCodec()) {
            if (!tx_mode && !pa_on) {
                BluetoothAudio_SetPa(true);
                pa_on = true;
            }
            // Stream directly through codec (eliminates BluetoothAudio_WriteSpk's per-chunk vector alloc & duplicate SetPa).
            codec->OutputData(chunk);
            if (!logged_first_write) {
                logged_first_write = true;
                ESP_LOGI(kTag, "Audio %s first I2S frame (%u samples, %s)",
                         tx_mode ? "TX" : "Speaker", static_cast<unsigned>(chunk.size()),
                         tx_mode ? "BT A2DP, PA OFF" : "PA ON");
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
    flush_fade_zero(BluetoothAudio_GetCodec());
    BluetoothAudio_SetPa(false);
}

void EspHal::stop_audio_task_only() {
    audio_running_.store(false, std::memory_order_release);
    TaskHandle_t th = nullptr;
    {
        std::lock_guard<std::mutex> lk(audio_mu_);
        th = audio_task_.load(std::memory_order_acquire);
        if (th) xTaskNotifyGive(th);
    }
    if (th != nullptr) {
        if (audio_done_sem_) {
            (void)xSemaphoreTake(audio_done_sem_, pdMS_TO_TICKS(5000));
        }
        for (int i = 0; i < 100 && audio_task_.load(std::memory_order_acquire) != nullptr; ++i) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    audio_clear_queue();
}

bool EspHal::start_audio_task() {
    std::lock_guard<std::mutex> lk(audio_mu_);
    if (audio_task_.load(std::memory_order_acquire) != nullptr) return true;
    if (!audio_done_sem_) {
        audio_done_sem_ = xSemaphoreCreateBinary();
        if (!audio_done_sem_) return false;
    }
    (void)xSemaphoreTake(audio_done_sem_, 0);
    TaskHandle_t handle = nullptr;
    // Run audio DMA feeder above UI (lv_epdiy_tick=7) and haptics (12), cleanly below epd_refresh (23).
    BaseType_t ok = FirmwareCreateTask(audio_tx_task_entry, "avocado_audio", 6144,
                                       this, 18, &handle, 0, 0);
    if (ok != pdPASS) {
        audio_task_.store(nullptr, std::memory_order_release);
        return false;
    }
    audio_task_.store(handle, std::memory_order_release);
    return true;
}

bool EspHal::audio_open(int sample_rate, int channels) {
    stop_audio_task_only();
    {
        std::lock_guard<std::mutex> rlk(audio_resampler_mu_);
        audio_resample_pos_q16_ = 0;
        audio_resample_carry_.clear();
    }
    {
        std::lock_guard<std::mutex> lk(audio_mu_);
        if (pcm_ring_.size() != kMaxPcmFifoSamples) {
            pcm_ring_.assign(kMaxPcmFifoSamples, 0);
        }
        pcm_head_ = 0;
        pcm_tail_ = 0;
        pcm_count_ = 0;
    }
    audio_fade_in_rem_.store(96, std::memory_order_relaxed);
    audio_src_rate_ = sample_rate > 0 ? sample_rate : 16000;
    audio_src_ch_ = channels > 0 ? channels : 1;
    if (bt_mode_.load(std::memory_order_acquire) == BtAudioMode::Off) {
        set_bt_audio_mode(BtAudioMode::Speaker);
    }
    audio_paused_.store(true, std::memory_order_relaxed);
    audio_running_.store(true, std::memory_order_release);
    if (!start_audio_task()) {
        audio_running_.store(false, std::memory_order_release);
        return false;
    }
    return true;
}

void EspHal::audio_set_speed(int speed_x100) {
    const int clamped = std::clamp(speed_x100, 50, 300);
    if (audio_speed_x100_.exchange(clamped, std::memory_order_relaxed) != clamped) {
        std::lock_guard<std::mutex> rlk(audio_resampler_mu_);
        audio_resample_pos_q16_ = 0;
        audio_resample_carry_.clear();
    }
}

void EspHal::audio_queue_pcm(const int16_t* samples, size_t count) {
    if (!samples || count == 0 || !audio_running_.load(std::memory_order_relaxed)) return;
    // Single-pass mono downmix + Q15/Q16 fixed-point resampling outside audio_mu_ so audio_tx_loop never stalls.
    constexpr int kTaps = 16;
    constexpr int kHalfTaps = kTaps / 2;
    constexpr int kPhases = 64;
    const int ch = std::max(1, audio_src_ch_);
    const size_t frames = count / static_cast<size_t>(ch);
    if (frames == 0) return;
    const int speed_x100 = std::clamp(audio_speed_x100_.load(std::memory_order_relaxed), 50, 300);
    const int src_rate = audio_src_rate_ > 0 ? audio_src_rate_ : AUDIO_OUTPUT_SAMPLE_RATE;
    const uint32_t step_q16 = std::max<uint32_t>(
        16384u, static_cast<uint32_t>((static_cast<uint64_t>(src_rate) * static_cast<uint64_t>(speed_x100) << 16) /
                                      (static_cast<uint64_t>(AUDIO_OUTPUT_SAMPLE_RATE) * 100ULL)));

    auto append_ring = [&](const int16_t* src, size_t n) {
        std::lock_guard<std::mutex> lk(audio_mu_);
        const size_t cap = pcm_ring_.size();
        if (cap == 0) return;
        const size_t avail = (cap > pcm_count_) ? (cap - pcm_count_) : 0u;
        const size_t wr = std::min(n, avail);
        if (wr > 0) {
            const size_t first = std::min(wr, cap - pcm_tail_);
            std::copy_n(src, first, pcm_ring_.data() + pcm_tail_);
            if (wr > first) {
                std::copy_n(src + first, wr - first, pcm_ring_.data());
            }
            pcm_tail_ = (pcm_tail_ + wr) % cap;
            pcm_count_ += wr;
        }
        if (pcm_count_ >= AUDIO_CODEC_DMA_FRAME_NUM) {
            if (TaskHandle_t th = audio_task_.load(std::memory_order_acquire)) {
                xTaskNotifyGive(th);
            }
        }
    };

    if (src_rate == AUDIO_OUTPUT_SAMPLE_RATE && speed_x100 == 100) {
        {
            std::lock_guard<std::mutex> rlk(audio_resampler_mu_);
            audio_resample_carry_.clear();
            audio_resample_pos_q16_ = 0;
            if (ch == 1) {
                append_ring(samples, frames);
                return;
            }
            audio_out_scratch_.resize(frames);
            if (ch == 2) {
                for (size_t i = 0; i < frames; ++i) {
                    const size_t fi = i * 2u;
                    audio_out_scratch_[i] = static_cast<int16_t>(
                        (static_cast<int32_t>(samples[fi]) + static_cast<int32_t>(samples[fi + 1u])) >> 1);
                }
            } else {
                for (size_t i = 0; i < frames; ++i) {
                    const size_t fi = i * static_cast<size_t>(ch);
                    int32_t acc = 0;
                    for (int c = 0; c < ch; ++c) acc += samples[fi + static_cast<size_t>(c)];
                    audio_out_scratch_[i] = static_cast<int16_t>(acc / ch);
                }
            }
            append_ring(audio_out_scratch_.data(), frames);
            return;
        }
    }

    std::lock_guard<std::mutex> rlk(audio_resampler_mu_);
    const bool use_sinc = (step_q16 > 65543u);
    if (use_sinc && (audio_sinc_rate_ != src_rate || audio_sinc_speed_ != speed_x100)) {
        audio_sinc_q15_.resize(kPhases * kTaps);
        constexpr double kPi = 3.14159265358979323846;
        const double ratio = static_cast<double>(step_q16) / 65536.0;
        const double cutoff = std::min(1.0, 0.9 / ratio);
        for (int p = 0; p < kPhases; ++p) {
            const double frac = static_cast<double>(p) / static_cast<double>(kPhases);
            double tmp[kTaps]{};
            double sum = 0.0;
            for (int t = 0; t < kTaps; ++t) {
                const double x = static_cast<double>(t - (kHalfTaps - 1)) - frac;
                const double sinc = (std::abs(x) < 1e-6) ? cutoff : std::sin(kPi * cutoff * x) / (kPi * x);
                const double win = 0.5 + 0.5 * std::cos(kPi * x / static_cast<double>(kHalfTaps));
                tmp[t] = sinc * win;
                sum += tmp[t];
            }
            const double inv = (sum != 0.0) ? (32768.0 / sum) : 32768.0;
            int32_t qsum = 0;
            for (int t = 0; t < kTaps; ++t) {
                const int32_t qv = static_cast<int32_t>(std::lround(tmp[t] * inv));
                audio_sinc_q15_[static_cast<size_t>(p * kTaps + t)] =
                    static_cast<int16_t>(std::clamp<int32_t>(qv, -32768, 32767));
                qsum += audio_sinc_q15_[static_cast<size_t>(p * kTaps + t)];
            }
            // Adjust center tap so row sum == 32768 exactly (zero DC drift)
            const int mid = p * kTaps + (kHalfTaps - 1);
            audio_sinc_q15_[static_cast<size_t>(mid)] = static_cast<int16_t>(
                std::clamp<int32_t>(static_cast<int32_t>(audio_sinc_q15_[static_cast<size_t>(mid)]) + (32768 - qsum),
                                    -32768, 32767));
        }
        audio_sinc_rate_ = src_rate;
        audio_sinc_speed_ = speed_x100;
    }

    if (use_sinc && audio_resample_carry_.empty()) {
        audio_resample_carry_.assign(kHalfTaps, 0);
        audio_resample_pos_q16_ = static_cast<uint32_t>(kHalfTaps) << 16;
    }
    const size_t carry_n = audio_resample_carry_.size();
    audio_mono_scratch_.resize(carry_n + frames);
    if (carry_n > 0) {
        std::copy_n(audio_resample_carry_.data(), carry_n, audio_mono_scratch_.data());
    }
    if (ch == 1) {
        std::copy_n(samples, frames, audio_mono_scratch_.data() + carry_n);
    } else if (ch == 2) {
        for (size_t i = 0; i < frames; ++i) {
            const size_t fi = i * 2u;
            audio_mono_scratch_[carry_n + i] = static_cast<int16_t>(
                (static_cast<int32_t>(samples[fi]) + static_cast<int32_t>(samples[fi + 1u])) >> 1);
        }
    } else {
        for (size_t i = 0; i < frames; ++i) {
            const size_t fi = i * static_cast<size_t>(ch);
            int32_t acc = 0;
            for (int c = 0; c < ch; ++c) acc += samples[fi + static_cast<size_t>(c)];
            audio_mono_scratch_[carry_n + i] = static_cast<int16_t>(acc / ch);
        }
    }

    const size_t total = audio_mono_scratch_.size();
    uint32_t pos_q16 = audio_resample_pos_q16_;
    audio_out_scratch_.clear();
    audio_out_scratch_.reserve((static_cast<uint64_t>(total) << 16) / step_q16 + 4u);

    if (use_sinc) {
        while ((pos_q16 >> 16) + static_cast<uint32_t>(kHalfTaps) < total) {
            const size_t center = pos_q16 >> 16;
            const uint32_t phase = ((pos_q16 & 0xFFFFu) * static_cast<uint32_t>(kPhases)) >> 16;
            const int16_t* coeffs = &audio_sinc_q15_[static_cast<size_t>(phase * kTaps)];
            const int16_t* win_in = &audio_mono_scratch_[center - static_cast<size_t>(kHalfTaps - 1)];
            int32_t acc = 16384;
            for (int t = 0; t < kTaps; ++t) {
                acc += static_cast<int32_t>(win_in[t]) * static_cast<int32_t>(coeffs[t]);
            }
            acc >>= 15;
            audio_out_scratch_.push_back(static_cast<int16_t>(std::clamp<int32_t>(acc, -32768, 32767)));
            pos_q16 += step_q16;
        }
        const size_t c_idx = pos_q16 >> 16;
        const size_t keep_from = (c_idx > static_cast<size_t>(kHalfTaps - 1))
                                     ? (c_idx - static_cast<size_t>(kHalfTaps - 1))
                                     : 0u;
        audio_resample_carry_.assign(audio_mono_scratch_.begin() + static_cast<std::ptrdiff_t>(keep_from),
                                     audio_mono_scratch_.end());
        audio_resample_pos_q16_ = pos_q16 - (static_cast<uint32_t>(keep_from) << 16);
    } else {
        while ((pos_q16 >> 16) + 1u < total) {
            const size_t i0 = pos_q16 >> 16;
            const int32_t frac = static_cast<int32_t>(pos_q16 & 0xFFFFu);
            const int32_t s0 = audio_mono_scratch_[i0];
            const int32_t s1 = audio_mono_scratch_[i0 + 1u];
            const int32_t val = s0 + (((s1 - s0) * frac + 32768) >> 16);
            audio_out_scratch_.push_back(static_cast<int16_t>(std::clamp<int32_t>(val, -32768, 32767)));
            pos_q16 += step_q16;
        }
        const size_t keep_from = std::min(total, static_cast<size_t>(pos_q16 >> 16));
        audio_resample_carry_.assign(audio_mono_scratch_.begin() + static_cast<std::ptrdiff_t>(keep_from),
                                     audio_mono_scratch_.end());
        audio_resample_pos_q16_ = pos_q16 - (static_cast<uint32_t>(keep_from) << 16);
    }

    if (!audio_out_scratch_.empty()) {
        append_ring(audio_out_scratch_.data(), audio_out_scratch_.size());
    }
}

uint32_t EspHal::audio_queued_bytes() const {
    std::lock_guard<std::mutex> lk(audio_mu_);
    return static_cast<uint32_t>(pcm_count_ * sizeof(int16_t));
}

uint32_t EspHal::audio_queued_ms() const {
    std::lock_guard<std::mutex> lk(audio_mu_);
    return static_cast<uint32_t>((static_cast<uint64_t>(pcm_count_) * 1000u) /
                                 static_cast<uint64_t>(AUDIO_OUTPUT_SAMPLE_RATE));
}

uint32_t EspHal::audio_free_input_frames() const {
    std::lock_guard<std::mutex> lk(audio_mu_);
    const size_t cap = pcm_ring_.size();
    if (cap <= pcm_count_ + 32u) return 0;
    const size_t free_out = cap - pcm_count_ - 32u;
    const int speed_x100 = std::clamp(audio_speed_x100_.load(std::memory_order_relaxed), 50, 300);
    const double ratio = std::max(
        0.25, (static_cast<double>(audio_src_rate_) * static_cast<double>(speed_x100)) /
                  (static_cast<double>(AUDIO_OUTPUT_SAMPLE_RATE) * 100.0));
    return static_cast<uint32_t>(static_cast<double>(free_out) * ratio);
}

void EspHal::audio_clear_queue() {
    {
        std::lock_guard<std::mutex> rlk(audio_resampler_mu_);
        audio_resample_pos_q16_ = 0;
        audio_resample_carry_.clear();
    }
    std::lock_guard<std::mutex> lk(audio_mu_);
    pcm_head_ = 0;
    pcm_tail_ = 0;
    pcm_count_ = 0;
    audio_fade_in_rem_.store(96, std::memory_order_relaxed);
}

void EspHal::release_speaker_power_if_idle() {
    std::lock_guard<std::recursive_mutex> bmlk(bt_mode_mu_);
    if (bt_mode_.load(std::memory_order_acquire) == BtAudioMode::Speaker) {
        PowerPolicy::GetInstance().Release(PowerNeed::LocalPlayback);
        PowerPolicy::GetInstance().Release(PowerNeed::StandbyInhibit);
        bt_mode_.store(BtAudioMode::Off, std::memory_order_release);
    }
}

void EspHal::audio_pause(bool paused) {
    audio_paused_.store(paused, std::memory_order_relaxed);
    if (paused) {
        if (bt_audio_inited_) {
            std::lock_guard<std::mutex> lk(audio_mu_);
            if (TaskHandle_t th = audio_task_.load(std::memory_order_acquire)) {
                xTaskNotifyGive(th);
            }
        }
        release_speaker_power_if_idle();
        return;
    }
    if (audio_src_rate_ <= 0) return;
    audio_fade_in_rem_.store(96, std::memory_order_relaxed);
    if (bt_mode_.load(std::memory_order_acquire) == BtAudioMode::Off) {
        set_bt_audio_mode(BtAudioMode::Speaker);
    }
    if (!audio_running_.load(std::memory_order_acquire)) {
        audio_running_.store(true, std::memory_order_release);
    }
    if (start_audio_task()) {
        std::lock_guard<std::mutex> lk(audio_mu_);
        if (TaskHandle_t th = audio_task_.load(std::memory_order_acquire)) {
            xTaskNotifyGive(th);
        }
    }
}

void EspHal::release_codec_if_idle(bool ignore_audio_task) {
    std::lock_guard<std::mutex> clk(codec_hw_mu_);
    if (rec_active_.load(std::memory_order_acquire) || rec_task_.load(std::memory_order_acquire) != nullptr ||
        (!ignore_audio_task && audio_task_.load(std::memory_order_acquire) != nullptr)) {
        return;
    }
    if (auto* codec = BluetoothAudio_GetCodec()) {
        if (codec->HardwareReady()) {
            codec->ReleaseHardware();
        }
    }
}

void EspHal::audio_stop() {
    audio_src_rate_ = 0;
    stop_audio_task_only();
    if (bt_audio_inited_) {
        BluetoothAudio_SetPa(false);
        release_codec_if_idle();
    }
    // Keep BT chip mode alive (do NOT send AT+MODE=4!); only release idle power holds.
    release_speaker_power_if_idle();
}

void EspHal::set_audio_volume(uint8_t pct) {
    uint8_t clamped = std::min<uint8_t>(pct, 100);
    audio_volume_.store(clamped, std::memory_order_relaxed);
    if (bt_audio_inited_) {
        if (auto* codec = BluetoothAudio_GetCodec()) {
            std::lock_guard<std::mutex> clk(codec_hw_mu_);
            codec->SetOutputVolume(static_cast<int>(clamped));
        }
    }
}

uint8_t EspHal::audio_volume() const {
    return audio_volume_.load(std::memory_order_relaxed);
}

void EspHal::audio_rx_task_entry(void* arg) {
    auto* self = static_cast<EspHal*>(arg);
    self->audio_rx_loop();
    {
        std::lock_guard<std::mutex> lk(self->rec_mu_);
        self->rec_task_.store(nullptr, std::memory_order_release);
    }
    if (self->rec_done_sem_) xSemaphoreGive(self->rec_done_sem_);
    vTaskDelete(nullptr);
}

void EspHal::audio_rx_loop() {
    auto* codec = BluetoothAudio_GetCodec();
    const int in_ch = codec ? std::max(1, codec->input_channels()) : 2;
    constexpr size_t kFramesPerRead = 320;  // 20 ms @ 16 kHz
    std::vector<int16_t> raw(kFramesPerRead * static_cast<size_t>(in_ch));
    bool logged_first_rx = false;

    while (rec_running_.load(std::memory_order_acquire)) {
        if (!codec || !codec->HardwareReady()) {
            vTaskDelay(pdMS_TO_TICKS(15));
            codec = BluetoothAudio_GetCodec();
            continue;
        }
        if (!codec->InputData(raw)) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        int peak = 0;
        {
            std::lock_guard<std::mutex> lk(rec_mu_);
            const size_t cap = rec_ring_.size();
            if (cap > 0) {
                for (size_t f = 0; f < kFramesPerRead; ++f) {
                    int16_t s = raw[f * static_cast<size_t>(in_ch)];  // Ch 0 = mic (Ch 1 = AEC reference)
                    int a = std::abs(static_cast<int>(s));
                    if (a > peak) peak = a;
                    if (rec_count_ >= cap) {
                        rec_head_ = (rec_head_ + 1) % cap;
                        --rec_count_;
                    }
                    rec_ring_[rec_tail_] = s;
                    rec_tail_ = (rec_tail_ + 1) % cap;
                    ++rec_count_;
                }
            }
        }
        if (!logged_first_rx) {
            logged_first_rx = true;
            ESP_LOGI(kTag, "Mic capture first frame OK (in_ch=%d, peak=%d)", in_ch, peak);
        }
    }
}

bool EspHal::audio_rec_start(int sample_rate) {
    (void)sample_rate;
    audio_rec_stop();
    audio_stop();
    ensure_bt_audio_init();

    // Built-in mic DIN operates in Mode 1; suppress PA to prevent any speaker feedback!
    rec_was_tx_ = (bt_mode_.load(std::memory_order_acquire) == BtAudioMode::HeadphonesTx);
    if (rec_was_tx_) {
        set_bt_audio_mode(BtAudioMode::Speaker);
    }
    epd_board_adapter_audio_route_set(false);
    epd_board_adapter_pa_set_suppressed(true);
    BluetoothAudio_SetPa(false);

    PowerPolicy::GetInstance().Acquire(PowerNeed::LocalMic);
    PowerPolicy::GetInstance().Acquire(PowerNeed::StandbyInhibit);
    rec_local_mic_held_ = true;

    auto abort_rec_start = [&](decltype(BluetoothAudio_GetCodec()) codec) -> bool {
        if (codec) {
            std::lock_guard<std::mutex> clk(codec_hw_mu_);
            codec->EnableInput(false);
        }
        release_codec_if_idle();
        if (rec_was_tx_) {
            rec_was_tx_ = false;
            set_bt_audio_mode(BtAudioMode::HeadphonesTx);
        }
        epd_board_adapter_pa_set_suppressed(bt_mode_.load(std::memory_order_acquire) == BtAudioMode::HeadphonesTx);
        if (rec_local_mic_held_) {
            PowerPolicy::GetInstance().Release(PowerNeed::LocalMic);
            PowerPolicy::GetInstance().Release(PowerNeed::StandbyInhibit);
            rec_local_mic_held_ = false;
        }
        return false;
    };

    if (!BluetoothAudio_WaitModeReady(4000)) {
        if (BluetoothAudio_GetState() == BluetoothAudioState::Failed && recover_bt_chip_once()) {
            (void)BluetoothAudio_WaitModeReady(4000);
        }
    }
    if (!BluetoothAudio_EnsureStarted()) {
        ESP_LOGE(kTag, "Mic start failed: BluetoothAudio not ready (state=%d)",
                 static_cast<int>(BluetoothAudio_GetState()));
        return abort_rec_start(nullptr);
    }
    auto* codec = BluetoothAudio_GetCodec();
    if (!codec) {
        return abort_rec_start(nullptr);
    }
    {
        std::lock_guard<std::mutex> clk(codec_hw_mu_);
        codec->EnableInput(true);
    }
    {
        std::lock_guard<std::mutex> lk(rec_mu_);
        rec_ring_.assign(kMaxRecFifoSamples, 0);
        rec_head_ = 0;
        rec_tail_ = 0;
        rec_count_ = 0;
        if (!rec_done_sem_) {
            rec_done_sem_ = xSemaphoreCreateBinary();
            if (!rec_done_sem_) {
                rec_running_.store(false, std::memory_order_release);
                return abort_rec_start(codec);
            }
        }
        (void)xSemaphoreTake(rec_done_sem_, 0);
        rec_running_.store(true, std::memory_order_release);
        TaskHandle_t rhandle = nullptr;
        if (FirmwareCreateTask(audio_rx_task_entry, "avocado_mic", 6144, this, 5, &rhandle, 0, 0) != pdPASS) {
            rec_task_.store(nullptr, std::memory_order_release);
            rec_running_.store(false, std::memory_order_release);
            return abort_rec_start(codec);
        }
        rec_task_.store(rhandle, std::memory_order_release);
        rec_active_.store(true, std::memory_order_release);
    }
    ESP_LOGI(kTag, "Voice recorder mic capture started (16 kHz mono deinterleaved, PA suppressed)");
    return true;
}

size_t EspHal::audio_rec_read_pcm(int16_t* dst, size_t max_samples) {
    if (!rec_active_.load(std::memory_order_acquire) || !dst || max_samples == 0) return 0;
    std::lock_guard<std::mutex> lk(rec_mu_);
    const size_t n = std::min(rec_count_, max_samples);
    const size_t cap = rec_ring_.size();
    for (size_t i = 0; i < n; ++i) {
        dst[i] = rec_ring_[rec_head_];
        rec_head_ = (rec_head_ + 1) % cap;
    }
    rec_count_ -= n;
    return n;
}

void EspHal::audio_rec_stop() {
    if (!rec_active_.load(std::memory_order_acquire) && !rec_running_.load(std::memory_order_relaxed) && !rec_local_mic_held_ &&
        rec_task_.load(std::memory_order_acquire) == nullptr) {
        return;
    }
    rec_active_.store(false, std::memory_order_release);
    rec_running_.store(false, std::memory_order_release);
    if (rec_task_.load(std::memory_order_acquire) != nullptr) {
        if (rec_done_sem_) {
            (void)xSemaphoreTake(rec_done_sem_, pdMS_TO_TICKS(5000));
        }
        for (int i = 0; i < 100 && rec_task_.load(std::memory_order_acquire) != nullptr; ++i) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    if (auto* codec = BluetoothAudio_GetCodec()) {
        {
            std::lock_guard<std::mutex> clk(codec_hw_mu_);
            codec->EnableInput(false);
        }
        release_codec_if_idle();
    }
    if (!audio_running_.load(std::memory_order_relaxed)) {
        BluetoothAudio_SetPa(false);
    }
    if (rec_was_tx_) {
        rec_was_tx_ = false;
        set_bt_audio_mode(BtAudioMode::HeadphonesTx);
    }
    epd_board_adapter_pa_set_suppressed(bt_mode_.load(std::memory_order_acquire) == BtAudioMode::HeadphonesTx);
    if (rec_local_mic_held_) {
        PowerPolicy::GetInstance().Release(PowerNeed::LocalMic);
        PowerPolicy::GetInstance().Release(PowerNeed::StandbyInhibit);
        rec_local_mic_held_ = false;
    }
    ESP_LOGI(kTag, "Voice recorder mic capture stopped");
}


}  // namespace avocado
