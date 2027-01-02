#!/usr/bin/env python3
"""Dry-run verification that apply_overlay.py stages upstream/cloudzao cleanly without missing anchors."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path


def main() -> int:
    root = Path(__file__).resolve().parents[2]
    cloudzao = root / "upstream" / "cloudzao"
    if not cloudzao.exists():
        print("SKIP: upstream/cloudzao not present")
        return 0

    with tempfile.TemporaryDirectory(prefix="avocado_overlay_test_") as td:
        stage = Path(td) / "stage"
        env = dict(os.environ)
        env["AVOCADO_STAGE_DIR"] = str(stage)
        proc = subprocess.run(
            [sys.executable, str(root / "firmware" / "tools" / "apply_overlay.py")],
            cwd=str(root),
            env=env,
            capture_output=True,
            text=True,
        )
        if proc.returncode != 0:
            print(proc.stdout)
            print(proc.stderr, file=sys.stderr)
            raise AssertionError(f"apply_overlay.py failed with exit code {proc.returncode}")

        # 1. Verify VERSION lockstep between VERSION, staged version.txt, and OtaInfo::running_version
        ver = (root / "VERSION").read_text(encoding="utf-8").strip()
        assert (stage / "version.txt").read_text(encoding="utf-8").strip() == ver
        hal_h = (root / "avocado" / "hal" / "avocado_hal.h").read_text(encoding="utf-8")
        assert f'running_version = "{ver}"' in hal_h

        # 2. Verify heavy wipe LUTs removed, timer pacing active, and 12-band 85 Hz 1-pass spatial sweep active.
        sw_h = (stage / "main" / "boards" / "common" / "display" / "epdiy" / "output_common" / "spatial_wipe.h").read_text(encoding="utf-8")
        assert "band<12" in sw_h and "band_lut[15]" in sw_h and "for(int g=1;g<16;++g) band_lut[g*17]=0" in sw_h
        wf_c = (stage / "main" / "boards" / "common" / "display" / "epdiy" / "waveforms" / "my_waveform.c").read_text(encoding="utf-8")
        assert "my_waveform_wipe_reveal" not in wf_c and "my_waveform_wipe_gl" not in wf_c
        rlcd = (stage / "main" / "boards" / "common" / "display" / "epdiy" / "output_lcd" / "render_lcd.c").read_text(encoding="utf-8")
        assert "spatial_wipe.h" in rlcd and "epd_spatial_line" in rlcd and "vTaskDelay(0)" not in rlcd
        assert "pace_timer_cb" in rlcd and "xSemaphoreTake(s_pace_sem" in rlcd
        epd_hdr = (stage / "main" / "ui" / "common" / "drawing" / "adapter" / "epd_refresh.h").read_text(encoding="utf-8")
        assert "Fade," not in epd_hdr
        epd_ref = (stage / "main" / "ui" / "common" / "drawing" / "adapter" / "epdiy" / "epd_refresh.cc").read_text(encoding="utf-8")
        assert "EpdComposeFadeFrame" not in epd_ref and "FullRefreshBeforeFrame" not in epd_ref
        assert "effect_fb" not in epd_ref and "effect_source_fb" not in epd_ref
        assert "MODE_SPATIAL_WIPE_GL" in epd_ref and "EpdWipeOrient(" in epd_ref and "force_full_wf" in epd_ref
        assert "phases += 11;" in epd_ref and "Transition(" not in epd_ref
        assert "my_waveform_gray8()" not in epd_ref
        assert "bool wave = false" in epd_hdr
        assert "bool clean_clear = false" in epd_hdr
        assert "EpdRequestCleanClearNextCommit" in epd_hdr and "EpdRequestCleanClearNextCommit" in epd_ref
        assert "kCleanClear = 16" in epd_ref and "epd_clear_checked" in epd_ref

        # 3. Verify priority 7, immediate refr wake, input check, and dead startup/poweroff cleanup (Items 4, 6, 9, 11)
        lv_epd = (stage / "main" / "ui" / "common" / "drawing" / "adapter" / "epdiy" / "lv_adapter_epdiy.cc").read_text(encoding="utf-8")
        assert 'FirmwareCreateTask(DisplayTickTask, "lv_epdiy_tick", 32 * 1024, nullptr, 7' in lv_epd
        assert "AvocadoOnDisplayTick();" in lv_epd and "AvocadoFlushPendingHaptic();" in lv_epd and "drain_touch();" in lv_epd
        assert "s_wake_refr_timer" in lv_epd and "lv_timer_ready(rt)" in lv_epd
        assert "s_lv_next_wait_ms" in lv_epd and "lv_timer_handler();" in lv_epd
        assert "DisplayUiCreateStartup(" not in lv_epd
        assert "lv_indev_set_scroll_limit(indev, 28);" in lv_epd
        assert "lv_indev_set_gesture_min_distance(indev, 32);" in lv_epd
        assert lv_epd.index("AvocadoShouldPreserveSleepOnPowerOff()") < lv_epd.index("DisplayUiPreparePowerOff()")
        disp_cc = (stage / "main" / "ui" / "common" / "drawing" / "display.cc").read_text(encoding="utf-8")
        assert "LvAdapterEpdiy_WakeTick" in disp_cc
        inp_h = (stage / "main" / "boards" / "common" / "input" / "input.h").read_text(encoding="utf-8")
        inp_cc = (stage / "main" / "boards" / "common" / "input" / "input.cc").read_text(encoding="utf-8")
        assert "InputHasPendingEvents" in inp_h and "InputHasPendingEvents" in inp_cc

        # 4. Verify standby touch hibernate, power-saving polling, frontlight warmth preservation, & non-blocking BatteryGauge
        ti_c = (stage / "main" / "boards" / "common" / "input" / "touch" / "ft6336u" / "touch_input.c").read_text(encoding="utf-8")
        assert "s_hibernated" in ti_c and "FT_REG_PMODE" in ti_c
        assert "const bool wake_ui = (s_event_count > 0 || overflow);" in ti_c
        assert "need_rehib = (s_hibernated && s_hibernate_gen == gen);" in ti_c
        pwr_cc = (stage / "main" / "boards" / "common" / "power" / "topology" / "eink4_plus_power_hw.cc").read_text(encoding="utf-8")
        assert "avocado_s31_standby_sleep_once" in pwr_cc and "touch_input_set_hibernate" not in pwr_cc
        bg_cc = (stage / "main" / "boards" / "common" / "power" / "battery_gauge" / "battery_gauge.cc").read_text(encoding="utf-8")
        assert bg_cc.count("std::try_to_lock") == 2
        bt_cc = (stage / "main" / "boards" / "common" / "audio" / "bluetooth" / "bt_audio_codec.cc").read_text(encoding="utf-8")
        bt_h = (stage / "main" / "boards" / "common" / "audio" / "bluetooth" / "bt_audio_codec.h").read_text(encoding="utf-8")
        assert "kBtDmaDescNum = 8" in bt_cc and "55100" in bt_cc and "read_scratch_" in bt_h and "read_scratch_.resize(" in bt_cc
        aud_cc = (stage / "main" / "boards" / "common" / "audio" / "audio_codec.cc").read_text(encoding="utf-8")
        assert "if (output_volume_.load() == volume)" in aud_cc
        exp_cc = (stage / "main" / "boards" / "common" / "input" / "buttons" / "io_expander" / "expander_button_input.cc").read_text(encoding="utf-8")
        assert "needs_fast ? kWaitMs : UINT32_MAX" in exp_cc
        assert "epd_board_adapter_ioexp_irq_wake_from_isr" in exp_cc
        acc_cc = (stage / "main" / "boards" / "common" / "sensor" / "sc7a20h" / "accelerometer.cc").read_text(encoding="utf-8")
        assert "(notif > 0 && s_subscribe_irq) && accel.ReadAndClearAoi1()" in acc_cc
        assert "pdMS_TO_TICKS(rapid ? 80 : 900)" in acc_cc
        assert "sampled <= 1500000" in acc_cc
        epd_c = (stage / "main" / "boards" / "common" / "display" / "epdiy" / "panel" / "epd_board_adapter.c").read_text(encoding="utf-8")
        assert "epd_board_adapter_ioexp_irq_wake_from_isr" in epd_c
        assert "PMIC power-on failed after 3 retries; deferring draw" in epd_c
        assert "esp_restart();" not in epd_c
        fl_cc = (stage / "main" / "boards" / "common" / "display" / "frontlight.cc").read_text(encoding="utf-8")
        assert "warmth_ == 0 || warmth_ == 100" in fl_cc and "500000u) / 1000000u" in fl_cc
        ws_h = (stage / "components" / "esp-wifi-connect" / "include" / "wifi_station.h").read_text(encoding="utf-8")
        ws_cc = (stage / "components" / "esp-wifi-connect" / "wifi_station.cc").read_text(encoding="utf-8")
        assert "ConnectDirect(" in ws_h and "WifiStation::ConnectDirect(" in ws_cc
        assert "StopBackgroundScanTimer(" in ws_h and "WifiStation::StopBackgroundScanTimer(" in ws_cc
        assert "WIFI_EVENT_DISCONNECTED_BIT" in ws_cc and "compat_fallback" in ws_cc
        assert "WIFI_PROTOCOL_11AX" in ws_cc and "WIFI_PS_MIN_MODEM" in ws_cc
        assert "WPA3_SAE_PWE_BOTH" in ws_cc and "pmf_cfg.capable = true" in ws_cc
        sm_cc = (stage / "components" / "esp-wifi-connect" / "ssid_manager.cc").read_text(encoding="utf-8")
        assert "CloudZao-Test" not in sm_cc
        assert "if (!write_(text))" not in sm_cc
        bta_cc = (stage / "main" / "boards" / "common" / "audio" / "bluetooth" / "bluetooth_audio.cc").read_text(encoding="utf-8")
        assert "RecoverUnresponsiveChip" not in bta_cc

        # 5. Verify CMakelists & every source listed in avocado_sources.cmake exists in stage
        av_cmake = (stage / "main" / "avocado_sources.cmake").read_text(encoding="utf-8")
        for line in av_cmake.splitlines():
            s = line.strip().strip('"')
            if s.endswith((".cc", ".c")) and not s.startswith("#"):
                assert (stage / "main" / s).exists(), f"Missing staged source: {s}"

        # 6. Verify every undefined symbol in built-in plugin ELFs is exported in kPluginSyms
        import re
        import struct

        plug_cc = (root / "firmware" / "overlay" / "main" / "hal" / "esp_hal_plugin.cc").read_text(
            encoding="utf-8"
        )
        exported = set(re.findall(r"ESP_ELFSYM_EXPORT\(([^)]+)\)", plug_cc))
        for calc_elf in sorted((root / "plugins").glob("*/app.elf")):
            data = calc_elf.read_bytes()
            shoff = struct.unpack_from("<I", data, 32)[0]
            shentsize, shnum = struct.unpack_from("<HH", data, 46)
            dynsym = None
            for idx in range(shnum):
                off = shoff + idx * shentsize
                _sh_name, sh_type, _flags, _addr, sh_off, sh_size, sh_link = struct.unpack_from(
                    "<7I", data, off
                )
                if sh_type == 11:  # SHT_DYNSYM
                    dynsym = (sh_off, sh_size, sh_link)
                    break
            assert dynsym is not None, f"{calc_elf} missing SHT_DYNSYM"
            str_off, str_size = struct.unpack_from("<II", data, shoff + dynsym[2] * shentsize + 16)
            dynstr = data[str_off : str_off + str_size]
            for sym_off in range(dynsym[0], dynsym[0] + dynsym[1], 16):
                st_name, _val, _sz, _info, _oth, st_shndx = struct.unpack_from("<IIIBBH", data, sym_off)
                if st_name and st_shndx == 0:  # SHN_UNDEF
                    end = dynstr.index(0, st_name)
                    sym = dynstr[st_name:end].decode("ascii")
                    assert sym in exported, f"Plugin {calc_elf.parent.name} symbol '{sym}' missing from kPluginSyms"

        # 6b. Verify every plugin manifest.json matches plugins/plugins.json (version, sha256, icon)
        import json

        cat = json.loads((root / "plugins" / "plugins.json").read_text(encoding="utf-8"))
        by_id = {p["id"]: p for p in cat.get("plugins", [])}
        for mf_path in sorted((root / "plugins").glob("*/manifest.json")):
            mf = json.loads(mf_path.read_text(encoding="utf-8"))
            pid = mf["id"]
            assert pid in by_id, f"Plugin '{pid}' missing from plugins/plugins.json"
            for k in ("version", "sha256", "icon"):
                assert mf.get(k) == by_id[pid].get(k), (
                    f"Plugin '{pid}' {k} mismatch: manifest={mf.get(k)!r} vs catalog={by_id[pid].get(k)!r}"
                )

        # 7. Verify PSRAM PMP protection allows executing PSRAM ELFs when ELF_LOADER_LOAD_PSRAM=y
        sdk_av = (root / "firmware" / "sdkconfig.avocado").read_text(encoding="utf-8")
        if "CONFIG_ELF_LOADER_LOAD_PSRAM=y" in sdk_av:
            assert "CONFIG_SPIRAM_PRE_CONFIGURE_MEMORY_PROTECTION=n" in sdk_av, (
                "CONFIG_SPIRAM_PRE_CONFIGURE_MEMORY_PROTECTION=n required so ESP32-S31 PMP allows PSRAM X"
            )

        # 8. Verify ESP audio pause/stop/resume/recorder deadlock & lock invariants
        hal_audio = (stage / "main" / "hal" / "esp_hal_audio.cc").read_text(encoding="utf-8")
        stop_fn = hal_audio.split("void EspHal::stop_audio_task_only()")[1].split("bool EspHal::start_audio_task()")[0]
        assert "xTaskNotifyGive(th);" in stop_fn, "stop_audio_task_only must wake paused audio_tx_loop"
        assert "while (audio_task_" not in stop_fn, "stop_audio_task_only must not spin unboundedly"
        pause_fn = hal_audio.split("void EspHal::audio_pause(bool paused)")[1].split("void EspHal::release_codec_if_idle(")[0]
        assert "audio_src_rate_ <= 0" in pause_fn and "start_audio_task()" in pause_fn
        assert "release_speaker_power_if_idle()" in pause_fn
        rel_spk_fn = hal_audio.split("void EspHal::release_speaker_power_if_idle()")[1].split("void EspHal::audio_pause(")[0]
        assert "bt_mode_mu_" in rel_spk_fn and "PowerNeed::LocalPlayback" in rel_spk_fn
        stop_pub = hal_audio.split("void EspHal::audio_stop()")[1].split("void EspHal::set_audio_volume")[0]
        assert "release_speaker_power_if_idle()" in stop_pub and "audio_src_rate_ = 0;" in stop_pub
        rec_start_fn = hal_audio.split("bool EspHal::audio_rec_start(")[1].split("size_t EspHal::audio_rec_read_pcm")[0]
        assert "audio_stop();" in rec_start_fn and "stop_audio_task_only();" not in rec_start_fn

        # 9. Verify single-open JPEG SOF pre-parse and strict CSRF cookie mutation check
        cov_cc = (root / "avocado" / "engine" / "epub" / "cover_cache.cc").read_text(encoding="utf-8")
        assert "probe_jpeg_dims_mem(" in cov_cc
        wd_cc = (root / "avocado" / "engine" / "transfer" / "web_drop_server.cc").read_text(encoding="utf-8")
        assert "if (!referer.empty()) return extract_authority(referer) == host;\n    return false;" in wd_cc

        # 10. Verify atomic g_app publish, BT Headphones->Off reset, Wi-Fi wakeup, OTA semver & landscape BMP fixes
        app_main = (stage / "main" / "app_main.cc").read_text(encoding="utf-8")
        assert "std::atomic<avocado::AvocadoApp*> g_app" in app_main
        assert "g_app.store(app, std::memory_order_release);" in app_main
        hal_sys = (stage / "main" / "hal" / "esp_hal_system.cc").read_text(encoding="utf-8")
        assert "if (spawned != pdPASS)" in hal_sys
        assert "(void)WifiRadio::GetInstance().ResumeFromSleep();" in hal_sys
        hal_radio = (stage / "main" / "hal" / "esp_hal_radio.cc").read_text(encoding="utf-8")
        assert 'send_bt_uart_at("AT+DISCON\\r\\n")' in hal_radio
        assert "BluetoothAudio_OnPowerOff();\n                BluetoothAudio_OnPowerRestored();" not in hal_radio
        assert "bt_reset_attempted_.exchange(true" in hal_radio
        assert "stop_wifi_sta_locked();" in hal_radio and "BlePageTurnerPoll();" in hal_radio
        hal_ota = (stage / "main" / "hal" / "esp_hal_http_ota.cc").read_text(encoding="utf-8")
        assert "char ver_buf[33]{};" in hal_ota
        hal_disp = (stage / "main" / "hal" / "esp_hal_display.cc").read_text(encoding="utf-8")
        assert "DisplayUiLogW()" in hal_disp and "DisplayUiLogH()" in hal_disp

        # 11. Verify all 27 safe low-level & firmware performance optimizations
        assert "60000 - (esp_timer_get_time()" not in epd_ref, "60 ms screen-change stall must be stripped"
        assert "std::swap(hl->front_fb, pending_fb);" in epd_ref, "zero-copy front_fb swap required"
        assert "heap_caps_aligned_alloc(64, fb_bytes" in epd_ref, "64B AXI-GDMA alignment required"
        assert "EpdWaitUiRenderSlot" in epd_ref and "EpdWaitUiRenderSlot" in lv_epd
        assert "s_done_waiters" in epd_ref and "vTaskDelay(pdMS_TO_TICKS(10))" not in epd_ref.split("bool EpdWait(")[1].split("return last_error")[0]
        assert "taskYIELD();\n            continue;" not in lv_epd
        assert "EpdVisibleContentNeedsGray(s_disp) ? LV_COLOR_FORMAT_L8 : LV_COLOR_FORMAT_I1" in lv_epd
        assert "kEpdL8GrayLut[row1[sx]]" in lv_epd
        epd_prep = (stage / "main" / "ui" / "common" / "drawing" / "rendering" / "epd_prepare.h").read_text(encoding="utf-8")
        assert "kEpdL8GrayLut" in epd_prep and "0x0F0F0F0Fu" in epd_prep
        lcd_drv = (stage / "main" / "boards" / "common" / "display" / "epdiy" / "output_lcd" / "lcd_driver.c").read_text(encoding="utf-8")
        assert '__attribute__((optimize("O3"))) static IRAM_ATTR bool fill_bounce_buffer' in lcd_drv
        assert "clear_dirtyness" in rlcd and "temp_line_buf" in rlcd
        epd_rnd = (stage / "main" / "boards" / "common" / "display" / "epdiy" / "render.c").read_text(encoding="utf-8")
        assert "render_context.clear_dirtyness" in epd_rnd
        assert "#define TOUCH_FEED_MS 20" in ti_c and "uint8_t buf[5] = {0};" in ti_c and "const bool sample_ok = feed_one_sample();" in ti_c
        sd_mgr = (stage / "main" / "boards" / "common" / "storage" / "SdCardManager.cc").read_text(encoding="utf-8")
        assert "bytes = 16384;" in sd_mgr and "SDMMC_FREQ_HIGHSPEED" in sd_mgr
        si2c = (stage / "main" / "boards" / "common" / "bus" / "i2c" / "shared_i2c_bus.c").read_text(encoding="utf-8")
        assert "device_initial_hz" in si2c and "shared_i2c_note_err_locked" in si2c and "return 400000;" in si2c
        cx_cc = (stage / "main" / "boards" / "common" / "power" / "cx25601n" / "cx25601n.cc").read_text(encoding="utf-8")
        assert "s_en_term_cached" in cx_cc and "fast_poll ? 2000 : 15000" in cx_cc and "vbat_peek" not in cx_cc
        assert "s_pa_asserted" in bt_cc and "960 * 2 * sizeof(int32_t)" in bt_cc
        assert "CONFIG_FATFS_USE_FASTSEEK=y" in sdk_av and "CONFIG_FATFS_VFS_FSTAT_BLKSIZE=4096" in sdk_av
        assert "CONFIG_LWIP_TCP_SND_BUF_DEFAULT=16384" in sdk_av
        assert "set_cpu_work_boost" in hal_sys and "NotifyCpuActivity()" in hal_sys
        assert "PowerCpuWorkHold cpu_work" in hal_ota and "16384" in (stage / "main" / "hal" / "esp_hal_internal.h").read_text(encoding="utf-8")
        assert "std::copy_n(src, first" in hal_audio

        # Verify Stage 1 & Stage 2 audit fixes landed cleanly
        assert "_IONBF" in hal_ota and "std::fflush(fp)" in hal_ota and "WaitPanelIdle(1500)" in hal_ota
        assert "audio_resampler_mu_" in hal_audio and "audio_sinc_q15_" in hal_audio
        assert "s_diff_cache_valid = false;" in (stage / "main" / "boards" / "common" / "display" / "epdiy" / "highlevel.c").read_text(encoding="utf-8")
        assert "LV_INDEV_MODE_EVENT" in lv_epd and "EpdMarkRenderDirtyRows" in lv_epd
        assert "portMAX_DELAY" in ti_c and "touch_wake_task" in ti_c
        assert "s_vreg_suspend_req" in cx_cc
        assert "Finish();" in (stage / "main" / "boards" / "common" / "storage" / "sd_access.cc").read_text(encoding="utf-8")
        assert "0x02" in (stage / "main" / "boards" / "common" / "sensor" / "sc7a20h" / "sc7a20h.cc").read_text(encoding="utf-8")
        assert "if constexpr (border <= 0)" in (stage / "main" / "ui" / "common" / "drawing" / "adapter" / "epdiy" / "epd_refresh.cc").read_text(encoding="utf-8")
        assert "2400" in (stage / "main" / "boards" / "metalio-e-ink4-plus" / "config.h").read_text(encoding="utf-8")
        hb_cm = (stage / "components" / "harfbuzz" / "CMakeLists.txt").read_text(encoding="utf-8")
        assert "HB_NO_AAT" in hb_cm and "HB_NO_CFF" in hb_cm
        avo_cm = (stage / "main" / "avocado_sources.cmake").read_text(encoding="utf-8")
        assert "avocado/core/avocado_util.cc" in avo_cm
        assert "epub_xhtml.cc" not in avo_cm.split("set_source_files_properties")[2]

    print("PASS: test_apply_overlay")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
