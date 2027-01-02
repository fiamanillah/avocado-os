#!/usr/bin/env python3
"""Stage pinned CloudZao v2.0.93 + Monoleaf base + Avocado OS portable code, HarfBuzz & EspHal into build-fw/stage/."""
import gzip
import hashlib
import json
import os
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
UP_CLOUDZAO = ROOT / "upstream" / "cloudzao"
UP_MONOLEAF = ROOT / "upstream" / "monoleaf" / "overlay"
UP_HARFBUZZ = ROOT / "upstream" / "harfbuzz"
AVOCADO_SRC = ROOT / "avocado"
FW_OVERLAY = ROOT / "firmware" / "overlay"
STAGE_DIR = Path(os.environ["AVOCADO_STAGE_DIR"]) if os.environ.get("AVOCADO_STAGE_DIR") else (ROOT / "build-fw" / "stage")


def copy_tree(src: Path, dst: Path) -> None:
    if not src.exists():
        return
    for item in src.rglob("*"):
        rel = item.relative_to(src)
        if ".git" in rel.parts or "__pycache__" in rel.parts:
            continue
        target = dst / rel
        if item.is_dir():
            target.mkdir(parents=True, exist_ok=True)
        else:
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(item, target)


def patch_main_cmake(stage_dir: Path) -> None:
    cmake = stage_dir / "main" / "CMakeLists.txt"
    if not cmake.exists():
        return
    txt = cmake.read_text(encoding="utf-8")
    if "avocado_sources.cmake" in txt:
        return

    # Add harfbuzz & libpng to REQUIRES/PRIV_REQUIRES so ESP-IDF component dependency graph resolves them
    if "PRIV_REQUIRES" in txt and "harfbuzz" not in txt:
        txt = txt.replace("PRIV_REQUIRES", "PRIV_REQUIRES harfbuzz espressif__libpng", 1)

    # Strip Camera, Cellular/NT26, Opus, ELF loader, and all legacy CloudZao/Monoleaf UI & AI modules.
    # Frees ~1.5+ MiB flash in ota_0 and guarantees zero non-Avocado UI or unused hardware drivers link in.
    for dead_line in [
        # Board-level Camera & Cellular drivers
        '    "boards/common/board/dual_network_board.cc"\n',
        '    "boards/common/board/nt26_board.cc"\n',
        '    "boards/common/board/uart_eth_modem.cc"\n',
        '    "boards/common/audio/bluetooth/bt_chip_ota.cc"\n',
        '    "boards/common/monitor/system_monitor.cc"\n',
        '    list(APPEND BOARD_SRCS ui/common/drawing/font/epd_font24/epd_font24.c)\n',
        '        boards/common/camera/dvp/dvp_camera.cc\n',
        '        boards/common/camera/dvp/dvp_camera_adapter.cc\n',
        '        boards/common/camera/dvp/capture_adapter.cc\n',
        '        esp_driver_cam\n',
        # Unused feature services, dead widgets, & IME
        '    "${CMAKE_CURRENT_SOURCE_DIR}/business/cloud/*.cc"\n',
        '    "${CMAKE_CURRENT_SOURCE_DIR}/business/network/*.cc"\n',
        '    "${CMAKE_CURRENT_SOURCE_DIR}/business/ime/*.cc"\n',
        '    "${CMAKE_CURRENT_SOURCE_DIR}/business/transfer/*.cc"\n',
        '    "${CMAKE_CURRENT_SOURCE_DIR}/business/audiobook/*.cc"\n',
        '    "${CMAKE_CURRENT_SOURCE_DIR}/business/checklist/*.cc"\n',
        '    "${CMAKE_CURRENT_SOURCE_DIR}/business/weather/*.cc"\n',
        '    "${CMAKE_CURRENT_SOURCE_DIR}/ui/common/widgets/ime/*/*.cc"\n',
        # Unused CloudZao clock font & factory audio binary
        '        "ui/common/drawing/font/font_misans_regular_160_2.c"\n',
        '        "${PROJECT_DIR}/main/assets/factory-test/factory_test_audio.ogg"\n',
        # Legacy CloudZao app, OTA, AI conversation, Opus audio pipeline, MCP, diagnostics
        '        "business/conversation/assistant_chat_store.cc"\n',
        '        "sysmgmt/application.cc"\n',
        '        "sysmgmt/update/firmware_update.cc"\n',
        '        "sysmgmt/update/bt_chip_update.cc"\n',
        '        "business/conversation/chat_activation.cc"\n',
        '        "business/conversation/conversation_controller.cc"\n',
        '        "business/conversation/conversation_settings.cc"\n',
        '        "business/conversation/conversation_photo.cc"\n',
        '        "business/conversation/conversation_protocol.cc"\n',
        '        "business/conversation/conversation_question.cc"\n',
        '        "business/conversation/conversation_text.cc"\n',
        '        "business/conversation/activation_polling.cc"\n',
        '        "sysmgmt/audio/audio_runtime.cc"\n',
        '        "business/diagnostics/log_upload.cc"\n',
        '        "business/diagnostics/aging_test.cc"\n',
        '        "business/diagnostics/cell_diagnostic.cc"\n',
        '        "business/diagnostics/camera_diagnostic.cc"\n',
        '        "business/mcp_tool/mcp_tools.cc"\n',
        '        "business/yunxin_binding/yunxin_binding.cc"\n',
        '        "infra/network/device_config_client.cc"\n',
        '        "infra/ota/firmware_image.cc"\n',
        '        "infra/ota/firmware_ignore.cc"\n',
        '        "infra/protocols/mcp/mcp_server.cc"\n',
        '        "business/conversation/vision/camera_vision.cc"\n',
        '        "infra/audio/audio_service.cc"\n',
        '        "infra/audio/audio_service_capture.cc"\n',
        '        "infra/audio/processors/pcm_audio_processor.cc"\n',
        # Legacy CloudZao/Monoleaf UI & Cellular apps
        '        "ui/apps/checklist/checklist_screen.cc"\n',
        '        "ui/apps/files/files_screen.cc"\n',
        '        ${PROTOCOL_SRCS}\n',
        '        ${A2UI_SRCS}\n',
        '        ${ASSISTANT_SCREEN_SRCS}\n',
        '        ${BOOK_SCREEN_SRCS}\n',
        '        ${CLOUD_SCREEN_SRCS}\n',
        '        ${WALLPAPER_SCREEN_SRCS}\n',
        '        ${CELLULAR_APP_SRCS}\n',
        '        ${READER_SRCS}\n',
        '        ${OTA_UI_SRCS}\n',
        '        ${HOME_SCREEN_SRCS}\n',
        '        ${APP_STORE_SRCS}\n',
        '        ${WORKBUDDY_SRCS}\n',
        '        ${SETTINGS_SCREEN_SRCS}\n',
        '        ${BLUETOOTH_SCREEN_SRCS}\n',
        '        ${NETWORK_SCREEN_SRCS}\n',
    ]:
        txt = txt.replace(dead_line, '')

    # Drop unused private components (Opus codecs) and dead CloudZao HTTP downloader.
    # Keep esp-ml307 in PRIV_REQUIRES purely for board.h's NetworkInterface/http.h headers;
    # wifi_board.cc stubs GetNetwork() -> nullptr so LTO dead-strips all libesp-ml307.a code.
    txt = txt.replace('        "infra/network/http/http_download_file.cc"\n', "")
    for dead_dep in [" 78__esp-opus-encoder", " 78__esp-opus"]:
        txt = txt.replace(dead_dep, "")

    # Allow CONFIG_COMPILER_CXX_EXCEPTIONS=n (saves ~203 KB .eh_frame / unwind tables in flash)
    for exc_block in [
        'if(NOT CONFIG_COMPILER_CXX_EXCEPTIONS)\n'
        '    message(FATAL_ERROR "Enable CONFIG_COMPILER_CXX_EXCEPTIONS in the selected sdkconfig; application recovery requires SDK exception support.")\n'
        'endif()\n',
        'if(CONFIG_COMPILER_CXX_EXCEPTIONS_EMG_POOL_SIZE LESS 2048)\n'
        '    message(FATAL_ERROR "Set CONFIG_COMPILER_CXX_EXCEPTIONS_EMG_POOL_SIZE to at least 2048 for allocation-failure recovery.")\n'
        'endif()\n',
    ]:
        txt = txt.replace(exc_block, "")

    hook = (
        '\n# --- Avocado OS portable sources & EspHal ---\n'
        'include("${CMAKE_CURRENT_LIST_DIR}/avocado_sources.cmake")\n'
        'target_sources(${COMPONENT_LIB} PRIVATE ${AVOCADO_SRCS})\n'
        'target_include_directories(${COMPONENT_LIB} PRIVATE ${AVOCADO_INCLUDE_DIRS})\n'
        'target_compile_definitions(${COMPONENT_LIB} PRIVATE AVOCADO_TARGET_ESP32S31=1)\n'
    )
    anchor = "target_compile_definitions(${COMPONENT_LIB} PRIVATE"
    idx = txt.find(anchor)
    if idx != -1:
        txt = txt[:idx] + hook + "\n" + txt[idx:]
    else:
        txt += hook
    cmake.write_text(txt, encoding="utf-8")


def patch_idf61_compat(stage_dir: Path) -> None:
    """Adapt ESP-IDF v6.1.1 HAL API updates in staged CloudZao drivers."""
    uhci = stage_dir / "components" / "78__uart-uhci" / "src" / "uart_uhci.cc"
    if uhci.exists():
        txt = uhci.read_text(encoding="utf-8")
        old = "gdma_get_alignment_constraints(rx_dma_chan_, &rx_int_mem_align_, &rx_ext_mem_align_);"
        new = (
            "gdma_channel_alignment_info_t rx_align_info = {};\n"
            "    gdma_get_channel_alignment_constraints(rx_dma_chan_, &rx_align_info);\n"
            "    rx_int_mem_align_ = rx_align_info.int_mem_alignment;\n"
            "    rx_ext_mem_align_ = rx_align_info.ext_enc_mem_alignment;"
        )
        if old in txt:
            uhci.write_text(txt.replace(old, new), encoding="utf-8")

    lcd = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "output_lcd" / "lcd_driver.c"
    if lcd.exists():
        txt = lcd.read_text(encoding="utf-8")
        txt = txt.replace(
            "lcd_ll_select_clk_src(lcd.hal.dev, LCD_CLK_SRC_DEFAULT);",
            "lcd_ll_select_clk_src(0, LCD_CLK_SRC_DEFAULT);",
            1,
        )
        txt = txt.replace(
            "lcd_ll_set_group_clock_coeff(\n            lcd.hal.dev,",
            "lcd_ll_set_group_clock_coeff(\n            0,",
            1,
        )
        txt = txt.replace(
            "static IRAM_ATTR bool fill_bounce_buffer(uint8_t* buffer) {",
            '__attribute__((optimize("O3"))) static IRAM_ATTR bool fill_bounce_buffer(uint8_t* buffer) {',
            1,
        )
        txt = txt.replace(
            "        esp_cache_msync(buffer, lcd.bb_size, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);",
            "        const uint32_t msync_flags = ESP_CACHE_MSYNC_FLAG_DIR_C2M |\n"
            "            ((((uintptr_t)buffer | (uintptr_t)lcd.bb_size) & 63u) ? ESP_CACHE_MSYNC_FLAG_UNALIGNED : 0u);\n"
            "        esp_cache_msync(buffer, lcd.bb_size, msync_flags);",
            1,
        )
        txt = txt.replace(
            "                lcd.bounce_buffer[i], lcd.bb_size,\n                ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED",
            "                lcd.bounce_buffer[i], lcd.bb_size,\n"
            "                ESP_CACHE_MSYNC_FLAG_DIR_C2M |\n"
            "                ((((uintptr_t)lcd.bounce_buffer[i] | (uintptr_t)lcd.bb_size) & 63u) ? ESP_CACHE_MSYNC_FLAG_UNALIGNED : 0u)",
            1,
        )
        lcd.write_text(txt, encoding="utf-8")

    # Uncap Light Mode active CPU (320 MHz burst on touch/render, auto-drops to 53 MHz idle for battery life)
    board_cfg = stage_dir / "main" / "boards" / "metalio-e-ink4-plus" / "config.h"
    if board_cfg.exists():
        txt = board_cfg.read_text(encoding="utf-8")
        txt = txt.replace(
            "#define BOARD_CPU_SAVING_MHZ {320, 160, 53}",
            "#define BOARD_CPU_SAVING_MHZ {320, 320, 53}",
            1,
        )
        board_cfg.write_text(txt, encoding="utf-8")

    # Upgrade spatial_wipe.h to 12 bands (~57px strips at 85 Hz) and zero ALL unchanged pixels (g*17).
    spatial_wipe_h = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "output_common" / "spatial_wipe.h"
    if spatial_wipe_h.exists():
        sw_txt = spatial_wipe_h.read_text(encoding="utf-8")
        sw_txt = sw_txt.replace("    for(int band=0;band<10;++band) {", "    for(int band=0;band<12;++band) {")
        sw_txt = sw_txt.replace(
            "        band_lut[255]=0;\n",
            "        const uint8_t blk_act=band_lut[15];\n"
            "        memset(band_lut,blk_act==1 ? 1 : 0,16);\n"
            "        for(int g=1;g<16;++g) band_lut[g*17]=0;\n",
            1,
        )
        sw_txt = sw_txt.replace(
            "    for(int i=0;i<size;++i) bands[i]=(reverse ? size-1-i : i)*10/size;",
            "    for(int i=0;i<size;++i) bands[i]=(reverse ? size-1-i : i)*12/size;",
            1,
        )
        spatial_wipe_h.write_text(sw_txt, encoding="utf-8")

    my_wf_h = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "waveforms" / "my_waveform.h"
    if my_wf_h.exists():
        wfh_txt = my_wf_h.read_text(encoding="utf-8")
        for old_decl in [
            "/** @brief 获取黑白切页的条带擦白与重绘波形 */\nconst EpdWaveform* my_waveform_wipe_reveal(void);\n\n",
            "/** @brief 获取黑白切页使用的短条带擦白与重绘波形 */\nconst EpdWaveform* my_waveform_wipe_reveal_short(void);\n\n",
            "/**\n * @brief 获取指定刷新档位的 DU 擦白与 GL 灰阶重绘波形\n * @note 空间条带延迟由渲染器添加，不占用灰阶索引\n */\nconst EpdWaveform* my_waveform_wipe_gl(int profile);\n\n",
        ]:
            wfh_txt = wfh_txt.replace(old_decl, "")
        my_wf_h.write_text(wfh_txt, encoding="utf-8")

    my_wf_c = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "waveforms" / "my_waveform.c"
    if my_wf_c.exists():
        wf_txt = my_wf_c.read_text(encoding="utf-8")
        wipe_start = wf_txt.find("// Binary page navigation: each band starts one phase later.")
        wipe_end = wf_txt.find("static void short_du_build(void) {")
        if wipe_start != -1 and wipe_end > wipe_start:
            wf_txt = wf_txt[:wipe_start] + wf_txt[wipe_end:]
        elif "my_waveform_wipe_reveal" in wf_txt:
            raise RuntimeError("apply_overlay: missing my_waveform.c wipe block anchor")
        wf_txt = wf_txt.replace("static void wipe_build(void);\n", "")
        wf_txt = wf_txt.replace("    wipe_build();\n", "")
        my_wf_c.write_text(wf_txt, encoding="utf-8")

    def replace_req(src: str, old: str, new: str, label: str) -> str:
        if old in src:
            return src.replace(old, new, 1)
        if new != "" and new in src:
            return src
        raise RuntimeError(f"apply_overlay: missing {label} anchor")

    # Replace 320 MHz vTaskDelay(0) phase-pacing busy-loop with timer+semaphore block (keep spatial LUT hooks intact).
    rlcd = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "output_lcd" / "render_lcd.c"
    if rlcd.exists():
        rlcd_txt = rlcd.read_text(encoding="utf-8")
        rlcd_txt = replace_req(
            rlcd_txt,
            "#include <freertos/task.h>\n",
            "#include <freertos/task.h>\n#include <freertos/semphr.h>\n",
            "render_lcd.c semphr include",
        )
        rlcd_txt = replace_req(
            rlcd_txt,
            "static void pace_phase(int64_t deadline_us) {\n"
            "    for (;;) {\n"
            "        if (esp_timer_get_time() >= deadline_us) {\n"
            "            break;\n"
            "        }\n"
            "        vTaskDelay(0);\n"
            "    }\n"
            "}",
            "static StaticSemaphore_t s_pace_sem_buf;\n"
            "static SemaphoreHandle_t s_pace_sem = NULL;\n"
            "static esp_timer_handle_t s_pace_timer = NULL;\n\n"
            "static void pace_timer_cb(void* arg) {\n"
            "    (void)arg;\n"
            "    if (s_pace_sem != NULL) {\n"
            "        xSemaphoreGive(s_pace_sem);\n"
            "    }\n"
            "}\n\n"
            "static void pace_phase(int64_t deadline_us) {\n"
            "    int64_t rem = deadline_us - esp_timer_get_time();\n"
            "    if (rem <= 0) {\n"
            "        return;\n"
            "    }\n"
            "    if (rem > 400) {\n"
            "        if (s_pace_sem == NULL) {\n"
            "            s_pace_sem = xSemaphoreCreateBinaryStatic(&s_pace_sem_buf);\n"
            "        }\n"
            "        if (s_pace_timer == NULL && s_pace_sem != NULL) {\n"
            "            const esp_timer_create_args_t args = {\n"
            "                .callback = pace_timer_cb,\n"
            "                .arg = NULL,\n"
            "                .dispatch_method = ESP_TIMER_TASK,\n"
            "                .name = \"epd_pace\",\n"
            "                .skip_unhandled_events = true,\n"
            "            };\n"
            "            (void)esp_timer_create(&args, &s_pace_timer);\n"
            "        }\n"
            "        if (s_pace_timer != NULL && s_pace_sem != NULL) {\n"
            "            (void)xSemaphoreTake(s_pace_sem, 0);\n"
            "            if (esp_timer_start_once(s_pace_timer, (uint64_t)(rem - 300)) == ESP_OK) {\n"
            "                (void)xSemaphoreTake(s_pace_sem, pdMS_TO_TICKS((uint32_t)((rem - 300) / 1000) + 20));\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "    while (esp_timer_get_time() < deadline_us) {\n"
            "    }\n"
            "}",
            "render_lcd.c pace_phase",
        )
        # Pre-allocate clear scratch buffers on RenderContext_t instead of 58 malloc/free calls per full clear.
        rlcd_txt = replace_req(
            rlcd_txt,
            "    // Compute a line mask based on the drawn area\n"
            "    uint8_t* dirtyness = malloc(ctx->display_width / 2);\n"
            "    assert(dirtyness != NULL);\n\n"
            "    memset(dirtyness, 0, ctx->display_width / 2);\n\n"
            "    for (int i = 0; i < ctx->display_width; i++) {\n"
            "        if ((i >= ctx->area.x) && (i < ctx->area.x + ctx->area.width)) {\n"
            "            dirtyness[i / 2] |= i % 2 ? 0xF0 : 0x0F;\n"
            "        }\n"
            "    }\n"
            "    epd_populate_line_mask(ctx->line_mask, dirtyness, ctx->display_width / 4);\n\n"
            "    // mask the line pattern with the populated mask\n"
            "    memset(ctx->static_line_buffer, fill_byte, ctx->display_width / 4);\n"
            "    epd_apply_line_mask(ctx->static_line_buffer, ctx->line_mask, ctx->display_width / 4);\n\n"
            "    free(dirtyness);",
            "    const bool can_reuse = (ctx->clear_dirtyness != NULL && ctx->last_clear_x == ctx->area.x &&\n"
            "                            ctx->last_clear_w == ctx->area.width);\n"
            "    if (can_reuse && ctx->last_clear_color == color) {\n"
            "        return;\n"
            "    }\n"
            "    if (!can_reuse) {\n"
            "        uint8_t* dirtyness = ctx->clear_dirtyness ? ctx->clear_dirtyness : malloc(ctx->display_width / 2);\n"
            "        assert(dirtyness != NULL);\n"
            "        memset(dirtyness, 0, ctx->display_width / 2);\n"
            "        for (int i = 0; i < ctx->display_width; i++) {\n"
            "            if ((i >= ctx->area.x) && (i < ctx->area.x + ctx->area.width)) {\n"
            "                dirtyness[i / 2] |= i % 2 ? 0xF0 : 0x0F;\n"
            "            }\n"
            "        }\n"
            "        epd_populate_line_mask(ctx->line_mask, dirtyness, ctx->display_width / 4);\n"
            "        if (dirtyness != ctx->clear_dirtyness) free(dirtyness);\n"
            "        ctx->last_clear_x = ctx->area.x;\n"
            "        ctx->last_clear_w = ctx->area.width;\n"
            "    }\n"
            "    memset(ctx->static_line_buffer, fill_byte, ctx->display_width / 4);\n"
            "    epd_apply_line_mask(ctx->static_line_buffer, ctx->line_mask, ctx->display_width / 4);\n"
            "    ctx->last_clear_color = color;",
            "render_lcd.c reuse clear_dirtyness",
        )
        rlcd_txt = replace_req(
            rlcd_txt,
            "    ctx->static_line_buffer = malloc(ctx->display_width / 4);\n"
            "    assert(ctx->static_line_buffer != NULL);",
            "    const bool temp_line_buf = (ctx->static_line_buffer == NULL);\n"
            "    if (temp_line_buf) {\n"
            "        ctx->static_line_buffer = malloc(ctx->display_width / 4);\n"
            "        assert(ctx->static_line_buffer != NULL);\n"
            "    }",
            "render_lcd.c reuse static_line_buffer alloc",
        )
        rlcd_txt = replace_req(
            rlcd_txt,
            "    free(ctx->static_line_buffer);\n"
            "    ctx->static_line_buffer = NULL;",
            "    if (temp_line_buf) {\n"
            "        free(ctx->static_line_buffer);\n"
            "        ctx->static_line_buffer = NULL;\n"
            "        ctx->last_clear_w = -1;\n"
            "        ctx->last_clear_color = -1;\n"
            "    }",
            "render_lcd.c reuse static_line_buffer free",
        )
        rlcd.write_text(rlcd_txt, encoding="utf-8")

    rctx_h = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "output_common" / "render_context.h"
    if rctx_h.exists():
        rctx_txt = rctx_h.read_text(encoding="utf-8")
        rctx_txt = replace_req(
            rctx_txt,
            "    /// line buffer when using epd_push_pixels\n    uint8_t* static_line_buffer;",
            "    /// line buffer when using epd_push_pixels\n"
            "    uint8_t* static_line_buffer;\n"
            "    uint8_t* clear_dirtyness;\n"
            "    int last_clear_x;\n"
            "    int last_clear_w;\n"
            "    int last_clear_color;",
            "render_context.h clear_dirtyness",
        )
        rctx_h.write_text(rctx_txt, encoding="utf-8")

    # Forward directional & toggle hints through EpdRequestPageTurn / EpdRequestScreenChange for 85 Hz 1-pass wave.
    epd_hdr = stage_dir / "main" / "ui" / "common" / "drawing" / "adapter" / "epd_refresh.h"
    if epd_hdr.exists():
        epd_hdr_txt = epd_hdr.read_text(encoding="utf-8")
        epd_hdr_txt = replace_req(
            epd_hdr_txt,
            "void EpdRequestPageTurn(int direction, const EpdPageTurnArea& area);",
            "void EpdRequestPageTurn(int direction, const EpdPageTurnArea& area, bool wave = false);",
            "epd_refresh.h EpdRequestPageTurn wave",
        )
        epd_hdr_txt = replace_req(
            epd_hdr_txt,
            "void EpdRequestScreenChange(bool full_gc = false);",
            "void EpdRequestScreenChange(bool full_gc = false, int direction = 0, bool wave = false, bool clean_clear = false);\n"
            "void EpdRequestCleanClearNextCommit();\n"
            "bool EpdWaitUiRenderSlot(int64_t deadline_us);",
            "epd_refresh.h EpdRequestScreenChange dir+wave",
        )
        epd_hdr_txt = replace_req(
            epd_hdr_txt,
            "uint8_t* EpdRenderBuffer();",
            "uint8_t* EpdRenderBuffer();\nvoid EpdMarkRenderDirtyRows(int y_min, int y_max);",
            "epd_refresh.h EpdMarkRenderDirtyRows",
        )
        epd_hdr.write_text(epd_hdr_txt, encoding="utf-8")

    # ESP-IDF v6.1.1 + GCC 15 needs 12 KB stack in epd_refresh; free all PSRAM effect buffers (~842 KB saved),
    # and drive 1-pass 85 Hz 12-band directional swipe via hardware MODE_SPATIAL_WIPE_GL (zero white-erase flash).
    epd_ref = stage_dir / "main" / "ui" / "common" / "drawing" / "adapter" / "epdiy" / "epd_refresh.cc"
    if epd_ref.exists():
        txt = epd_ref.read_text(encoding="utf-8")
        txt = txt.replace(
            'FirmwareCreateTask(Worker, "epd_refresh", 6144,',
            'FirmwareCreateTask(Worker, "epd_refresh", 12288,',
            1,
        )
        txt = replace_req(
            txt,
            "struct EpdRefreshGrayRefresh {\n"
            "    bool reader_aa = false;\n"
            "    bool reuse_change_analysis = false;  // 复用物理基准未变化时已有的模式判断\n"
            "    bool* deferred_by_navigation = nullptr; // 仅普通补充帧可在更新物理基准前撤回\n"
            "    uint32_t navigation_at_dequeue = 0; // 检查已被目标页提交清除的导航请求\n"
            "};",
            "struct EpdRefreshGrayRefresh {\n"
            "    bool reader_aa = false;\n"
            "    bool reuse_change_analysis = false;  // 复用物理基准未变化时已有的模式判断\n"
            "    bool* deferred_by_navigation = nullptr; // 仅普通补充帧可在更新物理基准前撤回\n"
            "    uint32_t navigation_at_dequeue = 0; // 检查已被目标页提交清除的导航请求\n"
            "    bool spatial_wave = false;\n"
            "    bool force_full_wf = false;\n"
            "};",
            "epd_refresh EpdRefreshGrayRefresh spatial_wave",
        )
        txt = txt.replace('#include "ui/common/drawing/rendering/epd_page_transition.h"\n', '')
        if "#include <utility>" not in txt:
            txt = txt.replace("#include <algorithm>\n", "#include <algorithm>\n#include <utility>\n", 1)
        txt = txt.replace(
            "static uint8_t *render_fb, *pending_fb, *effect_fb;\n"
            "static uint8_t* effect_source_fb;\n"
            "static EpdRippleColumn* ripple_columns;\n",
            "static uint8_t *render_fb, *pending_fb;\n"
            "static constexpr unsigned kScreenWave = 8;\n"
            "static constexpr unsigned kCleanClear = 16;\n"
            "static std::atomic<int> next_screen_dir{0};\n"
            "static std::atomic<bool> next_turn_wave{false};\n"
            "static int pending_screen_dir = 0;\n"
            "static bool pending_turn_wave = false;\n",
            1,
        )
        # Promote full_gc to full MODE_GC16 when requested
        old_promote = "bool promote = !clean_reveal && (profile_full || full || state_unknown ||"
        new_promote = "bool promote = !clean_reveal && (profile_full || full || full_gc || state_unknown ||"
        if old_promote in txt:
            txt = txt.replace(old_promote, new_promote, 1)
        elif new_promote not in txt:
            raise RuntimeError("apply_overlay: missing epd_refresh promote anchor")
        txt = replace_req(
            txt,
            "static const EpdWaveform* ProfileWaveform(int profile, int mode = MODE_DU, bool reader_aa = false) {\n",
            "static const EpdWaveform* ProfileWaveform(int profile) {\n",
            "ProfileWaveform unused params",
        )
        # Never route Reader AA turns to 30-phase gray8; keep Sharp & Balanced on full untrimmed MY_WAVEFORM
        old_aa_wf = (
            "    if (mode == MODE_GL16 && reader_aa && profile >= 1) {\n"
            "        return my_waveform_gray8();\n"
            "    }\n"
        )
        if old_aa_wf in txt:
            txt = txt.replace(old_aa_wf, "", 1)
        elif "return my_waveform_gray8();" in txt:
            raise RuntimeError("apply_overlay: unexpected my_waveform_gray8() anchor in ProfileWaveform")
        # Keep crisp single-pass transitions (no double-flash strobe)
        old_clean_rev = (
            "const bool clean_reveal = (full_gc || startup_frame) &&\n"
            "                                      screen_effect.load() == static_cast<int>(EpdEffect::Wipe);"
        )
        new_clean_rev = "const bool clean_reveal = false;"
        if old_clean_rev in txt:
            txt = txt.replace(old_clean_rev, new_clean_rev, 1)
        elif new_clean_rev not in txt:
            raise RuntimeError("apply_overlay: missing epd_refresh clean_reveal anchor")
        # Never persist runtime screen_effect toggles to NVS flash
        old_scr_eff = (
            "    if (screen_effect.exchange(static_cast<int>(selected)) != static_cast<int>(selected)) {\n"
            "        save_screen_settings.store(true);\n"
            "        xTaskNotifyGive(worker);\n"
            "    }"
        )
        new_scr_eff = "    (void)selected;\n    screen_effect.store(static_cast<int>(EpdEffect::None));"
        if old_scr_eff in txt:
            txt = txt.replace(old_scr_eff, new_scr_eff, 1)
        elif new_scr_eff not in txt:
            raise RuntimeError("apply_overlay: missing epd_refresh EpdSetScreenEffect anchor")

        # Remove spatial-wipe paths cleanly while enabling fast DU (14f = ~165ms) and 37f GL16 on Balanced/Fast!
        txt = replace_req(
            txt,
            "    const bool reveal = page == EpdRefreshPageDraw::Binary;\n"
            "    const bool gray_reveal = page == EpdRefreshPageDraw::Gray;\n"
            "    const int profile = refresh_profile.load();\n"
            "    const EpdWaveform* spatial =\n"
            "        gray_reveal ? my_waveform_wipe_gl(profile)\n"
            "                    : (reveal ? (profile >= 2 ? my_waveform_wipe_reveal_short() : my_waveform_wipe_reveal()) : nullptr);\n"
            "    if (page != EpdRefreshPageDraw::None && !spatial) {\n"
            "        last_error.store(EPD_DRAW_FAILED_ALLOC);\n"
            "        ++errors;\n"
            "        ESP_LOGW(TAG, \"wipe LUT unavailable; use full GC\");\n"
            "        return EPD_DRAW_FAILED_ALLOC;\n"
            "    }\n"
            "    // The existing 30-phase optical 8-gray table is sufficient for A2 text edges.\n"
            "    // Reuse it unchanged for reading (including intermediate frames); cleaning stays GC16.\n"
            "    const bool ota_progress = OtaUpgradeScreen::IsActive() && !cleanup && page == EpdRefreshPageDraw::None;\n"
            "    const EpdWaveform* ordinary = (profile >= 2 || ota_progress) && mode == MODE_DU\n"
            "                                      ? (profile == 2 && !ota_progress ? my_waveform_fast_du() : my_waveform_short_du())\n"
            "                                      : ProfileWaveform(profile, mode, gray.reader_aa && !cleanup);\n"
            "    const EpdWaveform* waveform = complete_waveform ? &MY_WAVEFORM : (spatial ? spatial : ordinary);\n"
            "    const char* path = complete_waveform ? \"full\"\n"
            "                                         : (spatial ? (gray_reveal ? \"wipe-gray\" : \"wipe-bw\")\n"
            "                                                    : (ota_progress && mode == MODE_DU ? \"ota-du\" : \"normal\"));\n"
            "    int phases = 0;\n"
            "    for (int i = 0; i < waveform->num_modes; ++i) {\n"
            "        if (waveform->mode_data[i]->type == mode) {\n"
            "            phases = waveform->mode_data[i]->range_data[0]->phases;\n"
            "            break;\n"
            "        }\n"
            "    }\n"
            "    if (gray_reveal && !complete_waveform) {\n"
            "        phases += 9;\n"
            "    }",
            "    (void)page;\n"
            "    const bool ota_progress = OtaUpgradeScreen::IsActive() && !cleanup;\n"
            "    const EpdWaveform* ordinary = (mode == MODE_DU && (ota_progress || (profile >= 1 && my_waveform_fast_du())))\n"
            "                                      ? (ota_progress ? my_waveform_short_du() : my_waveform_fast_du())\n"
            "                                      : ProfileWaveform(profile);\n"
            "    const EpdWaveform* waveform = complete_waveform ? &MY_WAVEFORM : ordinary;\n"
            "    const char* path = complete_waveform ? \"full\"\n"
            "                                         : (gray.spatial_wave ? \"wave-85hz\"\n"
            "                                                              : (ota_progress && mode == MODE_DU ? \"ota-du\" : \"normal\"));\n"
            "    int phases = 0;\n"
            "    for (int i = 0; i < waveform->num_modes; ++i) {\n"
            "        if (waveform->mode_data[i]->type == mode) {\n"
            "            phases = waveform->mode_data[i]->range_data[0]->phases;\n"
            "            break;\n"
            "        }\n"
            "    }\n"
            "    if (gray.spatial_wave && !cleanup && pattern < 0 && (mode == MODE_DU || mode == MODE_GL16)) {\n"
            "        phases += 11;\n"
            "    }",
            "Draw remove spatial wipe",
        )
        txt = replace_req(
            txt,
            "    const bool complete_waveform = full || state_unknown || (clean && mode == MODE_GC16);",
            "    const int profile = refresh_profile.load();\n"
            "    const bool complete_waveform = gray.force_full_wf || (full && profile < 2) || state_unknown || (clean && mode == MODE_GC16);",
            "Draw complete_waveform Fast support",
        )
        txt = replace_req(
            txt,
            "        if (page != EpdRefreshPageDraw::None && !cleanup) {\n"
            "            // Pack every pixel explicitly so equality/dirtiness checks cannot\n"
            "            // suppress conditioning pulses. Binary pages encode band/flags;\n"
            "            // gray pages retain target/old gray and use renderer band delays.\n"
            "            if (reveal) {\n"
            "                EpdPackBinaryReveal(hl->difference_fb, hl->back_fb, hl->front_fb, epd_width(), epd_height(), orient);\n"
            "            } else {\n"
            "                EpdPackDifference(hl->difference_fb, hl->back_fb, hl->front_fb, fb_bytes);\n"
            "            }\n"
            "            const int spatial_mode = gray_reveal ? MODE_GL16 | MODE_SPATIAL_WIPE_GL | ((orient & 3) << 13) : MODE_DU;\n"
            "            result = epd_draw_base(epd_full_screen(), hl->difference_fb, epd_full_screen(),\n"
            "                                   static_cast<EpdDrawMode>(spatial_mode | MODE_PACKING_1PPB_DIFFERENCE), 25, nullptr,\n"
            "                                   nullptr, spatial);\n"
            "            if (result == EPD_DRAW_SUCCESS) {\n"
            "                memcpy(hl->back_fb, hl->front_fb, fb_bytes);\n"
            "            }\n"
            "        } else if (clean || state_unknown) {",
            "        if (gray.spatial_wave && !cleanup && pattern < 0 && (mode == MODE_DU || mode == MODE_GL16)) {\n"
            "            EpdPackDifference(hl->difference_fb, hl->back_fb, hl->front_fb, fb_bytes);\n"
            "            const int spatial_mode = mode | MODE_SPATIAL_WIPE_GL | ((orient & 3) << 13) | MODE_PACKING_1PPB_DIFFERENCE;\n"
            "            result = epd_draw_base(epd_full_screen(), hl->difference_fb, epd_full_screen(),\n"
            "                                   static_cast<EpdDrawMode>(spatial_mode), 25, nullptr, nullptr, waveform);\n"
            "            if (result == EPD_DRAW_SUCCESS) {\n"
            "                memcpy(hl->back_fb, hl->front_fb, fb_bytes);\n"
            "            }\n"
            "        } else if (clean || state_unknown) {",
            "Draw 1-pass 85Hz spatial wave draw_base",
        )
        # Strip FullRefreshBeforeFrame() and Transition() completely (no effect_fb or 2-pass delay).
        old_trans_start = "static EpdDrawError FullRefreshBeforeFrame(EpdiyHighlevelState* hl) {"
        old_trans_end = "static int SelectedVcomMv() {"
        t_i = txt.find(old_trans_start)
        t_j = txt.find(old_trans_end)
        if t_i == -1 or t_j == -1 or t_j <= t_i:
            raise RuntimeError("apply_overlay: missing epd_refresh FullRefreshBeforeFrame/Transition anchor")
        txt = txt[:t_i] + txt[t_j:]
        txt = replace_req(
            txt,
            "        bool details = false;\n",
            "        bool details = false, screen_wave = false, turn_wave = false, clean_clear = false;\n",
            "Worker wave flags local",
        )
        txt = replace_req(
            txt,
            "        int turn = 0, orient = 0;\n",
            "        int turn = 0, orient = 0, screen_dir = 0;\n",
            "Worker screen_dir local",
        )
        txt = replace_req(
            txt,
            "            screen_change = (pending_screen_change & kScreenChange) != 0;\n",
            "            screen_change = (pending_screen_change & kScreenChange) != 0;\n"
            "            screen_wave = (pending_screen_change & kScreenWave) != 0;\n"
            "            clean_clear = (pending_screen_change & kCleanClear) != 0;\n"
            "            screen_dir = pending_screen_dir;\n"
            "            pending_screen_dir = 0;\n"
            "            turn_wave = pending_turn_wave;\n"
            "            pending_turn_wave = false;\n",
            "Worker dequeue wave flags",
        )
        txt = replace_req(
            txt,
            "    const int turn = next_turn.exchange(0);\n"
            "    if (turn) {\n"
            "        pending_turn = turn;\n"
            "    }",
            "    const int turn = next_turn.exchange(0);\n"
            "    const bool twave = next_turn_wave.exchange(false);\n"
            "    if (turn) {\n"
            "        pending_turn = turn;\n"
            "        pending_turn_wave = twave;\n"
            "    }",
            "EpdSubmit turn_wave",
        )
        txt = replace_req(
            txt,
            "    uint32_t seq = ++submitted;\n",
            "    const int sdir = next_screen_dir.exchange(0);\n"
            "    if (sdir != 0) pending_screen_dir = sdir;\n"
            "    uint32_t seq = ++submitted;\n",
            "EpdSubmit screen_dir",
        )
        txt = replace_req(
            txt,
            "void EpdRequestPageTurn(int direction, const EpdPageTurnArea&) {\n"
            "    stop_test.store(false);\n"
            "    next_turn.store(direction);\n"
            "}",
            "void EpdRequestPageTurn(int direction, const EpdPageTurnArea&, bool wave) {\n"
            "    stop_test.store(false);\n"
            "    next_turn_wave.store(wave);\n"
            "    next_turn.store(direction);\n"
            "}",
            "EpdRequestPageTurn with wave",
        )
        txt = replace_req(
            txt,
            "void EpdRequestScreenChange(bool full_gc) {\n"
            "    next_screen_change.fetch_or(kScreenChange | (full_gc ? kFullGc : 0));\n"
            "}",
            "void EpdRequestScreenChange(bool full_gc, int direction, bool wave, bool clean_clear) {\n"
            "    if (direction != 0) {\n"
            "        next_screen_dir.store(direction);\n"
            "    }\n"
            "    next_screen_change.fetch_or(kScreenChange | (full_gc ? kFullGc : 0) | (wave ? kScreenWave : 0) | (clean_clear ? kCleanClear : 0));\n"
            "}\n"
            "void EpdRequestCleanClearNextCommit() {\n"
            "    next_screen_change.fetch_or(kCleanClear);\n"
            "}",
            "EpdRequestScreenChange with direction and wave",
        )
        # Force screen_effect / reader_effect to None always (even if NVS held legacy effect).
        txt = replace_req(
            txt,
            "    if (!worker || (selected != EpdEffect::Wipe && selected != EpdEffect::None)) {\n",
            "    if (!worker || selected != EpdEffect::None) {\n",
            "EpdSetScreenEffect None only",
        )
        txt = replace_req(
            txt,
            "        const int page_effect = settings.GetInt(\"page_effect\", static_cast<int>(EpdEffect::None));\n"
            "        screen_effect.store(page_effect == static_cast<int>(EpdEffect::Wipe)\n"
            "                                ? page_effect : static_cast<int>(EpdEffect::None));",
            "        (void)settings.GetInt(\"page_effect\", static_cast<int>(EpdEffect::None));\n"
            "        screen_effect.store(static_cast<int>(EpdEffect::None));\n"
            "        reader_effect.store(static_cast<int>(EpdEffect::None));",
            "EpdRefreshInit default None",
        )
        txt = replace_req(
            txt,
            "void EpdSetEffect(EpdEffect value) {\n"
            "    effect.store(static_cast<int>(value));\n"
            "}\n\n"
            "void EpdSetReaderEffect(EpdEffect value) {\n"
            "    reader_effect.store(static_cast<int>(value));\n"
            "}",
            "void EpdSetEffect(EpdEffect value) {\n"
            "    (void)value;\n"
            "    effect.store(static_cast<int>(EpdEffect::None));\n"
            "}\n\n"
            "void EpdSetReaderEffect(EpdEffect value) {\n"
            "    (void)value;\n"
            "    reader_effect.store(static_cast<int>(EpdEffect::None));\n"
            "}",
            "EpdSetReaderEffect None only",
        )
        txt = replace_req(
            txt,
            "                if (i == 0) {\n"
            "                    const int requested_turn = next_turn.exchange(0);\n"
            "                    if (turn || requested_turn) {\n"
            "                        Transition(hl, turn ? turn : requested_turn, static_cast<EpdEffect>(effect.load()), orient);\n"
            "                    }\n"
            "                }",
            "                if (i == 0) {\n"
            "                    (void)next_turn.exchange(0);\n"
            "                }",
            "Worker test remove Transition",
        )
        # Remove 60 ms / 3 ms coalescing sleep on screen changes (was broken by empty-string replace_req check)
        for ms_win in ("60000", "3000"):
            old_coal = (
                "            // 合并切页构建与状态更新，仅等待合并窗口的剩余时间。\n"
                "            if (pending_screen_change) {\n"
                f"                const int64_t remaining_us = {ms_win} - (esp_timer_get_time() - pending_at);\n"
                "                if (remaining_us > 0) {\n"
                "                    wait_ticks = static_cast<TickType_t>(\n"
                "                        (remaining_us * configTICK_RATE_HZ + 999999) / 1000000);\n"
                "                    xSemaphoreGive(mailbox);\n"
                "                    continue;\n"
                "                }\n"
                "            }\n"
            )
            if old_coal in txt:
                txt = txt.replace(old_coal, "            // Screen transitions submit immediately without artificial 60 ms hold.\n", 1)
                break
        else:
            raise RuntimeError("apply_overlay: missing epd_refresh coalescing sleep anchor")
        # 64-byte PSRAM alignment for AXI-GDMA + zero-copy pointer swap with hl->front_fb at Worker dequeue
        txt = replace_req(
            txt,
            "    render_fb = static_cast<uint8_t*>(heap_caps_aligned_alloc(16, fb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));\n"
            "    pending_fb = static_cast<uint8_t*>(heap_caps_aligned_alloc(16, fb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));",
            "    render_fb = static_cast<uint8_t*>(heap_caps_aligned_alloc(64, fb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));\n"
            "    pending_fb = static_cast<uint8_t*>(heap_caps_aligned_alloc(64, fb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));",
            "epd_refresh 64B align",
        )
        txt = replace_req(
            txt,
            "static void KeepWhiteBorder(uint8_t* fb) {\n"
            "    constexpr int border = DISPLAY_WHITE_BORDER_PIXELS;",
            "static void KeepWhiteBorder(uint8_t* fb) {\n"
            "    constexpr int border = DISPLAY_WHITE_BORDER_PIXELS;\n"
            "    if constexpr (border <= 0) return;",
            "epd_refresh KeepWhiteBorder constexpr",
        )
        txt = replace_req(
            txt,
            "            memcpy(hl->front_fb, pending_fb, fb_bytes);",
            "            std::swap(hl->front_fb, pending_fb);\n"
            "            std::swap(s_pending_dirty_y0, s_front_dirty_y0);\n"
            "            std::swap(s_pending_dirty_y1, s_front_dirty_y1);",
            "epd_refresh front_fb zero-copy swap",
        )
        txt = replace_req(
            txt,
            "uint8_t* EpdRenderBuffer() {\n    return render_fb;\n}",
            "uint8_t* EpdRenderBuffer() {\n    return render_fb;\n}\n\n"
            "void EpdMarkRenderDirtyRows(int y_min, int y_max) {\n"
            "    const int h = epd_height();\n"
            "    if (h <= 0) return;\n"
            "    const int lo = std::max(0, y_min);\n"
            "    const int hi = std::min(h - 1, y_max);\n"
            "    if (lo > hi) return;\n"
            "    portENTER_CRITICAL(&s_dirty_mux);\n"
            "    if (lo < s_ui_dirty_y0) s_ui_dirty_y0 = lo;\n"
            "    if (hi > s_ui_dirty_y1) s_ui_dirty_y1 = hi;\n"
            "    portEXIT_CRITICAL(&s_dirty_mux);\n"
            "}",
            "epd_refresh EpdMarkRenderDirtyRows",
        )
        txt = replace_req(
            txt,
            "    memcpy(pending_fb, render_fb, fb_bytes);",
            "    int uy0, uy1;\n"
            "    portENTER_CRITICAL(&s_dirty_mux);\n"
            "    uy0 = s_ui_dirty_y0;\n"
            "    uy1 = s_ui_dirty_y1;\n"
            "    s_ui_dirty_y0 = 0x7fffffff;\n"
            "    s_ui_dirty_y1 = -1;\n"
            "    portEXIT_CRITICAL(&s_dirty_mux);\n"
            "    if (uy0 <= uy1) {\n"
            "        if (uy0 < s_pending_dirty_y0) s_pending_dirty_y0 = uy0;\n"
            "        if (uy1 > s_pending_dirty_y1) s_pending_dirty_y1 = uy1;\n"
            "        if (uy0 < s_front_dirty_y0) s_front_dirty_y0 = uy0;\n"
            "        if (uy1 > s_front_dirty_y1) s_front_dirty_y1 = uy1;\n"
            "    }\n"
            "    if (s_pending_dirty_y0 <= s_pending_dirty_y1) {\n"
            "        const size_t row_bytes = static_cast<size_t>(epd_width() / 2);\n"
            "        const size_t off = static_cast<size_t>(s_pending_dirty_y0) * row_bytes;\n"
            "        const size_t len = static_cast<size_t>(s_pending_dirty_y1 - s_pending_dirty_y0 + 1) * row_bytes;\n"
            "        memcpy(pending_fb + off, render_fb + off, std::min(len, fb_bytes - off));\n"
            "        s_pending_dirty_y0 = 0x7fffffff;\n"
            "        s_pending_dirty_y1 = -1;\n"
            "    }",
            "epd_refresh dirty row memcpy",
        )
        txt = replace_req(
            txt,
            "bool EpdSetVcomMv(int vcom_mv) {\n"
            "    if (!worker || vcom_mv > -EPD_VCOM_MIN_MV || vcom_mv < -EPD_VCOM_MAX_MV || vcom_mv % 10) {",
            "bool EpdSetVcomMv(int vcom_mv) {\n"
            "    if (!worker || vcom_mv > -1200 || vcom_mv < -2400 || vcom_mv % 10) {",
            "epd_refresh VCOM clamp [-2400,-1200]",
        )
        # Replace vTaskDelay(1) / vTaskDelay(10ms) poll loops with FreeRTOS task notifications
        txt = replace_req(
            txt,
            "class EpdRefreshPanelRenderGuard {\n"
            "public:\n"
            "    EpdRefreshPanelRenderGuard() {\n"
            "        panel_requested.store(true, std::memory_order_release);\n"
            "        unsigned expected = 0;\n"
            "        while (!render_owner.compare_exchange_weak(expected, 2, std::memory_order_acq_rel)) {\n"
            "            expected = 0;\n"
            "            vTaskDelay(1);\n"
            "        }\n"
            "        panel_requested.store(false, std::memory_order_release);\n"
            "    }\n\n"
            "    ~EpdRefreshPanelRenderGuard() {\n"
            "        render_owner.store(0, std::memory_order_release);\n"
            "    }\n"
            "};",
            "static portMUX_TYPE s_wait_mux = portMUX_INITIALIZER_UNLOCKED;\n"
            "static TaskHandle_t s_done_waiters[4] = {};\n"
            "static std::atomic<TaskHandle_t> s_panel_waiter{nullptr};\n"
            "static std::atomic<TaskHandle_t> s_ui_waiter{nullptr};\n"
            "static portMUX_TYPE s_dirty_mux = portMUX_INITIALIZER_UNLOCKED;\n"
            "static int s_ui_dirty_y0 = 0x7fffffff, s_ui_dirty_y1 = -1;\n"
            "static int s_pending_dirty_y0 = 0x7fffffff, s_pending_dirty_y1 = -1;\n"
            "static int s_front_dirty_y0 = 0x7fffffff, s_front_dirty_y1 = -1;\n\n"
            "class EpdRefreshPanelRenderGuard {\n"
            "public:\n"
            "    EpdRefreshPanelRenderGuard() {\n"
            "        panel_requested.store(true, std::memory_order_release);\n"
            "        const TaskHandle_t self = xTaskGetCurrentTaskHandle();\n"
            "        for (;;) {\n"
            "            unsigned expected = 0;\n"
            "            if (render_owner.compare_exchange_strong(expected, 2, std::memory_order_acq_rel)) {\n"
            "                break;\n"
            "            }\n"
            "            s_panel_waiter.store(self, std::memory_order_release);\n"
            "            expected = 0;\n"
            "            if (render_owner.compare_exchange_strong(expected, 2, std::memory_order_acq_rel)) {\n"
            "                TaskHandle_t cur = self;\n"
            "                s_panel_waiter.compare_exchange_strong(cur, nullptr, std::memory_order_acq_rel);\n"
            "                break;\n"
            "            }\n"
            "            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));\n"
            "        }\n"
            "        panel_requested.store(false, std::memory_order_release);\n"
            "    }\n\n"
            "    ~EpdRefreshPanelRenderGuard() {\n"
            "        render_owner.store(0, std::memory_order_release);\n"
            "        if (TaskHandle_t w = s_ui_waiter.exchange(nullptr, std::memory_order_acq_rel)) {\n"
            "            xTaskNotifyGive(w);\n"
            "        }\n"
            "    }\n"
            "};",
            "epd_refresh EpdRefreshPanelRenderGuard notify",
        )
        txt = replace_req(
            txt,
            "void EpdEndUiRender() {\n"
            "    assert(ui_render_task.load(std::memory_order_acquire) == xTaskGetCurrentTaskHandle());\n"
            "    assert(ui_render_depth > 0);\n"
            "    if (--ui_render_depth != 0) {\n"
            "        return;\n"
            "    }\n"
            "    ui_render_task.store(nullptr, std::memory_order_release);\n"
            "    render_owner.store(0, std::memory_order_release);\n"
            "}",
            "void EpdEndUiRender() {\n"
            "    assert(ui_render_task.load(std::memory_order_acquire) == xTaskGetCurrentTaskHandle());\n"
            "    assert(ui_render_depth > 0);\n"
            "    if (--ui_render_depth != 0) {\n"
            "        return;\n"
            "    }\n"
            "    ui_render_task.store(nullptr, std::memory_order_release);\n"
            "    render_owner.store(0, std::memory_order_release);\n"
            "    if (TaskHandle_t w = s_panel_waiter.exchange(nullptr, std::memory_order_acq_rel)) {\n"
            "        xTaskNotifyGive(w);\n"
            "    }\n"
            "}\n\n"
            "bool EpdWaitUiRenderSlot(int64_t deadline_us) {\n"
            "    const TaskHandle_t self = xTaskGetCurrentTaskHandle();\n"
            "    for (;;) {\n"
            "        if (EpdTryBeginUiRender()) {\n"
            "            TaskHandle_t cur = self;\n"
            "            s_ui_waiter.compare_exchange_strong(cur, nullptr, std::memory_order_acq_rel);\n"
            "            return true;\n"
            "        }\n"
            "        const int64_t now = esp_timer_get_time();\n"
            "        if (now >= deadline_us) {\n"
            "            TaskHandle_t cur = self;\n"
            "            s_ui_waiter.compare_exchange_strong(cur, nullptr, std::memory_order_acq_rel);\n"
            "            return false;\n"
            "        }\n"
            "        s_ui_waiter.store(self, std::memory_order_release);\n"
            "        if (EpdTryBeginUiRender()) {\n"
            "            TaskHandle_t cur = self;\n"
            "            s_ui_waiter.compare_exchange_strong(cur, nullptr, std::memory_order_acq_rel);\n"
            "            return true;\n"
            "        }\n"
            "        const int64_t rem_ms = std::min<int64_t>((deadline_us - now + 999) / 1000, 20);\n"
            "        ulTaskNotifyTake(pdTRUE, std::max<TickType_t>(1, pdMS_TO_TICKS(rem_ms)));\n"
            "    }\n"
            "}",
            "epd_refresh EpdEndUiRender + EpdWaitUiRenderSlot",
        )
        txt = replace_req(
            txt,
            "            completed.store(consumed, std::memory_order_release);\n"
            "            xSemaphoreGive(mailbox);",
            "            completed.store(consumed, std::memory_order_release);\n"
            "            xSemaphoreGive(mailbox);\n"
            "            TaskHandle_t wake[4]{};\n"
            "            portENTER_CRITICAL(&s_wait_mux);\n"
            "            for (size_t i = 0; i < 4; ++i) {\n"
            "                wake[i] = s_done_waiters[i];\n"
            "                s_done_waiters[i] = nullptr;\n"
            "            }\n"
            "            portEXIT_CRITICAL(&s_wait_mux);\n"
            "            for (TaskHandle_t t : wake) {\n"
            "                if (t != nullptr) xTaskNotifyGive(t);\n"
            "            }",
            "epd_refresh Worker wake done_waiters",
        )
        txt = replace_req(
            txt,
            "bool EpdWait(uint32_t sequence, uint32_t timeout_ms) {\n"
            "    if (!sequence) {\n"
            "        return false;\n"
            "    }\n"
            "    const int64_t until = esp_timer_get_time() + timeout_ms * 1000LL;\n"
            "    while (static_cast<int32_t>(completed.load(std::memory_order_acquire) - sequence) < 0) {\n"
            "        if (ui_render_task.load(std::memory_order_acquire) == xTaskGetCurrentTaskHandle()) {\n"
            "            ESP_LOGE(TAG, \"panel wait inside UI render\");\n"
            "            return false;\n"
            "        }\n"
            "        if (esp_timer_get_time() > until) {\n"
            "            return false;\n"
            "        }\n"
            "        vTaskDelay(pdMS_TO_TICKS(10));\n"
            "    }\n"
            "    return last_error.load() == 0;\n"
            "}",
            "bool EpdWait(uint32_t sequence, uint32_t timeout_ms) {\n"
            "    if (!sequence) {\n"
            "        return false;\n"
            "    }\n"
            "    const int64_t until = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000LL;\n"
            "    const TaskHandle_t self = xTaskGetCurrentTaskHandle();\n"
            "    struct WaitCleanup {\n"
            "        TaskHandle_t t;\n"
            "        ~WaitCleanup() {\n"
            "            portENTER_CRITICAL(&s_wait_mux);\n"
            "            for (auto& w : s_done_waiters) {\n"
            "                if (w == t) w = nullptr;\n"
            "            }\n"
            "            portEXIT_CRITICAL(&s_wait_mux);\n"
            "        }\n"
            "    } cleanup{self};\n"
            "    while (static_cast<int32_t>(completed.load(std::memory_order_acquire) - sequence) < 0) {\n"
            "        if (ui_render_task.load(std::memory_order_acquire) == self) {\n"
            "            ESP_LOGE(TAG, \"panel wait inside UI render\");\n"
            "            return false;\n"
            "        }\n"
            "        const int64_t now = esp_timer_get_time();\n"
            "        if (now > until) {\n"
            "            return false;\n"
            "        }\n"
            "        bool registered = false;\n"
            "        portENTER_CRITICAL(&s_wait_mux);\n"
            "        for (auto& w : s_done_waiters) {\n"
            "            if (w == nullptr || w == self) {\n"
            "                w = self;\n"
            "                registered = true;\n"
            "                break;\n"
            "            }\n"
            "        }\n"
            "        portEXIT_CRITICAL(&s_wait_mux);\n"
            "        if (static_cast<int32_t>(completed.load(std::memory_order_acquire) - sequence) >= 0) {\n"
            "            break;\n"
            "        }\n"
            "        if (registered) {\n"
            "            const int64_t rem_ms = std::max<int64_t>(1, (until - now + 999) / 1000);\n"
            "            ulTaskNotifyTake(pdTRUE, std::max<TickType_t>(1, pdMS_TO_TICKS(rem_ms)));\n"
            "        } else {\n"
            "            vTaskDelay(1);\n"
            "        }\n"
            "    }\n"
            "    return last_error.load() == 0;\n"
            "}",
            "epd_refresh EpdWait notify",
        )
        txt = replace_req(
            txt,
            "const bool page_refresh_due = turn && reader_turns_since_full >= refresh_limit - 1;",
            "const bool page_refresh_due = turn && !screen_change && refresh_limit > 0 && reader_turns_since_full >= refresh_limit - 1;",
            "page_refresh_due guard",
        )
        txt = replace_req(
            txt,
            "    if (full_refresh_count.exchange(count) != count) {\n"
            "        save_screen_settings.store(true);\n"
            "        xTaskNotifyGive(worker);\n"
            "    }",
            "    full_refresh_count.store(count);",
            "EpdSetFullRefreshCount no-NVS",
        )
        txt = replace_req(
            txt,
            "    if (refresh_profile.exchange(static_cast<int>(profile)) != static_cast<int>(profile)) {\n"
            "        save_screen_settings.store(true);\n"
            "        xTaskNotifyGive(worker);\n"
            "    }",
            "    if (refresh_profile.exchange(static_cast<int>(profile)) != static_cast<int>(profile)) {\n"
            "        xTaskNotifyGive(worker);\n"
            "    }",
            "EpdSetRefreshProfile no-NVS",
        )
        # Skip ~842 KB PSRAM effect_fb + effect_source_fb allocations completely (hardware spatial LUT needs 0 extra FB).
        txt = replace_req(
            txt,
            "    effect_fb = static_cast<uint8_t*>(heap_caps_aligned_alloc(16, fb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));\n"
            "    // One immutable old page plus a small column table, allocated once.\n"
            "    const size_t column_bytes = std::max(epd_width(), epd_height()) * sizeof(EpdRippleColumn);\n"
            "    effect_source_fb = static_cast<uint8_t*>(\n"
            "        heap_caps_aligned_alloc(16, fb_bytes + column_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));\n"
            "    if (effect_source_fb) {\n"
            "        ripple_columns = reinterpret_cast<EpdRippleColumn*>(effect_source_fb + fb_bytes);\n"
            "    } else {\n"
            "        ESP_LOGW(TAG, \"vertical ripple disabled: no source-frame memory\");\n"
            "    }",
            "",
            "skip unused PSRAM effect buffers",
        )
        txt = replace_req(
            txt,
            "                                              (page_refresh_due || partials_before >= refresh_limit)));",
            "                                              refresh_limit > 0 && (page_refresh_due || partials_before >= refresh_limit)));",
            "promote refresh_limit guard",
        )
        txt = replace_req(
            txt,
            "            const auto preparation = clean_reveal ? FullRefreshBeforeFrame(hl) : EPD_DRAW_SUCCESS;",
            "            const auto preparation = EPD_DRAW_SUCCESS;",
            "Worker preparation none",
        )
        txt = replace_req(
            txt,
            "            const bool wipe_screen = screen_change && page_effect == EpdEffect::Wipe;\n"
            "            const bool wipe_turn = turn && page_effect == EpdEffect::Wipe;\n"
            "            const int wipe_orient = screen_change || clean_reveal ? orient : EpdWipeOrient(orient, turn);\n"
            "            bool combined = false;\n"
            "            if ((wipe_screen || wipe_turn || clean_reveal) && !promote && preparation == EPD_DRAW_SUCCESS) {\n"
            "                if (pattern < 0 && !gray_on_panel && binary_pages && effect_fb) {\n"
            "                    combined = Draw(hl, MODE_DU, false, false, false, EpdRefreshPageDraw::Binary, wipe_orient) ==\n"
            "                               EPD_DRAW_SUCCESS;\n"
            "                    if (!combined) {\n"
            "                        promote = true;\n"
            "                    }\n"
            "                } else if (pattern < 0 && !gray_on_panel && effect_fb) {\n"
            "                    combined = Draw(hl, MODE_GL16, false, false, false, EpdRefreshPageDraw::Gray, wipe_orient) ==\n"
            "                               EPD_DRAW_SUCCESS;\n"
            "                    if (!combined) {\n"
            "                        promote = true;\n"
            "                    }\n"
            "                } else {\n"
            "                    promote = true;\n"
            "                }\n"
            "            }\n"
            "            if (!promote && !screen_change && !wipe_turn && !clean_reveal) {\n"
            "                Transition(hl, turn, page_effect, orient, gray_page_turn, reader_aa);\n"
            "            }\n"
            "            // A failed intermediate frame invalidates the physical baseline.\n"
            "            promote |= state_unknown;\n"
            "            const bool quality_turn = turn && page_effect == EpdEffect::Page;\n"
            "            // 普通差分只按变化像素是否写入灰阶选波形，动画与滚动收尾独立处理。\n"
            "            int mode = promote ? MODE_GC16\n"
            "                               : ((analysis.writes_gray || scroll_settle ||\n"
            "                                   (!scrolling && (quality_turn || gray_page_turn)))\n"
            "                                      ? MODE_GL16\n"
            "                                      : MODE_DU);\n"
            "            const bool reset_gray =\n"
            "                !full_gc && gray_on_panel && (pattern != static_cast<int>(EpdPattern::Gray) || promote || turn);\n"
            "            bool deferred = false;\n"
            "            const bool can_defer = details && !screen_change && !full && !full_gc && !startup_frame && !light &&\n"
            "                                   !turn && !scrolling && !scroll_settle && !equalize_black && !state_unknown &&\n"
            "                                   !panel_powered && pattern < 0;\n"
            "            const auto result = preparation != EPD_DRAW_SUCCESS\n"
            "                                    ? preparation\n"
            "                                    : (!combined && (changed || promote || reset_gray || screen_change || turn ||\n"
            "                                                     scroll_settle || equalize_black)\n"
            "                                           ? Draw(hl, mode, promote, reset_gray, false, EpdRefreshPageDraw::None,\n"
            "                                                  orient, {reader_aa, updates.load() == draws_before,\n"
            "                                                           can_defer ? &deferred : nullptr, navigation_at_dequeue})\n"
            "                                           : EPD_DRAW_SUCCESS);",
            "            (void)gray_page_turn;\n"
            "            (void)binary_pages;\n"
            "            // A failed intermediate frame invalidates the physical baseline.\n"
            "            promote |= state_unknown || clean_clear;\n"
            "            int mode = promote ? MODE_GC16\n"
            "                               : ((analysis.writes_gray || scroll_settle)\n"
            "                                      ? MODE_GL16\n"
            "                                      : MODE_DU);\n"
            "            const bool reset_gray =\n"
            "                clean_clear || (!full_gc && gray_on_panel && (pattern != static_cast<int>(EpdPattern::Gray) || promote || turn));\n"
            "            const bool wave_req = (screen_change && screen_wave) || (turn != 0 && turn_wave);\n"
            "            const int min_wave_px = (epd_width() * epd_height()) / 40;\n"
            "            const bool wave_eligible = wave_req && !promote && !scrolling &&\n"
            "                                       !full && !full_gc && !clean_clear && !startup_frame && !gray_on_panel && !reset_gray &&\n"
            "                                       !state_unknown && pattern < 0 && changed >= min_wave_px;\n"
            "            const int wave_dir = (turn != 0) ? turn : (screen_dir != 0 ? screen_dir : 1);\n"
            "            const int draw_orient = wave_eligible ? EpdWipeOrient(orient, wave_dir) : orient;\n"
            "            bool deferred = false;\n"
            "            const bool can_defer = details && !screen_change && !full && !full_gc && !clean_clear && !startup_frame && !light &&\n"
            "                                   !turn && !scrolling && !scroll_settle && !equalize_black && !state_unknown &&\n"
            "                                   !panel_powered && pattern < 0;\n"
            "            const bool combined = false;\n"
            "            const auto result = preparation != EPD_DRAW_SUCCESS\n"
            "                                    ? preparation\n"
            "                                    : ((changed || promote || reset_gray || screen_change || turn ||\n"
            "                                        scroll_settle || equalize_black)\n"
            "                                           ? Draw(hl, mode, promote, reset_gray, false, EpdRefreshPageDraw::None,\n"
            "                                                  draw_orient, {reader_aa, updates.load() == draws_before,\n"
            "                                                           can_defer ? &deferred : nullptr, navigation_at_dequeue, wave_eligible, full_gc || clean_clear})\n"
            "                                           : EPD_DRAW_SUCCESS);",
            "Worker crisp single-pass update",
        )
        txt = replace_req(
            txt,
            "if (turn && reader_turns_since_full < INT32_MAX) ++reader_turns_since_full;",
            "if (turn && !screen_change && reader_turns_since_full < INT32_MAX) ++reader_turns_since_full;",
            "reader_turns_since_full guard",
        )
        # Wake LVGL tick immediately when EPD finishes scanning busy -> prevents missed partial/clock retries.
        txt = replace_req(
            txt,
            "        busy.store(false);\n"
            "    }",
            "        busy.store(false);\n"
            "        extern void LvAdapterEpdiy_WakeTick();\n"
            "        LvAdapterEpdiy_WakeTick();\n"
            "    }",
            "Worker busy clear WakeTickC",
        )
        txt = replace_req(
            txt,
            "                busy.store(false);\n"
            "                continue;",
            "                busy.store(false);\n"
            "                extern void LvAdapterEpdiy_WakeTick();\n"
            "                LvAdapterEpdiy_WakeTick();\n"
            "                continue;",
            "Worker deferred WakeTickC",
        )
        txt = txt.replace(
            "if (!worker || !EpdFullRefreshCountSupported(count)) {",
            "if (!worker || count < 0 || count > 1000) {",
            1,
        )
        txt = txt.replace(
            "full_refresh_count.store(EpdFullRefreshCountSupported(count)\n"
            "                                     ? count : BOARD_DISPLAY_PARTIALS_PER_FULL);",
            "full_refresh_count.store((count >= 0 && count <= 1000)\n"
            "                                     ? count : BOARD_DISPLAY_PARTIALS_PER_FULL);",
            1,
        )
        # Harden scan-underrun recovery: never double-clear 138x and never leave glass stuck black/inverted mid-GC16.
        old_rec = (
            "    const bool recovered = (result & EPD_DRAW_EMPTY_LINE_QUEUE) && epd_board_adapter_pmic_ok();\n"
            "    if (recovered) {\n"
            "        // An interrupted waveform leaves the optical state unknown. Recover\n"
            "        // once while flash is still excluded; another differential update cannot\n"
            "        // safely use the old framebuffer as its physical baseline.\n"
            "        ESP_LOGW(TAG, \"scan underrun; recover with clear and full GC16\");\n"
            "        epd_hl_waveform(hl, &MY_WAVEFORM);\n"
            "        result = epd_clear_checked();\n"
            "        if (result != EPD_DRAW_SUCCESS) {\n"
            "            ESP_LOGW(TAG, \"clear interrupted; reset panel power and retry once\");\n"
            "            epd_poweroff();\n"
            "            panel_powered = false;\n"
            "            vTaskDelay(pdMS_TO_TICKS(20));\n"
            "            epd_poweron();\n"
            "            panel_powered = true;\n"
            "            result = epd_clear_checked();\n"
            "        }\n"
            "        if (result == EPD_DRAW_SUCCESS) {\n"
            "            result = epd_hl_update_screen_from_white(hl, MODE_GC16, 25);\n"
            "        }\n"
            "        mode = MODE_GC16;\n"
            "        full = true;\n"
            "        if (result != EPD_DRAW_SUCCESS) {\n"
            "            ESP_LOGE(TAG, \"scan recovery failed: 0x%x\", static_cast<unsigned>(result));\n"
            "        }\n"
            "    }"
        )
        new_rec = (
            "    const bool recovered = (result & EPD_DRAW_EMPTY_LINE_QUEUE) && epd_board_adapter_pmic_ok();\n"
            "    if (recovered) {\n"
            "        // An interrupted waveform leaves the optical state unknown. Recover\n"
            "        // once cleanly while flash is excluded; if GC16 still underruns, fall\n"
            "        // back to fast DU after clearing so the panel never stays stuck inverted.\n"
            "        ESP_LOGW(TAG, \"scan underrun; recover with single clean clear and GC16\");\n"
            "        epd_hl_waveform(hl, &MY_WAVEFORM);\n"
            "        result = epd_clear_checked();\n"
            "        if (result != EPD_DRAW_SUCCESS) {\n"
            "            ESP_LOGW(TAG, \"clear interrupted; reset panel power and retry once\");\n"
            "            epd_poweroff();\n"
            "            panel_powered = false;\n"
            "            vTaskDelay(pdMS_TO_TICKS(20));\n"
            "            epd_poweron();\n"
            "            panel_powered = true;\n"
            "            result = epd_clear_checked();\n"
            "        }\n"
            "        if (result == EPD_DRAW_SUCCESS) {\n"
            "            result = epd_hl_update_screen_from_white(hl, MODE_GC16, 25);\n"
            "            mode = MODE_GC16;\n"
            "        }\n"
            "        if (result != EPD_DRAW_SUCCESS) {\n"
            "            ESP_LOGW(TAG, \"GC16 recovery underrun (0x%x); clear to white + fast DU fallback\",\n"
            "                     static_cast<unsigned>(result));\n"
            "            if (epd_clear_checked() == EPD_DRAW_SUCCESS) {\n"
            "                result = epd_hl_update_screen_from_white(hl, MODE_DU, 25);\n"
            "                mode = MODE_DU;\n"
            "            }\n"
            "        }\n"
            "        full = true;\n"
            "        if (result != EPD_DRAW_SUCCESS) {\n"
            "            ESP_LOGE(TAG, \"scan recovery failed: 0x%x\", static_cast<unsigned>(result));\n"
            "        }\n"
            "    }"
        )
        txt = replace_req(
            txt,
            "        if (gray.spatial_wave && !cleanup && pattern < 0 && (mode == MODE_DU || mode == MODE_GL16)) {\n"
            "            EpdPackDifference(hl->difference_fb, hl->back_fb, hl->front_fb, fb_bytes);\n"
            "            const int spatial_mode = mode | MODE_SPATIAL_WIPE_GL | ((orient & 3) << 13) | MODE_PACKING_1PPB_DIFFERENCE;",
            "        if (gray.spatial_wave && !cleanup && pattern < 0 && (mode == MODE_DU || mode == MODE_GL16)) {\n"
            "            if (!gray.reuse_change_analysis) {\n"
            "                EpdPackDifference(hl->difference_fb, hl->back_fb, hl->front_fb, fb_bytes);\n"
            "            }\n"
            "            epd_hl_invalidate_diff();\n"
            "            const int spatial_mode = mode | MODE_SPATIAL_WIPE_GL | ((orient & 3) << 13) | MODE_PACKING_1PPB_DIFFERENCE;",
            "Draw skip duplicate EpdPackDifference",
        )
        txt = replace_req(
            txt,
            "            const auto analysis = EpdAnalyzeChanges(hl->back_fb, hl->front_fb, fb_bytes);",
            "            KeepWhiteBorder(hl->front_fb);\n"
            "            EpdChangeAnalysis analysis{};\n"
            "            epd_hl_prepare_diff(hl, &analysis.changed, &analysis.binary, &analysis.writes_gray);",
            "Worker fused epd_hl_prepare_diff",
        )
        txt = replace_req(
            txt,
            "            if (deferred) {\n",
            "            if (deferred) {\n"
            "                epd_hl_invalidate_diff();\n",
            "Worker invalidate diff on defer",
        )
        if old_rec in txt:
            txt = txt.replace(old_rec, new_rec, 1)
        epd_ref.write_text(txt, encoding="utf-8")

    # Upgrade render.c spatial wipe to 12 narrow 85Hz bands (+11 stagger frames), fix right-edge mask typo,
    # harden epd_prep internal DRAM stacks + 64-line queues, and keep epd_clear_checked clean (1x13).
    epd_render = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "render.c"
    if epd_render.exists():
        txt = epd_render.read_text(encoding="utf-8")
        txt = replace_req(
            txt,
            "        render_context.spatial_luts=heap_caps_malloc(10*256,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);\n",
            "        render_context.spatial_luts=heap_caps_malloc(12*256,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);\n",
            "render.c spatial_luts 12 bands",
        )
        txt = replace_req(
            txt,
            "        frame_count+=9;\n",
            "        frame_count+=11;\n",
            "render.c spatial frame_count 12 bands",
        )
        old_max_x = (
            "    for (max_x = x_end - 1; max_x >= crop_to.x; max_x--) {\n"
            "        uint8_t mask = min_x % 2 ? 0xF0 : 0x0F;"
        )
        new_max_x = (
            "    for (max_x = x_end - 1; max_x >= crop_to.x; max_x--) {\n"
            "        uint8_t mask = max_x % 2 ? 0xF0 : 0x0F;"
        )
        if old_max_x in txt:
            txt = txt.replace(old_max_x, new_max_x, 1)
        txt = txt.replace(
            "    epd_clear_area_cycles(epd_full_screen(), 3, clear_cycle_time);",
            "    epd_clear_area_cycles(epd_full_screen(), 1, clear_cycle_time);",
            1,
        )
        old_clear = (
            "        for (int i = 0; i < 10; i++) {                       //  10 --->   3  20251124 test\n"
            "            epd_push_pixels(area, dark_time, 0);\n"
            "            if (render_context.error) return;\n"
            "        }\n"
            "        for (int i = 0; i < 10; i++) {                       //  10 --->   3  20251124 test\n"
            "            epd_push_pixels(area, white_time, 1);\n"
            "            if (render_context.error) return;\n"
            "        }\n"
            "        for (int i = 0; i < 3; i++) {                       //  3 --->   1  20251124 test\n"
            "            epd_push_pixels(area, white_time, 2);"
        )
        new_clear = (
            "        for (int i = 0; i < 10; i++) {\n"
            "            epd_push_pixels(area, dark_time, 0);\n"
            "            if (render_context.error) return;\n"
            "        }\n"
            "        for (int i = 0; i < 16; i++) {\n"
            "            epd_push_pixels(area, white_time, 1);\n"
            "            if (render_context.error) return;\n"
            "        }\n"
            "        for (int i = 0; i < 3; i++) {\n"
            "            epd_push_pixels(area, white_time, 2);"
        )
        if old_clear in txt:
            txt = txt.replace(old_clear, new_clear, 1)
        elif new_clear not in txt:
            raise RuntimeError("apply_overlay: missing render.c epd_clear_checked anchor")
        # Double line_queue depth (32 -> 64 per core, keeping s_prefill_lines=63 deadlock-free) for >2ms jitter margin
        txt = txt.replace(
            "    int queue_len = 32;\n"
            "    if (options & EPD_FEED_QUEUE_32) {\n"
            "        queue_len = 32;",
            "    int queue_len = 64;\n"
            "    if (options & EPD_FEED_QUEUE_32) {\n"
            "        queue_len = 64;",
            1,
        )
        txt = txt.replace(
            "    queue_len = max(queue_len, 32);",
            "    queue_len = max(queue_len, 64);",
            1,
        )
        # Keep epd_prep 4 KB x 2 stacks in internal DRAM (matching vTaskDeleteWithCaps) to eliminate PSRAM feeder contention
        txt = txt.replace(
            "            &render_context.feed_tasks[i],\n"
            "            i,\n"
            "            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT\n"
            "        ));",
            "            &render_context.feed_tasks[i],\n"
            "            i,\n"
            "            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT\n"
            "        ));",
            1,
        )
        txt = txt.replace(
            'ESP_LOGI("EpdStack", "epd_prep x%d stack=%uB in SPIRAM",',
            'ESP_LOGI("EpdStack", "epd_prep x%d stack=%uB in INTERNAL DRAM",',
            1,
        )
        # Pre-allocate clear scratch buffers in epd_renderer_init() once instead of 58 malloc/free calls per clear.
        txt = replace_req(
            txt,
            "    render_context.conversion_lut_size = lut_size;\n"
            "    render_context.static_line_buffer = NULL;",
            "    render_context.conversion_lut_size = lut_size;\n"
            "    render_context.static_line_buffer = (uint8_t*)heap_caps_malloc(\n"
            "        render_context.display_width / 4, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);\n"
            "    render_context.clear_dirtyness = (uint8_t*)heap_caps_malloc(\n"
            "        render_context.display_width / 2, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);\n"
            "    render_context.last_clear_x = -1;\n"
            "    render_context.last_clear_w = -1;\n"
            "    render_context.last_clear_color = -1;\n"
            "    assert(render_context.static_line_buffer != NULL && render_context.clear_dirtyness != NULL);",
            "render.c prealloc clear scratch",
        )
        txt = replace_req(
            txt,
            "    render_context.error = EPD_DRAW_SUCCESS;",
            "    render_context.last_clear_w = -1;\n"
            "    render_context.last_clear_color = -1;\n"
            "    render_context.error = EPD_DRAW_SUCCESS;",
            "render.c invalidate clear cache on draw",
        )
        txt = replace_req(
            txt,
            "#ifdef RENDER_METHOD_LCD\n"
            "uint32_t epd_interlace_4bpp_line_VE(",
            "#ifdef RENDER_METHOD_LCD\n"
            "uint32_t epd_interlace_4bpp_line_analyze_VE(\n"
            "    const uint8_t* to, const uint8_t* from, uint8_t* interlaced, uint8_t* col_dirtyness, int fb_width,\n"
            "    uint32_t* out_changed, bool* io_binary, bool* io_writes_gray, bool* out_needs_eq);\n"
            "uint32_t epd_interlace_4bpp_line_VE(",
            "render.c declare epd_interlace_4bpp_line_analyze_VE",
        )
        txt = replace_req(
            txt,
            "EpdRect epd_difference_image_cropped(\n"
            "    const uint8_t* to,\n"
            "    const uint8_t* from,\n"
            "    EpdRect crop_to,\n"
            "    uint8_t* interlaced,\n"
            "    bool* dirty_lines,\n"
            "    uint8_t* col_dirtyness\n"
            ") {\n"
            "    EpdRect result = epd_difference_image_base(\n"
            "        to, from, crop_to, epd_width(), epd_height(), interlaced, dirty_lines, col_dirtyness\n"
            "    );\n"
            "    return result;\n"
            "}",
            "EpdRect epd_difference_image_cropped(\n"
            "    const uint8_t* to,\n"
            "    const uint8_t* from,\n"
            "    EpdRect crop_to,\n"
            "    uint8_t* interlaced,\n"
            "    bool* dirty_lines,\n"
            "    uint8_t* col_dirtyness\n"
            ") {\n"
            "    EpdRect result = epd_difference_image_base(\n"
            "        to, from, crop_to, epd_width(), epd_height(), interlaced, dirty_lines, col_dirtyness\n"
            "    );\n"
            "    return result;\n"
            "}\n\n"
            "EpdRect epd_difference_image_analyze(\n"
            "    const uint8_t* to,\n"
            "    const uint8_t* from,\n"
            "    uint8_t* interlaced,\n"
            "    bool* dirty_lines,\n"
            "    uint8_t* col_dirtyness,\n"
            "    int* out_changed,\n"
            "    bool* out_binary,\n"
            "    bool* out_writes_gray,\n"
            "    bool* out_eq_lines\n"
            ") {\n"
            "    const int fb_width = epd_width();\n"
            "    const int fb_height = epd_height();\n"
            "#ifdef RENDER_METHOD_LCD\n"
            "    memset(col_dirtyness, 0, fb_width / 2);\n"
            "    memset(dirty_lines, 0, sizeof(bool) * fb_height);\n"
            "    uint32_t total_changed = 0;\n"
            "    bool binary = true;\n"
            "    bool writes_gray = false;\n"
            "    for (int y = 0; y < fb_height; y++) {\n"
            "        uint32_t offset = (uint32_t)y * (uint32_t)(fb_width / 2);\n"
            "        uint32_t line_changed = 0;\n"
            "        bool line_eq = true;\n"
            "        int dirty = epd_interlace_4bpp_line_analyze_VE(\n"
            "            to + offset, from + offset, interlaced + offset * 2, col_dirtyness, fb_width,\n"
            "            &line_changed, &binary, &writes_gray, out_eq_lines ? &line_eq : NULL);\n"
            "        total_changed += line_changed;\n"
            "        dirty_lines[y] = dirty != 0;\n"
            "        if (out_eq_lines) out_eq_lines[y] = line_eq;\n"
            "    }\n"
            "    if (out_changed) *out_changed = (int)total_changed;\n"
            "    if (out_binary) *out_binary = binary;\n"
            "    if (out_writes_gray) *out_writes_gray = writes_gray;\n"
            "    int min_x, min_y, max_x, max_y;\n"
            "    for (min_x = 0; min_x < fb_width; min_x++) {\n"
            "        uint8_t mask = (min_x & 1) ? 0xF0 : 0x0F;\n"
            "        if ((col_dirtyness[min_x / 2] & mask) != 0) break;\n"
            "    }\n"
            "    for (max_x = fb_width - 1; max_x >= 0; max_x--) {\n"
            "        uint8_t mask = (max_x & 1) ? 0xF0 : 0x0F;\n"
            "        if ((col_dirtyness[max_x / 2] & mask) != 0) break;\n"
            "    }\n"
            "    for (min_y = 0; min_y < fb_height; min_y++) {\n"
            "        if (dirty_lines[min_y]) break;\n"
            "    }\n"
            "    for (max_y = fb_height - 1; max_y >= 0; max_y--) {\n"
            "        if (dirty_lines[max_y]) break;\n"
            "    }\n"
            "    EpdRect crop_rect = {\n"
            "        .x = min_x,\n"
            "        .y = min_y,\n"
            "        .width = max(max_x - min_x + 1, 0),\n"
            "        .height = max(max_y - min_y + 1, 0),\n"
            "    };\n"
            "    return crop_rect;\n"
            "#else\n"
            "    EpdRect r = epd_difference_image_base(to, from, epd_full_screen(), fb_width, fb_height, interlaced, dirty_lines, col_dirtyness);\n"
            "    if (out_changed) *out_changed = (r.width > 0 && r.height > 0) ? r.width * r.height : 0;\n"
            "    if (out_binary) *out_binary = false;\n"
            "    if (out_writes_gray) *out_writes_gray = true;\n"
            "    return r;\n"
            "#endif\n"
            "}",
            "render.c epd_difference_image_analyze",
        )
        txt = replace_req(
            txt,
            "    heap_caps_free(render_context.line_mask);",
            "    heap_caps_free(render_context.line_mask);\n"
            "    heap_caps_free(render_context.static_line_buffer);\n"
            "    heap_caps_free(render_context.clear_dirtyness);\n"
            "    render_context.static_line_buffer = NULL;\n"
            "    render_context.clear_dirtyness = NULL;",
            "render.c free clear scratch",
        )
        epd_render.write_text(txt, encoding="utf-8")

    # Optimize epdiy_riscv_ve_stub.c (delta==0 fast-path + fused analyze) & highlevel.c (precomputed diff + cropped copy/draw)
    ve_stub = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "epdiy_riscv_ve_stub.c"
    if ve_stub.exists():
        vtxt = ve_stub.read_text(encoding="utf-8")
        vtxt = replace_req(
            vtxt,
            "    for (int word = 0; word < words; ++word) {\n"
            "        const uint32_t t = target[word];\n"
            "        const uint32_t f = previous[word];\n"
            "        const uint32_t delta = t ^ f;\n"
            "        columns[word] |= delta;\n"
            "        dirty |= delta;\n"
            "        output[word * 2] = (epd_expand_nibbles(t & 0xffffu) << 4) | epd_expand_nibbles(f & 0xffffu);\n"
            "        output[word * 2 + 1] = (epd_expand_nibbles(t >> 16) << 4) | epd_expand_nibbles(f >> 16);\n"
            "    }",
            "    for (int word = 0; word < words; ++word) {\n"
            "        const uint32_t t = target[word];\n"
            "        const uint32_t f = previous[word];\n"
            "        if (t == f) {\n"
            "            if (t == 0xffffffffu) {\n"
            "                output[word * 2] = 0xffffffffu;\n"
            "                output[word * 2 + 1] = 0xffffffffu;\n"
            "            } else if (t == 0u) {\n"
            "                output[word * 2] = 0u;\n"
            "                output[word * 2 + 1] = 0u;\n"
            "            } else {\n"
            "                const uint32_t e0 = epd_expand_nibbles(t & 0xffffu);\n"
            "                const uint32_t e1 = epd_expand_nibbles(t >> 16);\n"
            "                output[word * 2] = e0 | (e0 << 4);\n"
            "                output[word * 2 + 1] = e1 | (e1 << 4);\n"
            "            }\n"
            "            continue;\n"
            "        }\n"
            "        const uint32_t delta = t ^ f;\n"
            "        columns[word] |= delta;\n"
            "        dirty |= delta;\n"
            "        output[word * 2] = (epd_expand_nibbles(t & 0xffffu) << 4) | epd_expand_nibbles(f & 0xffffu);\n"
            "        output[word * 2 + 1] = (epd_expand_nibbles(t >> 16) << 4) | epd_expand_nibbles(f >> 16);\n"
            "    }",
            "epdiy_riscv_ve_stub delta==0 fast-path",
        )
        vtxt = replace_req(
            vtxt,
            "    return (dirty & 15u) | tail_dirty;\n"
            "}\n",
            "    return (dirty & 15u) | tail_dirty;\n"
            "}\n\n"
            "static inline uint32_t ve_nonzero_nibbles(uint32_t v) {\n"
            "    return (v | (v >> 1) | (v >> 2) | (v >> 3)) & 0x11111111u;\n"
            "}\n"
            "static inline uint32_t ve_gray_nibbles(uint32_t v) {\n"
            "    return ((v ^ (v >> 1)) | (v ^ (v >> 2)) | (v ^ (v >> 3))) & 0x11111111u;\n"
            "}\n\n"
            "__attribute__((optimize(\"O3\"))) uint32_t epd_interlace_4bpp_line_analyze_VE(\n"
            "    const uint8_t* to, const uint8_t* from, uint8_t* interlaced, uint8_t* col_dirtyness, int fb_width,\n"
            "    uint32_t* out_changed, bool* io_binary, bool* io_writes_gray, bool* out_needs_eq) {\n"
            "    if (!to || !from || !interlaced || !col_dirtyness || fb_width <= 0) {\n"
            "        if (out_needs_eq) *out_needs_eq = true;\n"
            "        return 0;\n"
            "    }\n"
            "    if (((uintptr_t)to | (uintptr_t)from | (uintptr_t)interlaced | (uintptr_t)col_dirtyness) & 3) {\n"
            "        if (out_needs_eq) *out_needs_eq = true;\n"
            "        const uint32_t d = epd_interlace_scalar(to, from, interlaced, col_dirtyness, fb_width);\n"
            "        const int bytes = fb_width >> 1;\n"
            "        for (int i = 0; i < bytes; ++i) {\n"
            "            const unsigned av = from[i], bv = to[i], delta = av ^ bv;\n"
            "            const uint32_t nz = ve_nonzero_nibbles(delta);\n"
            "            *out_changed += (unsigned)(bool)(delta & 15u) + (unsigned)(bool)(delta & 240u);\n"
            "            if (*io_binary || !*io_writes_gray) {\n"
            "                const uint32_t tg = ve_gray_nibbles(bv);\n"
            "                *io_binary = *io_binary && (tg | ve_gray_nibbles(av)) == 0;\n"
            "                *io_writes_gray |= (tg & nz) != 0;\n"
            "            }\n"
            "        }\n"
            "        return d;\n"
            "    }\n"
            "    typedef uint32_t EpdAliasWord __attribute__((may_alias));\n"
            "    const EpdAliasWord* target = (const EpdAliasWord*)to;\n"
            "    const EpdAliasWord* previous = (const EpdAliasWord*)from;\n"
            "    EpdAliasWord* output = (EpdAliasWord*)interlaced;\n"
            "    EpdAliasWord* columns = (EpdAliasWord*)col_dirtyness;\n"
            "    uint32_t dirty = 0, ch_cnt = 0;\n"
            "    bool bin = *io_binary;\n"
            "    bool wg = *io_writes_gray;\n"
            "    bool needs_eq = false;\n"
            "    const int words = fb_width / 8;\n"
            "    for (int word = 0; word < words; ++word) {\n"
            "        const uint32_t t = target[word];\n"
            "        const uint32_t f = previous[word];\n"
            "        if (t == f) {\n"
            "            if (t == 0xffffffffu) {\n"
            "                output[word * 2] = 0xffffffffu;\n"
            "                output[word * 2 + 1] = 0xffffffffu;\n"
            "            } else if (t == 0u) {\n"
            "                output[word * 2] = 0u;\n"
            "                output[word * 2 + 1] = 0u;\n"
            "                needs_eq = true;\n"
            "            } else {\n"
            "                const uint32_t e0 = epd_expand_nibbles(t & 0xffffu);\n"
            "                const uint32_t e1 = epd_expand_nibbles(t >> 16);\n"
            "                output[word * 2] = e0 | (e0 << 4);\n"
            "                output[word * 2 + 1] = e1 | (e1 << 4);\n"
            "                if (bin && ve_gray_nibbles(t) != 0) bin = false;\n"
            "                needs_eq = true;\n"
            "            }\n"
            "            continue;\n"
            "        }\n"
            "        needs_eq = true;\n"
            "        const uint32_t delta = t ^ f;\n"
            "        columns[word] |= delta;\n"
            "        dirty |= delta;\n"
            "        const uint32_t nz = ve_nonzero_nibbles(delta);\n"
            "        ch_cnt += (nz * 0x11111111u) >> 28;\n"
            "        if (bin || !wg) {\n"
            "            const uint32_t tg = ve_gray_nibbles(t);\n"
            "            bin = bin && (tg | ve_gray_nibbles(f)) == 0;\n"
            "            wg |= (tg & nz) != 0;\n"
            "        }\n"
            "        output[word * 2] = (epd_expand_nibbles(t & 0xffffu) << 4) | epd_expand_nibbles(f & 0xffffu);\n"
            "        output[word * 2 + 1] = (epd_expand_nibbles(t >> 16) << 4) | epd_expand_nibbles(f >> 16);\n"
            "    }\n"
            "    dirty |= dirty >> 16;\n"
            "    dirty |= dirty >> 8;\n"
            "    dirty |= dirty >> 4;\n"
            "    const int tail_bytes = (fb_width - words * 8) >> 1;\n"
            "    if (tail_bytes > 0) needs_eq = true;\n"
            "    for (int i = 0; i < tail_bytes; ++i) {\n"
            "        const unsigned av = (previous ? from[words * 4 + i] : 0), bv = to[words * 4 + i], delta = av ^ bv;\n"
            "        const uint32_t nz = ve_nonzero_nibbles(delta);\n"
            "        ch_cnt += (unsigned)(bool)(delta & 15u) + (unsigned)(bool)(delta & 240u);\n"
            "        if (bin || !wg) {\n"
            "            const uint32_t tg = ve_gray_nibbles(bv);\n"
            "            bin = bin && (tg | ve_gray_nibbles(av)) == 0;\n"
            "            wg |= (tg & nz) != 0;\n"
            "        }\n"
            "    }\n"
            "    const uint32_t tail_dirty = epd_interlace_scalar(\n"
            "        to + words * 4, from + words * 4, interlaced + words * 8, col_dirtyness + words * 4, fb_width - words * 8);\n"
            "    *out_changed = ch_cnt;\n"
            "    *io_binary = bin;\n"
            "    *io_writes_gray = wg;\n"
            "    if (out_needs_eq) *out_needs_eq = needs_eq;\n"
            "    return (dirty & 15u) | tail_dirty;\n"
            "}\n",
            "epdiy_riscv_ve_stub analyze helper",
        )
        vtxt = replace_req(
            vtxt,
            "    #if defined(CONFIG_IDF_TARGET_ESP32S31)\n"
            "    #define LUT4(in)                                                              \\\n"
            "    ((uint8_t)(lut[0x300 + ((in) & 0xFFu)] | lut[0x200 + (((in) >> 8) & 0xFFu)] | \\\n"
            "               lut[0x100 + (((in) >> 16) & 0xFFu)] | lut[(in) >> 24]))\n"
            "    #else\n"
            "    #define LUT4(in)                                                                 \\\n"
            "    ((uint8_t)(lut[((in) >> 24) << 2] << 6 | lut[(((in) >> 16) & 0xFFu) << 2] << 4 | \\\n"
            "               lut[(((in) >> 8) & 0xFFu) << 2] << 2 | lut[((in) & 0xFFu) << 2]))\n"
            "    #endif\n\n"
            "    for (; j + 4 <= n; j += 4) {\n"
            "        const uint32_t in0 = ld[j];\n"
            "        const uint32_t in1 = ld[j + 1];\n"
            "        const uint32_t in2 = ld[j + 2];\n"
            "        const uint32_t in3 = ld[j + 3];\n"
            "        epd_input[j] = LUT4(in0);\n"
            "        epd_input[j + 1] = LUT4(in1);\n"
            "        epd_input[j + 2] = LUT4(in2);\n"
            "        epd_input[j + 3] = LUT4(in3);\n"
            "    }",
            "    #if defined(CONFIG_IDF_TARGET_ESP32S31)\n"
            "    #define LUT4(in)                                                              \\\n"
            "    ((uint8_t)(lut[0x300 + ((in) & 0xFFu)] | lut[0x200 + (((in) >> 8) & 0xFFu)] | \\\n"
            "               lut[0x100 + (((in) >> 16) & 0xFFu)] | lut[(in) >> 24]))\n"
            "    if (((uintptr_t)epd_input & 3u) == 0) {\n"
            "        const uint32_t ff_word = (uint32_t)(uint8_t)(lut[0x3FF] | lut[0x2FF] | lut[0x1FF] | lut[0x0FF]) * 0x01010101u;\n"
            "        const uint32_t z0_word = (uint32_t)(uint8_t)(lut[0x300] | lut[0x200] | lut[0x100] | lut[0x000]) * 0x01010101u;\n"
            "        uint32_t* out32 = (uint32_t*)epd_input;\n"
            "        for (; j + 4 <= n; j += 4, out32++) {\n"
            "            const uint32_t in0 = ld[j], in1 = ld[j + 1], in2 = ld[j + 2], in3 = ld[j + 3];\n"
            "            if ((in0 & in1 & in2 & in3) == 0xFFFFFFFFu) {\n"
            "                *out32 = ff_word;\n"
            "            } else if ((in0 | in1 | in2 | in3) == 0u) {\n"
            "                *out32 = z0_word;\n"
            "            } else {\n"
            "                *out32 = (uint32_t)LUT4(in0) | ((uint32_t)LUT4(in1) << 8)\n"
            "                       | ((uint32_t)LUT4(in2) << 16) | ((uint32_t)LUT4(in3) << 24);\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "    #else\n"
            "    #define LUT4(in)                                                                 \\\n"
            "    ((uint8_t)(lut[((in) >> 24) << 2] << 6 | lut[(((in) >> 16) & 0xFFu) << 2] << 4 | \\\n"
            "               lut[(((in) >> 8) & 0xFFu) << 2] << 2 | lut[((in) & 0xFFu) << 2]))\n"
            "    for (; j + 4 <= n; j += 4) {\n"
            "        const uint32_t in0 = ld[j];\n"
            "        const uint32_t in1 = ld[j + 1];\n"
            "        const uint32_t in2 = ld[j + 2];\n"
            "        const uint32_t in3 = ld[j + 3];\n"
            "        epd_input[j] = LUT4(in0);\n"
            "        epd_input[j + 1] = LUT4(in1);\n"
            "        epd_input[j + 2] = LUT4(in2);\n"
            "        epd_input[j + 3] = LUT4(in3);\n"
            "    }\n"
            "    #endif",
            "epdiy_riscv_ve_stub word-packed LUT4",
        )
        ve_stub.write_text(vtxt, encoding="utf-8")

    epdiy_h = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "epdiy.h"
    if epdiy_h.exists():
        eh_txt = epdiy_h.read_text(encoding="utf-8")
        eh_txt = replace_req(
            eh_txt,
            "EpdRect epd_difference_image(\n"
            "    const uint8_t* to,\n"
            "    const uint8_t* from,\n"
            "    uint8_t* interlaced,\n"
            "    bool* dirty_lines,\n"
            "    uint8_t* col_dirtiness\n"
            ");",
            "EpdRect epd_difference_image(\n"
            "    const uint8_t* to,\n"
            "    const uint8_t* from,\n"
            "    uint8_t* interlaced,\n"
            "    bool* dirty_lines,\n"
            "    uint8_t* col_dirtiness\n"
            ");\n\n"
            "EpdRect epd_difference_image_analyze(\n"
            "    const uint8_t* to,\n"
            "    const uint8_t* from,\n"
            "    uint8_t* interlaced,\n"
            "    bool* dirty_lines,\n"
            "    uint8_t* col_dirtiness,\n"
            "    int* out_changed,\n"
            "    bool* out_binary,\n"
            "    bool* out_writes_gray,\n"
            "    bool* out_eq_lines\n"
            ");",
            "epdiy.h epd_difference_image_analyze",
        )
        epdiy_h.write_text(eh_txt, encoding="utf-8")

    hl_h = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "epd_highlevel.h"
    if hl_h.exists():
        hh_txt = hl_h.read_text(encoding="utf-8")
        hh_txt = replace_req(
            hh_txt,
            "void epd_hl_set_all_white(EpdiyHighlevelState* state);",
            "void epd_hl_set_all_white(EpdiyHighlevelState* state);\n"
            "EpdRect epd_hl_prepare_diff(EpdiyHighlevelState* state, int* out_changed, bool* out_binary, bool* out_writes_gray);\n"
            "void epd_hl_invalidate_diff(void);",
            "epd_highlevel.h prepare_diff",
        )
        hl_h.write_text(hh_txt, encoding="utf-8")

    hl_c = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "highlevel.c"
    if hl_c.exists():
        hctxt = hl_c.read_text(encoding="utf-8")
        hctxt = replace_req(
            hctxt,
            "static bool already_initialized = 0;",
            "static bool already_initialized = 0;\n"
            "static bool s_diff_cache_valid = false;\n"
            "static EpdiyHighlevelState* s_diff_cache_state = NULL;\n"
            "static const uint8_t* s_diff_cache_front = NULL;\n"
            "static const uint8_t* s_diff_cache_back = NULL;\n"
            "static EpdRect s_diff_cache_rect = {0};\n"
            "static bool s_eq_lines[1216];\n"
            "static bool s_eq_cache_valid = false;\n\n"
            "void epd_hl_invalidate_diff(void) {\n"
            "    s_diff_cache_valid = false;\n"
            "    s_eq_cache_valid = false;\n"
            "}\n\n"
            "EpdRect epd_hl_prepare_diff(EpdiyHighlevelState* state, int* out_changed, bool* out_binary, bool* out_writes_gray) {\n"
            "    assert(state != NULL);\n"
            "    bool* eq_ptr = (epd_height() <= 1216) ? s_eq_lines : NULL;\n"
            "    EpdRect r = epd_difference_image_analyze(\n"
            "        state->front_fb, state->back_fb, state->difference_fb,\n"
            "        state->dirty_lines, state->dirty_columns,\n"
            "        out_changed, out_binary, out_writes_gray, eq_ptr);\n"
            "    s_diff_cache_state = state;\n"
            "    s_diff_cache_front = state->front_fb;\n"
            "    s_diff_cache_back = state->back_fb;\n"
            "    s_diff_cache_rect = r;\n"
            "    s_diff_cache_valid = true;\n"
            "    s_eq_cache_valid = (eq_ptr != NULL);\n"
            "    return r;\n"
            "}",
            "highlevel.c cache decl",
        )
        hctxt = replace_req(
            hctxt,
            "    epd_difference_image_cropped(\n"
            "        state->front_fb,\n"
            "        state->back_fb,\n"
            "        area,\n"
            "        state->difference_fb,\n"
            "        state->dirty_lines,\n"
            "        state->dirty_columns\n"
            "    );",
            "    if (s_diff_cache_valid && s_diff_cache_state == state &&\n"
            "        s_diff_cache_front == state->front_fb && s_diff_cache_back == state->back_fb) {\n"
            "        s_diff_cache_valid = false;\n"
            "        s_eq_cache_valid = false;\n"
            "    } else {\n"
            "        s_diff_cache_valid = false;\n"
            "        s_eq_cache_valid = false;\n"
            "        epd_difference_image_cropped(\n"
            "            state->front_fb,\n"
            "            state->back_fb,\n"
            "            area,\n"
            "            state->difference_fb,\n"
            "            state->dirty_lines,\n"
            "            state->dirty_columns\n"
            "        );\n"
            "    }",
            "highlevel.c full reuse diff",
        )
        hctxt = replace_req(
            hctxt,
            "    // FIXME: use crop information here, if available\n"
            "    EpdRect diff_area = epd_difference_image_cropped(\n"
            "        state->front_fb,\n"
            "        state->back_fb,\n"
            "        area,\n"
            "        state->difference_fb,\n"
            "        state->dirty_lines,\n"
            "        state->dirty_columns\n"
            "    );",
            "    EpdRect diff_area;\n"
            "    bool* eq_lines = NULL;\n"
            "    if (s_diff_cache_valid && s_diff_cache_state == state &&\n"
            "        s_diff_cache_front == state->front_fb && s_diff_cache_back == state->back_fb &&\n"
            "        area.x == 0 && area.y == 0 && area.width == epd_width() && area.height == epd_height()) {\n"
            "        diff_area = s_diff_cache_rect;\n"
            "        if (s_eq_cache_valid) eq_lines = s_eq_lines;\n"
            "        s_diff_cache_valid = false;\n"
            "        s_eq_cache_valid = false;\n"
            "    } else {\n"
            "        s_diff_cache_valid = false;\n"
            "        s_eq_cache_valid = false;\n"
            "        diff_area = epd_difference_image_cropped(\n"
            "            state->front_fb,\n"
            "            state->back_fb,\n"
            "            area,\n"
            "            state->difference_fb,\n"
            "            state->dirty_lines,\n"
            "            state->dirty_columns\n"
            "        );\n"
            "    }",
            "highlevel.c update_area reuse diff",
        )
        hctxt = replace_req(
            hctxt,
            "    diff_area.x = 0;\n"
            "    diff_area.y = 0;\n"
            "    diff_area.width = epd_width();\n"
            "    diff_area.height = epd_height();\n\n"
            "    enum EpdDrawError err = EPD_DRAW_SUCCESS;\n"
            "    err = epd_draw_base(\n"
            "        epd_full_screen(),\n"
            "        state->difference_fb,\n"
            "        diff_area,\n"
            "        // 统一黑色时覆盖整页；LUT 仍屏蔽灰白同色驱动，纯黑目标仅推黑。\n"
            "        MODE_PACKING_1PPB_DIFFERENCE | MODE_SKIP_UNCHANGED | mode,\n"
            "        temperature,\n"
            "        equalize_black ? NULL : state->dirty_lines,\n"
            "        equalize_black ? NULL : state->dirty_columns,\n"
            "        state->waveform\n"
            "    );\n\n"
            "    uint32_t t2 = esp_timer_get_time() / 1000;\n\n"
            "    diff_area.x = 0;\n"
            "    diff_area.y = 0;\n"
            "    diff_area.width = epd_width();\n"
            "    diff_area.height = epd_height();",
            "    diff_area.x = 0;\n"
            "    diff_area.width = epd_width();\n"
            "    if (equalize_black) {\n"
            "        diff_area.y = 0;\n"
            "        diff_area.height = epd_height();\n"
            "    }\n\n"
            "    enum EpdDrawError err = EPD_DRAW_SUCCESS;\n"
            "    err = epd_draw_base(\n"
            "        epd_full_screen(),\n"
            "        state->difference_fb,\n"
            "        diff_area,\n"
            "        // 统一黑色时覆盖整页；LUT 仍屏蔽灰白同色驱动，纯黑目标仅推黑。\n"
            "        MODE_PACKING_1PPB_DIFFERENCE | MODE_SKIP_UNCHANGED | mode,\n"
            "        temperature,\n"
            "        equalize_black ? eq_lines : state->dirty_lines,\n"
            "        equalize_black ? NULL : state->dirty_columns,\n"
            "        state->waveform\n"
            "    );\n\n"
            "    uint32_t t2 = esp_timer_get_time() / 1000;",
            "highlevel.c keep vertical crop",
        )
        hctxt = replace_req(
            hctxt,
            "    memset(state->back_fb, 0xFF, fb_size);\n"
            "    return epd_hl_update_screen_full(state, mode, temperature);",
            "    s_diff_cache_valid = false;\n"
            "    s_eq_cache_valid = false;\n"
            "    memset(state->back_fb, 0xFF, fb_size);\n"
            "    return epd_hl_update_screen_full(state, mode, temperature);",
            "highlevel.c from_white invalidate diff cache",
        )
        hl_c.write_text(hctxt, encoding="utf-8")

    # Optimize epd_prepare.h: division-free kEpdL8GrayLut + SWAR 32-bit word packing in EpdPackDifference
    epd_prep_h = stage_dir / "main" / "ui" / "common" / "drawing" / "rendering" / "epd_prepare.h"
    if epd_prep_h.exists():
        ptxt = epd_prep_h.read_text(encoding="utf-8")
        ptxt = replace_req(
            ptxt,
            "[[maybe_unused]] static __attribute__((noinline, optimize(\"O3\"))) void EpdPackDifference(uint8_t* out,\n"
            "                                                                                         const uint8_t* old,\n"
            "                                                                                         const uint8_t* target,\n"
            "                                                                                         size_t bytes) {\n"
            "    for (size_t i = 0; i < bytes; ++i) {\n"
            "        const unsigned a = old[i], b = target[i];\n"
            "        out[2 * i] = ((b & 15) << 4) | (a & 15);\n"
            "        out[2 * i + 1] = (b & 240) | (a >> 4);\n"
            "    }\n"
            "}",
            "[[maybe_unused]] static __attribute__((noinline, optimize(\"O3\"))) void EpdPackDifference(uint8_t* out,\n"
            "                                                                                         const uint8_t* old,\n"
            "                                                                                         const uint8_t* target,\n"
            "                                                                                         size_t bytes) {\n"
            "    size_t i = 0;\n"
            "    if (((reinterpret_cast<uintptr_t>(out) | reinterpret_cast<uintptr_t>(old) |\n"
            "          reinterpret_cast<uintptr_t>(target)) & 3u) == 0u) {\n"
            "        typedef uint32_t AliasWord __attribute__((may_alias));\n"
            "        auto* dst = reinterpret_cast<AliasWord*>(out);\n"
            "        const auto* src_a = reinterpret_cast<const AliasWord*>(old);\n"
            "        const auto* src_b = reinterpret_cast<const AliasWord*>(target);\n"
            "        const size_t words = bytes / 4u;\n"
            "        for (size_t k = 0; k < words; ++k) {\n"
            "            const uint32_t a = src_a[k];\n"
            "            const uint32_t b = src_b[k];\n"
            "            const uint32_t lo = (a & 0x0F0F0F0Fu) | ((b & 0x0F0F0F0Fu) << 4);\n"
            "            const uint32_t hi = ((a & 0xF0F0F0F0u) >> 4) | (b & 0xF0F0F0F0u);\n"
            "            dst[2u * k] = (lo & 0x000000FFu) | ((hi & 0x000000FFu) << 8) |\n"
            "                          ((lo & 0x0000FF00u) << 8) | ((hi & 0x0000FF00u) << 16);\n"
            "            dst[2u * k + 1u] = ((lo >> 16) & 0x000000FFu) | ((hi >> 8) & 0x0000FF00u) |\n"
            "                               ((lo >> 8) & 0x00FF0000u) | (hi & 0xFF000000u);\n"
            "        }\n"
            "        i = words * 4u;\n"
            "    }\n"
            "    for (; i < bytes; ++i) {\n"
            "        const unsigned a = old[i], b = target[i];\n"
            "        out[2 * i] = ((b & 15) << 4) | (a & 15);\n"
            "        out[2 * i + 1] = (b & 240) | (a >> 4);\n"
            "    }\n"
            "}",
            "epd_prepare.h EpdPackDifference SWAR",
        )
        ptxt = replace_req(
            ptxt,
            "inline constexpr auto kEpdOutputL8 = [] {\n"
            "    std::array<uint8_t, 256> table{};\n"
            "    for (size_t i = 0; i < table.size(); ++i) {\n"
            "        table[i] = static_cast<uint8_t>(std::pow(i / 255.0, BOARD_DISPLAY_GRAY_GAMMA) * 255.0 + 0.5);\n"
            "    }\n"
            "    return table;\n"
            "}();\n\n"
            "static inline __attribute__((always_inline)) unsigned EpdL8Gray(uint8_t pixel, unsigned opacity = 255,\n"
            "                                                               unsigned background = 0) {\n"
            "    unsigned value = kEpdOutputL8[pixel];\n"
            "    // 透明壁纸的底图已是校正后的 4 位面板灰度，只对新像素应用输出曲线。\n"
            "    if (opacity != 255) {\n"
            "        value = (value * opacity + background * 17 * (255 - opacity) + 127) / 255;\n"
            "    }\n"
            "    return (value * 15 + 127) / 255;\n"
            "}",
            "inline constexpr auto kEpdOutputL8 = [] {\n"
            "    std::array<uint8_t, 256> table{};\n"
            "    for (size_t i = 0; i < table.size(); ++i) {\n"
            "        table[i] = static_cast<uint8_t>(std::pow(i / 255.0, BOARD_DISPLAY_GRAY_GAMMA) * 255.0 + 0.5);\n"
            "    }\n"
            "    return table;\n"
            "}();\n\n"
            "inline constexpr auto kEpdL8GrayLut = [] {\n"
            "    std::array<uint8_t, 256> table{};\n"
            "    for (size_t i = 0; i < table.size(); ++i) {\n"
            "        table[i] = static_cast<uint8_t>((static_cast<unsigned>(kEpdOutputL8[i]) * 15u + 127u) / 255u);\n"
            "    }\n"
            "    return table;\n"
            "}();\n\n"
            "static inline __attribute__((always_inline)) unsigned EpdL8Gray(uint8_t pixel, unsigned opacity = 255,\n"
            "                                                               unsigned background = 0) {\n"
            "    if (opacity == 255) {\n"
            "        return kEpdL8GrayLut[pixel];\n"
            "    }\n"
            "    const unsigned raw = kEpdOutputL8[pixel];\n"
            "    const unsigned t = raw * opacity + background * 17u * (255u - opacity) + 127u;\n"
            "    const unsigned value = (t + 1u + (t >> 8)) >> 8;\n"
            "    return ((value * 15u + 127u) * 257u + 257u) >> 16;\n"
            "}",
            "epd_prepare.h EpdL8Gray LUT",
        )
        ptxt = replace_req(
            ptxt,
            "            if (portrait) {\n"
            "                for (int y = ty; y <= ey;) {",
            "            if (portrait) {\n"
            "                const int bw = ey - ty + 1;\n"
            "                const int bh = ex - tx + 1;\n"
            "                const int px0 = base_px + (ty - y1) * dy_px;\n"
            "                const int py0 = base_py + (tx - x1) * dx_py;\n"
            "                const bool fast_aligned = (bw == 16 && bh == 16 && (px0 & 1) == (dy_px < 0) &&\n"
            "                                           unsigned(px0) < unsigned(panel_w) &&\n"
            "                                           unsigned(px0 + 15 * dy_px) < unsigned(panel_w) &&\n"
            "                                           unsigned(py0) < unsigned(panel_h) &&\n"
            "                                           unsigned(py0 + 15 * dx_py) < unsigned(panel_h));\n"
            "                if (fast_aligned) {\n"
            "                    alignas(4) uint8_t tile[16][8];\n"
            "                    const int off_base = (dy_px > 0 ? px0 : px0 - 15) >> 1;\n"
            "                    for (int iy = 0; iy < 16; iy += 2) {\n"
            "                        const uint8_t* r0 = pixels + size_t(ty + iy - origin_y) * stride + (tx - origin_x);\n"
            "                        const uint8_t* r1 = r0 + stride;\n"
            "                        const int col = dy_px > 0 ? (iy >> 1) : (7 - (iy >> 1));\n"
            "                        for (int ix = 0; ix < 16; ++ix) {\n"
            "                            const int tr = dx_py > 0 ? ix : (15 - ix);\n"
            "                            const unsigned a = EpdL8Gray(r0[ix]);\n"
            "                            const unsigned b = EpdL8Gray(r1[ix]);\n"
            "                            tile[tr][col] = static_cast<uint8_t>(dy_px > 0 ? (a | (b << 4)) : (b | (a << 4)));\n"
            "                        }\n"
            "                    }\n"
            "                    const int py_start = dx_py > 0 ? py0 : py0 - 15;\n"
            "                    const int row_stride = panel_w >> 1;\n"
            "                    uint8_t* dst_row = fb + size_t(py_start) * row_stride + off_base;\n"
            "                    for (int r = 0; r < 16; ++r, dst_row += row_stride) {\n"
            "                        if (((uintptr_t)dst_row & 3u) == 0) {\n"
            "                            const uint32_t* s32 = reinterpret_cast<const uint32_t*>(tile[r]);\n"
            "                            uint32_t* d32 = reinterpret_cast<uint32_t*>(dst_row);\n"
            "                            d32[0] = s32[0];\n"
            "                            d32[1] = s32[1];\n"
            "                        } else {\n"
            "                            memcpy(dst_row, tile[r], 8);\n"
            "                        }\n"
            "                    }\n"
            "                    continue;\n"
            "                }\n"
            "                for (int y = ty; y <= ey;) {",
            "epd_prepare.h EpdBlitL8 16x16 portrait tile",
        )
        epd_prep_h.write_text(ptxt, encoding="utf-8")

    # Keep lookup_pixels_2ppB_1k in IRAM (never execute LUT hot-loop from SPI flash)
    epd_lut = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "output_common" / "lut.c"
    if epd_lut.exists():
        txt = epd_lut.read_text(encoding="utf-8")
        txt = txt.replace(
            '__attribute__((optimize("O3"))) static uint8_t lookup_pixels_2ppB_1k(',
            '__attribute__((optimize("O3"))) static inline uint8_t IRAM_ATTR lookup_pixels_2ppB_1k(',
            1,
        )
        epd_lut.write_text(txt, encoding="utf-8")

    # Prevent VibrationWorker (previously priority 24 == epd_prep!) from preempting EPD scanline feeders with I2C writes
    vib_cc = stage_dir / "main" / "boards" / "common" / "haptics" / "vibration.cc"
    if vib_cc.exists():
        txt = vib_cc.read_text(encoding="utf-8")
        txt = txt.replace(
            '        if (FirmwareCreateTask(VibrationWorker, "vibe_output", kWorkerStackBytes, nullptr,\n'
            '                               24, &s_worker, tskNO_AFFINITY, 0) != pdPASS) {',
            '        if (FirmwareCreateTask(VibrationWorker, "vibe_output", kWorkerStackBytes, nullptr,\n'
            '                               12, &s_worker, tskNO_AFFINITY, 0) != pdPASS) {',
            1,
        )
        vib_cc.write_text(txt, encoding="utf-8")

    # Audio anti-crack fixes:
    # 1) Double BTAudioCodec I2S TX DMA descriptors (4 -> 8 => 120 ms hardware jitter margin at 16 kHz)
    # 2) Keep ~-1.5 dB ceiling headroom (55100 vs 65536) so 100% volume doesn't overdrive speaker PA / BT DAC
    bt_codec_h = stage_dir / "main" / "boards" / "common" / "audio" / "bluetooth" / "bt_audio_codec.h"
    if bt_codec_h.exists():
        htxt = bt_codec_h.read_text(encoding="utf-8")
        if "read_scratch_" not in htxt:
            htxt = replace_req(
                htxt,
                "    std::vector<int32_t> write_scratch_;       // 复用立体声扩写缓冲，避免每帧分配",
                "    std::vector<int32_t> write_scratch_;       // 复用立体声扩写缓冲，避免每帧分配\n"
                "    std::vector<int32_t> read_scratch_;        // Reuse RX capture buffer",
                "bt_audio_codec.h read_scratch_",
            )
            bt_codec_h.write_text(htxt, encoding="utf-8")
    bt_codec_cc = stage_dir / "main" / "boards" / "common" / "audio" / "bluetooth" / "bt_audio_codec.cc"
    if bt_codec_cc.exists():
        txt = bt_codec_cc.read_text(encoding="utf-8")
        txt = replace_req(
            txt,
            "static constexpr unsigned kBtDmaDescNum = 4;",
            "static constexpr unsigned kBtDmaDescNum = 8;\nstatic bool s_pa_asserted = false;",
            "bt_audio_codec DMA descriptors 8",
        )
        txt = replace_req(
            txt,
            "    output_enabled_.store(false);\n"
            "    input_enabled_.store(false);",
            "    output_enabled_.store(false);\n"
            "    input_enabled_.store(false);\n"
            "    s_pa_asserted = false;",
            "bt_audio_codec ReleaseChannelsLocked reset pa",
        )
        txt = replace_req(
            txt,
            "    BluetoothAudio_SetPa(true);",
            "    if (!s_pa_asserted) {\n"
            "        BluetoothAudio_SetPa(true);\n"
            "        s_pa_asserted = true;\n"
            "    }",
            "bt_audio_codec cache PA assert",
        )
        txt = replace_req(
            txt,
            "        const size_t chunk = std::min(bytes - total_written, size_t{240 * 2 * sizeof(int32_t)});",
            "        const size_t chunk = std::min(bytes - total_written, size_t{960 * 2 * sizeof(int32_t)});",
            "bt_audio_codec 960 sample chunk",
        )
        txt = replace_req(
            txt,
            "int32_t volume_factor = static_cast<int32_t>(pow(static_cast<double>(output_volume_.load()) / 100.0, 2) * 65536);",
            "const uint32_t vol = static_cast<uint32_t>(std::clamp(output_volume_.load(), 0, 100));\n"
            "    int32_t volume_factor = static_cast<int32_t>((vol * vol * 55100u) / 10000u);",
            "bt_audio_codec peak headroom",
        )
        txt = txt.replace(
            "    std::vector<int32_t>().swap(write_scratch_);",
            "    std::vector<int32_t>().swap(write_scratch_);\n    std::vector<int32_t>().swap(read_scratch_);",
            1,
        )
        txt = txt.replace(
            "    std::vector<int32_t> bit32_buffer(static_cast<size_t>(samples));\n"
            "    const auto err =\n"
            "        i2s_channel_read(rx_handle_, bit32_buffer.data(), size_t(samples) * sizeof(int32_t), &bytes_read, 250);",
            "    read_scratch_.resize(static_cast<size_t>(samples));\n"
            "    const auto err =\n"
            "        i2s_channel_read(rx_handle_, read_scratch_.data(), size_t(samples) * sizeof(int32_t), &bytes_read, 250);",
            1,
        )
        txt = txt.replace(
            "int32_t value = bit32_buffer[static_cast<size_t>(i)] >> 12;",
            "int32_t value = read_scratch_[static_cast<size_t>(i)] >> 12;",
            1,
        )
        bt_codec_cc.write_text(txt, encoding="utf-8")

    # Skip redundant NVS flash writes in AudioCodec::SetOutputVolume (flash cache locks freeze I2S/SPI!)
    audio_codec_cc = stage_dir / "main" / "boards" / "common" / "audio" / "audio_codec.cc"
    if audio_codec_cc.exists():
        txt = audio_codec_cc.read_text(encoding="utf-8")
        txt = replace_req(
            txt,
            "void AudioCodec::SetOutputVolume(int volume) {\n    const int previous = output_volume_.exchange(volume);",
            "void AudioCodec::SetOutputVolume(int volume) {\n    if (output_volume_.load() == volume) {\n        return;\n    }\n    const int previous = output_volume_.exchange(volume);",
            "audio_codec skip duplicate NVS volume write",
        )
        audio_codec_cc.write_text(txt, encoding="utf-8")

    # Verify real hardware CPU clock when boosting to Active/Special (320 MHz) so light-sleep wake never leaves CPU stale
    pwr_cpu_cc = stage_dir / "main" / "sysmgmt" / "power" / "policy" / "power_policy_cpu.cc"
    if pwr_cpu_cc.exists():
        txt = pwr_cpu_cc.read_text(encoding="utf-8")
        txt = txt.replace(
            "    if (s_cpu_applied_mhz == mhz) {\n"
            "        return ESP_OK;\n"
            "    }",
            "    if (s_cpu_applied_mhz == mhz && (mhz <= 80 || power_hw_cpu_freq_get() == mhz)) {\n"
            "        return ESP_OK;\n"
            "    }",
            1,
        )
        pwr_cpu_cc.write_text(txt, encoding="utf-8")

    # Wake LVGL tick immediately when Display::SetPanelBusy(false) clears panel hardware lock.
    disp_cc = stage_dir / "main" / "ui" / "common" / "drawing" / "display.cc"
    if disp_cc.exists():
        d_txt = disp_cc.read_text(encoding="utf-8")
        old_busy = (
            "void Display::SetPanelBusy(bool busy) {\n"
            "    s_panel_busy.store(busy, std::memory_order_release);\n"
            "}"
        )
        new_busy = (
            "void Display::SetPanelBusy(bool busy) {\n"
            "    const bool was_busy = s_panel_busy.exchange(busy, std::memory_order_acq_rel);\n"
            "    if (was_busy && !busy) {\n"
            "        extern void LvAdapterEpdiy_WakeTick();\n"
            "        LvAdapterEpdiy_WakeTick();\n"
            "    }\n"
            "}"
        )
        if old_busy in d_txt:
            d_txt = d_txt.replace(old_busy, new_busy, 1)
        d_txt = d_txt.replace(
            "        vTaskDelay(pdMS_TO_TICKS(5));",
            "        vTaskDelay(pdMS_TO_TICKS(10) > 0 ? pdMS_TO_TICKS(10) : 1);",
            1,
        )
        disp_cc.write_text(d_txt, encoding="utf-8")

    # LVGL touch callbacks (EPUB open + HarfBuzz + FreeType) execute on lv_epdiy_tick -> priority 7, 32 KB stack.
    # Widen L8 draw buffer from 64 -> 128 rows (2x upstream; keeps PSRAM contention low during EPD DMA).
    # Hand input & UI ticks exclusively to AvocadoOnDisplayTick() with touch-first ordering & instant IRQ wakeup.
    lv_epd = stage_dir / "main" / "ui" / "common" / "drawing" / "adapter" / "epdiy" / "lv_adapter_epdiy.cc"
    if lv_epd.exists():
        txt = lv_epd.read_text(encoding="utf-8")
        old_tick_task = (
            "static void DisplayTickTask(void* /*arg*/) {\n"
            "    while (true) {\n"
            "        auto* d = LvAdapterEpdiy::Instance();\n"
            "        if (d != nullptr) {\n"
            "            d->Tick();\n"
            "        }\n"
            "        vTaskDelay(pdMS_TO_TICKS(10));\n"
            "    }\n"
            "}"
        )
        new_tick_task = (
            "static TaskHandle_t s_tick_task = nullptr;\n"
            "static std::atomic<bool> s_wake_refr_timer{false};\n"
            "static std::atomic<uint32_t> s_lv_next_wait_ms{10};\n\n"
            "void LvAdapterEpdiy_WakeTick() {\n"
            "    s_wake_refr_timer.store(true, std::memory_order_release);\n"
            "    if (s_tick_task != nullptr) {\n"
            "        xTaskNotifyGive(s_tick_task);\n"
            "    }\n"
            "}\n\n"
            "extern \"C\" void LvAdapterEpdiy_WakeTickC(void) { LvAdapterEpdiy_WakeTick(); }\n\n"
            "static void DisplayTickTask(void* /*arg*/) {\n"
            "    extern uint32_t AvocadoSuggestedIdleMs();\n"
            "    while (true) {\n"
            "        auto* d = LvAdapterEpdiy::Instance();\n"
            "        if (d != nullptr) {\n"
            "            d->Tick();\n"
            "        }\n"
            "        const uint32_t app_wait = AvocadoSuggestedIdleMs();\n"
            "        const uint32_t lv_wait = s_lv_next_wait_ms.load(std::memory_order_relaxed);\n"
            "        uint32_t wait_ms = std::max<uint32_t>(10, std::min(app_wait > 0 ? app_wait : 10, lv_wait));\n"
            "        if (touch_input_has_pending_edges()) {\n"
            "            wait_ms = 10;\n"
            "        }\n"
            "        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms));\n"
            "    }\n"
            "}"
        )
        txt = replace_req(txt, old_tick_task, new_tick_task, "lv_adapter_epdiy DisplayTickTask")
        # Remove unnecessary touch_input_has_pending_edges() busy-yield spin if old patch ran or match cleaned block directly
        txt = txt.replace(
            "        if (touch_input_has_pending_edges()) {\n"
            "            taskYIELD();\n"
            "            continue;\n"
            "        }\n",
            "",
            1,
        )
        txt = replace_req(
            txt,
            "    explicit LvAdapterEpdiyUiRenderGuard(bool wait) {\n"
            "        const int64_t deadline = esp_timer_get_time() + 10000000;\n"
            "        while (!EpdTryBeginUiRender()) {\n"
            "            if (!wait) {\n"
            "                return;\n"
            "            }\n"
            "            if (esp_timer_get_time() >= deadline) {\n"
            "                ESP_LOGE(TAG, \"display rendering admission timeout\");\n"
            "                return;\n"
            "            }\n"
            "            vTaskDelay(1);\n"
            "        }\n"
            "        acquired_ = true;\n"
            "    }",
            "    explicit LvAdapterEpdiyUiRenderGuard(bool wait) {\n"
            "        if (!wait) {\n"
            "            acquired_ = EpdTryBeginUiRender();\n"
            "            return;\n"
            "        }\n"
            "        acquired_ = EpdWaitUiRenderSlot(esp_timer_get_time() + 10000000);\n"
            "        if (!acquired_) {\n"
            "            ESP_LOGE(TAG, \"display rendering admission timeout\");\n"
            "        }\n"
            "    }",
            "lv_adapter_epdiy UiRenderGuard notify",
        )
        txt = replace_req(
            txt,
            "    lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_I1);",
            "    lv_display_set_color_format(s_disp, EpdVisibleContentNeedsGray(s_disp) ? LV_COLOR_FORMAT_L8 : LV_COLOR_FORMAT_I1);",
            "lv_adapter_epdiy direct L8 init",
        )
        txt = replace_req(
            txt,
            "    for (int ly = 0; ly < draw_h; ++ly) {\n"
            "        const int px = ly + top;\n"
            "        if (px < 0 || px >= fb_w) {\n"
            "            continue;\n"
            "        }\n"
            "        const uint8_t* row = img.pixels.data() + static_cast<size_t>(ly * img.height / draw_h) * img.width;\n"
            "        for (int lx = 0; lx < draw_w; ++lx) {\n"
            "            const int py = EPD_LOGICAL_W - 1 - (lx + left);\n"
            "            if (py < 0 || py >= fb_h) {\n"
            "                continue;\n"
            "            }\n"
            "            FbPutNative(fb, px, py, row[lx * img.width / draw_w], fb_w);\n"
            "        }\n"
            "        if ((ly & 63) == 0) {\n"
            "            taskYIELD();\n"
            "        }\n"
            "    }",
            "    const int fb_stride = fb_w / 2;\n"
            "    const int lx_lo = std::max(0, EPD_LOGICAL_W - fb_h - left);\n"
            "    const int lx_hi = std::min(draw_w, EPD_LOGICAL_W - left);\n"
            "    if (lx_lo < lx_hi) {\n"
            "        std::vector<int> map_x(static_cast<size_t>(lx_hi - lx_lo));\n"
            "        for (int lx = lx_lo; lx < lx_hi; ++lx) {\n"
            "            map_x[static_cast<size_t>(lx - lx_lo)] = lx * img.width / draw_w;\n"
            "        }\n"
            "        for (int ly = 0; ly < draw_h;) {\n"
            "            const int px = ly + top;\n"
            "            if (px < 0 || px >= fb_w) {\n"
            "                ++ly;\n"
            "                continue;\n"
            "            }\n"
            "            const uint8_t* row0 = img.pixels.data() + static_cast<size_t>(ly * img.height / draw_h) * img.width;\n"
            "            if ((px & 1) == 0 && (ly + 1) < draw_h && (px + 1) < fb_w) {\n"
            "                const uint8_t* row1 = img.pixels.data() + static_cast<size_t>((ly + 1) * img.height / draw_h) * img.width;\n"
            "                const int col_byte = px >> 1;\n"
            "                for (int lx = lx_lo; lx < lx_hi; ++lx) {\n"
            "                    const int sx = map_x[static_cast<size_t>(lx - lx_lo)];\n"
            "                    const int py = EPD_LOGICAL_W - 1 - (lx + left);\n"
            "                    fb[py * fb_stride + col_byte] =\n"
            "                        static_cast<uint8_t>((kEpdL8GrayLut[row1[sx]] << 4) | kEpdL8GrayLut[row0[sx]]);\n"
            "                }\n"
            "                ly += 2;\n"
            "            } else {\n"
            "                for (int lx = lx_lo; lx < lx_hi; ++lx) {\n"
            "                    const int sx = map_x[static_cast<size_t>(lx - lx_lo)];\n"
            "                    const int py = EPD_LOGICAL_W - 1 - (lx + left);\n"
            "                    FbPutNative(fb, px, py, row0[sx], fb_w);\n"
            "                }\n"
            "                ++ly;\n"
            "            }\n"
            "            if ((ly & 63) <= 1) {\n"
            "                taskYIELD();\n"
            "            }\n"
            "        }\n"
            "    }",
            "lv_adapter_epdiy BlitL8ToEpdFullScreen zero-div paired",
        )
        txt = replace_req(
            txt,
            'FirmwareCreateTask(DisplayTickTask, "lv_epdiy_tick", 16 * 1024, nullptr, 2, nullptr, 1, 0)',
            'FirmwareCreateTask(DisplayTickTask, "lv_epdiy_tick", 32 * 1024, nullptr, 7, &s_tick_task, 1, 0)',
            "lv_adapter_epdiy tick task prio 7",
        )
        # Fast-path LV_EVENT_REFR_START: skip 3 redundant lv_obj_update_layout() walks once format is already L8.
        old_refr_start = (
            "            auto* display = static_cast<lv_display_t*>(lv_event_get_target(event));\n"
            "            auto* root = lv_display_get_screen_active(display);\n"
            "            if (!root) {\n"
            "                return;\n"
            "            }\n"
            "            lv_obj_update_layout(root);\n"
            "            lv_obj_update_layout(lv_display_get_layer_top(display));\n"
            "            lv_obj_update_layout(lv_display_get_layer_sys(display));\n"
            "            const auto format = EpdVisibleContentNeedsGray(display) ? LV_COLOR_FORMAT_L8 : LV_COLOR_FORMAT_I1;\n"
            "            if (format == lv_display_get_color_format(display)) {\n"
            "                return;\n"
            "            }"
        )
        new_refr_start = (
            "            auto* display = static_cast<lv_display_t*>(lv_event_get_target(event));\n"
            "            const auto format = EpdVisibleContentNeedsGray(display) ? LV_COLOR_FORMAT_L8 : LV_COLOR_FORMAT_I1;\n"
            "            if (format == lv_display_get_color_format(display)) {\n"
            "                return;\n"
            "            }\n"
            '            auto* root = lv_display_get_screen_active(display);\n'
            '            if (!root) {\n'
            '                return;\n'
            '            }\n'
            '            auto* top = lv_display_get_layer_top(display);\n'
            '            auto* sys = lv_display_get_layer_sys(display);\n'
            '            lv_obj_update_layout(root);\n'
            '            if (top && lv_obj_get_child_count(top) > 0 && !lv_obj_has_flag(top, LV_OBJ_FLAG_HIDDEN)) {\n'
            '                lv_obj_update_layout(top);\n'
            '            }\n'
            '            if (sys && lv_obj_get_child_count(sys) > 0 && !lv_obj_has_flag(sys, LV_OBJ_FLAG_HIDDEN)) {\n'
            '                lv_obj_update_layout(sys);\n'
            '            }'
        )
        txt = replace_req(txt, old_refr_start, new_refr_start, "lv_adapter_epdiy REFR_START fastpath")
        txt = replace_req(
            txt,
            '            } else {\n'
            '                lv_obj_invalidate(root);\n'
            '                lv_obj_invalidate(lv_display_get_layer_top(display));\n'
            '                lv_obj_invalidate(lv_display_get_layer_sys(display));\n'
            '            }',
            '            } else {\n'
            '                lv_obj_invalidate(root);\n'
            '                auto* top_l = lv_display_get_layer_top(display);\n'
            '                auto* sys_l = lv_display_get_layer_sys(display);\n'
            '                if (top_l && lv_obj_get_child_count(top_l) > 0 && !lv_obj_has_flag(top_l, LV_OBJ_FLAG_HIDDEN)) {\n'
            '                    lv_obj_invalidate(top_l);\n'
            '                }\n'
            '                if (sys_l && lv_obj_get_child_count(sys_l) > 0 && !lv_obj_has_flag(sys_l, LV_OBJ_FLAG_HIDDEN)) {\n'
            '                    lv_obj_invalidate(sys_l);\n'
            '                }\n'
            '            }',
            "lv_adapter_epdiy skip empty layer invalidation",
        )
        # Increase LVGL pointer scroll_limit from 10 px -> 28 px (2.4 mm @ 297 PPI) so slight finger jitter on taps never swallows clicks
        txt = replace_req(
            txt,
            "    lv_indev_set_display(indev, s_disp);\n    LvAdapterEpdiy_TouchBind();",
            "    lv_indev_set_display(indev, s_disp);\n    lv_indev_set_mode(indev, LV_INDEV_MODE_EVENT);\n    lv_indev_set_scroll_limit(indev, 28);\n    lv_indev_set_gesture_min_distance(indev, 32);\n    LvAdapterEpdiy_TouchBind();",
            "lv_adapter_epdiy scroll_limit 28",
        )
        txt = replace_req(
            txt,
            "static bool BlitL8ToEpdFullScreen(const RasterImage& img) {",
            '__attribute__((optimize("O2"))) static bool BlitL8ToEpdFullScreen(const RasterImage& img) {',
            "lv_adapter_epdiy BlitL8ToEpdFullScreen O2",
        )
        txt = replace_req(
            txt,
            "    if (fb == nullptr || img.empty()) {\n"
            "        return false;\n"
            "    }\n"
            "    memset(fb, 0xFF, static_cast<size_t>(epd_width() / 2) * epd_height());",
            "    if (fb == nullptr || img.empty()) {\n"
            "        return false;\n"
            "    }\n"
            "    memset(fb, 0xFF, static_cast<size_t>(epd_width() / 2) * epd_height());\n"
            "    EpdMarkRenderDirtyRows(0, epd_height() - 1);",
            "lv_adapter_epdiy BlitL8 dirty mark",
        )
        txt = replace_req(
            txt,
            "    if (lv_display_get_color_format(disp) == LV_COLOR_FORMAT_I1) {\n"
            "        blit_i1_area_to_epdiy(px_map, area, fb, disp_w, disp_h);\n"
            "    } else {\n"
            "        blit_l8_area_to_epdiy(px_map, area, fb, disp_w, disp_h);\n"
            "    }",
            "    int dpx0, dpy0, dpx1, dpy1;\n"
            "    DisplayUiLogicalToPanel(std::max<int>(area->x1, 0), std::max<int>(area->y1, 0), &dpx0, &dpy0);\n"
            "    DisplayUiLogicalToPanel(std::min<int>(area->x2, disp_w - 1), std::min<int>(area->y2, disp_h - 1), &dpx1, &dpy1);\n"
            "    EpdMarkRenderDirtyRows(std::min(dpy0, dpy1), std::max(dpy0, dpy1));\n"
            "    if (lv_display_get_color_format(disp) == LV_COLOR_FORMAT_I1) {\n"
            "        blit_i1_area_to_epdiy(px_map, area, fb, disp_w, disp_h);\n"
            "    } else {\n"
            "        blit_l8_area_to_epdiy(px_map, area, fb, disp_w, disp_h);\n"
            "    }",
            "lv_adapter_epdiy flush_cb mark dirty rows",
        )
        txt = replace_req(
            txt,
            "        if (uint8_t* fb = EpdRenderBuffer()) {\n"
            "            memset(fb, 0xFF, static_cast<size_t>(epd_width() / 2) * epd_height());\n"
            "        }",
            "        if (uint8_t* fb = EpdRenderBuffer()) {\n"
            "            memset(fb, 0xFF, static_cast<size_t>(epd_width() / 2) * epd_height());\n"
            "            EpdMarkRenderDirtyRows(0, epd_height() - 1);\n"
            "        }",
            "lv_adapter_epdiy refresh clear mark dirty",
        )
        txt = replace_req(
            txt,
            "    if (uint8_t* fb = EpdRenderBuffer()) {\n"
            "        memset(fb, 0xFF, static_cast<size_t>(epd_width() / 2) * epd_height());\n"
            "    }",
            "    if (uint8_t* fb = EpdRenderBuffer()) {\n"
            "        memset(fb, 0xFF, static_cast<size_t>(epd_width() / 2) * epd_height());\n"
            "        EpdMarkRenderDirtyRows(0, epd_height() - 1);\n"
            "    }",
            "lv_adapter_epdiy wake clear mark dirty",
        )
        old_draw_buf = (
            '    constexpr uint32_t kDrawRows = 64;\n'
            '    const uint32_t max_stride =\n'
            '        lv_draw_buf_width_to_stride(std::max(DISPLAY_WIDTH, DISPLAY_HEIGHT), LV_COLOR_FORMAT_L8);\n'
            '    const size_t binary_bytes =\n'
            '        LV_COLOR_INDEXED_PALETTE_SIZE(LV_COLOR_FORMAT_I1) * sizeof(lv_color32_t) +\n'
            '        std::max(size_t(lv_draw_buf_width_to_stride(DISPLAY_WIDTH, LV_COLOR_FORMAT_I1)) * DISPLAY_HEIGHT,\n'
            '                 size_t(lv_draw_buf_width_to_stride(DISPLAY_HEIGHT, LV_COLOR_FORMAT_I1)) * DISPLAY_WIDTH);\n'
            '    // Retain a full I1 frame for fast ordinary pages; gray reuses this allocation.\n'
            '    const size_t buf_size = std::max<size_t>(binary_bytes, size_t(max_stride) * size_t(kDrawRows));\n'
            '    uint8_t* buf1 = (uint8_t*)heap_caps_malloc(buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);\n'
            '    if (buf1 == nullptr) {\n'
            '        buf1 = (uint8_t*)heap_caps_malloc(buf_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);\n'
            '    }'
        )
        new_draw_buf = (
            '    constexpr uint32_t kDrawRows = 128;\n'
            '    constexpr uint32_t kSramRows = 32;\n'
            '    const uint32_t max_stride =\n'
            '        lv_draw_buf_width_to_stride(std::max(DISPLAY_WIDTH, DISPLAY_HEIGHT), LV_COLOR_FORMAT_L8);\n'
            '    const size_t binary_bytes =\n'
            '        LV_COLOR_INDEXED_PALETTE_SIZE(LV_COLOR_FORMAT_I1) * sizeof(lv_color32_t) +\n'
            '        std::max(size_t(lv_draw_buf_width_to_stride(DISPLAY_WIDTH, LV_COLOR_FORMAT_I1)) * DISPLAY_HEIGHT,\n'
            '                 size_t(lv_draw_buf_width_to_stride(DISPLAY_HEIGHT, LV_COLOR_FORMAT_I1)) * DISPLAY_WIDTH);\n'
            '    const size_t sram_bytes = std::min<size_t>(binary_bytes, size_t(max_stride) * size_t(kSramRows));\n'
            '    const size_t spiram_bytes = std::max<size_t>(binary_bytes, size_t(max_stride) * size_t(kDrawRows));\n'
            '    size_t buf_size = spiram_bytes;\n'
            '    uint8_t* buf1 = nullptr;\n'
            '    if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= sram_bytes + 64u * 1024u) {\n'
            '        buf1 = (uint8_t*)heap_caps_malloc(sram_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);\n'
            '        if (buf1 != nullptr) {\n'
            '            buf_size = sram_bytes;\n'
            '        }\n'
            '    }\n'
            '    if (buf1 == nullptr) {\n'
            '        buf1 = (uint8_t*)heap_caps_malloc(spiram_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);\n'
            '        if (buf1 != nullptr) {\n'
            '            buf_size = spiram_bytes;\n'
            '        }\n'
            '    }\n'
            '    if (buf1 == nullptr) {\n'
            '        buf1 = (uint8_t*)heap_caps_malloc(sram_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);\n'
            '        if (buf1 != nullptr) {\n'
            '            buf_size = sram_bytes;\n'
            '        }\n'
            '    }'
        )
        txt = replace_req(txt, old_draw_buf, new_draw_buf, "lv_adapter_epdiy SRAM draw buffer + headroom")
        txt = replace_req(
            txt,
            'static mmap_assets_handle_t s_resources = nullptr;',
            'static mmap_assets_handle_t s_resources = nullptr;\n'
            'struct EpdResIndexEntry {\n'
            '    const char* name;\n'
            '    const uint8_t* mem;\n'
            '    size_t size;\n'
            '};\n'
            'static std::vector<EpdResIndexEntry> s_resource_index;',
            "lv_adapter_epdiy resource index decl",
        )
        txt = replace_req(
            txt,
            '    esp_err_t err = mmap_assets_new(&mmap_cfg, &s_resources);\n'
            '    if (err != ESP_OK) {\n'
            '        ESP_LOGE(TAG, "mmap_assets_new failed: %s", esp_err_to_name(err));\n'
            '        return false;\n'
            '    }',
            '    esp_err_t err = mmap_assets_new(&mmap_cfg, &s_resources);\n'
            '    if (err != ESP_OK) {\n'
            '        ESP_LOGE(TAG, "mmap_assets_new failed: %s", esp_err_to_name(err));\n'
            '        return false;\n'
            '    }\n'
            '    s_resource_index.clear();\n'
            '    const int res_n = mmap_assets_get_stored_files(s_resources);\n'
            '    s_resource_index.reserve(res_n);\n'
            '    for (int ri = 0; ri < res_n; ++ri) {\n'
            '        const char* rname = mmap_assets_get_name(s_resources, ri);\n'
            '        const uint8_t* rmem = mmap_assets_get_mem(s_resources, ri);\n'
            '        const int rsz = mmap_assets_get_size(s_resources, ri);\n'
            '        if (rname && rmem && rsz > 0) {\n'
            '            s_resource_index.push_back({rname, rmem, static_cast<size_t>(rsz)});\n'
            '        }\n'
            '    }\n'
            '    std::sort(s_resource_index.begin(), s_resource_index.end(),\n'
            '              [](const EpdResIndexEntry& a, const EpdResIndexEntry& b) { return std::strcmp(a.name, b.name) < 0; });',
            "lv_adapter_epdiy sorted resource index",
        )
        txt = replace_req(
            txt,
            '    const int n = mmap_assets_get_stored_files(s_resources);\n'
            '    for (int i = 0; i < n; ++i) {\n'
            '        const char* nm = mmap_assets_get_name(s_resources, i);\n'
            '        if (nm == nullptr || std::strcmp(nm, name) != 0) {\n'
            '            continue;\n'
            '        }\n'
            '        const uint8_t* p = mmap_assets_get_mem(s_resources, i);\n'
            '        const int sz = mmap_assets_get_size(s_resources, i);\n'
            '        if (p == nullptr || sz <= 0) {\n'
            '            return false;\n'
            '        }\n'
            '        *mem = p;\n'
            '        *size = static_cast<size_t>(sz);\n'
            '        return true;\n'
            '    }\n'
            '    return false;',
            '    auto it = std::lower_bound(\n'
            '        s_resource_index.begin(), s_resource_index.end(), name,\n'
            '        [](const EpdResIndexEntry& e, const char* key) { return std::strcmp(e.name, key) < 0; });\n'
            '    if (it != s_resource_index.end() && std::strcmp(it->name, name) == 0) {\n'
            '        *mem = it->mem;\n'
            '        *size = it->size;\n'
            '        return true;\n'
            '    }\n'
            '    return false;',
            "lv_adapter_epdiy TryGetResource binary search",
        )
        old_tick_block = (
            "            VkKey_DrainTouch();\n"
            "            PagerKey_Drain();\n"
            "            UiInputPoll();\n"
            "            if (touch_input_has_pending_edges()) {\n"
            "                for (auto* input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input)) {\n"
            "                    if (lv_indev_get_type(input) == LV_INDEV_TYPE_POINTER && lv_indev_get_display(input) == s_disp) {\n"
            "                        lv_indev_read(input);\n"
            "                    }\n"
            "                }\n"
            "                HapticUseInputPress(0);\n"
            "            }"
        )
        new_tick_block = (
            "            auto drain_touch = [&]() {\n"
            "                if (!touch_input_has_pending_edges()) return;\n"
            "                while (touch_input_has_pending_edges()) {\n"
            "                    for (auto* input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input)) {\n"
            "                        if (lv_indev_get_type(input) == LV_INDEV_TYPE_POINTER && lv_indev_get_display(input) == s_disp) {\n"
            "                            lv_indev_read(input);\n"
            "                        }\n"
            "                    }\n"
            "                }\n"
            "                HapticUseInputPress(0);\n"
            "                if (lv_timer_t* rt = lv_display_get_refr_timer(s_disp)) {\n"
            "                    lv_timer_ready(rt);\n"
            "                }\n"
            "            };\n"
            "            drain_touch();\n"
            "            extern void AvocadoOnDisplayTick();\n"
            "            AvocadoOnDisplayTick();\n"
            "            drain_touch();"
        )
        txt = replace_req(txt, old_tick_block, new_tick_block, "lv_adapter_epdiy AvocadoOnDisplayTick")
        txt = replace_req(
            txt,
            "        const int64_t t0 = esp_timer_get_time();\n        lv_timer_handler();",
            "        if (s_wake_refr_timer.exchange(false, std::memory_order_acq_rel) && s_disp != nullptr) {\n"
            "            if (lv_timer_t* rt = lv_display_get_refr_timer(s_disp)) {\n"
            "                lv_timer_ready(rt);\n"
            "            }\n"
            "        }\n"
            "        const int64_t t0 = esp_timer_get_time();\n"
            "        const uint32_t lv_wait = lv_timer_handler();\n"
            "        s_lv_next_wait_ms.store(lv_wait, std::memory_order_relaxed);\n"
            "        extern void AvocadoFlushPendingHaptic();\n"
            "        AvocadoFlushPendingHaptic();",
            "lv_adapter_epdiy Tick wake refr",
        )
        txt = replace_req(
            txt,
            "    lv_obj_t* startup = DisplayUiCreateStartup(true, true, cellular_hardware, boot_resume_factory_);\n"
            "    if (!startup) {\n"
            "        return false;\n"
            "    }\n"
            "    if (boot_resume_factory_) {\n"
            "        FreezeFlush(true);\n"
            "    }\n"
            "    lv_screen_load(startup);\n"
            "    if (!boot_resume_factory_ && !RefreshDisplayNow(s_disp, true)) {\n"
            "        return false;\n"
            "    }",
            "    (void)cellular_hardware;\n"
            "    lv_obj_t* startup = lv_obj_create(nullptr);\n"
            "    if (!startup) {\n"
            "        return false;\n"
            "    }\n"
            "    if (boot_resume_factory_) {\n"
            "        FreezeFlush(true);\n"
            "    }\n"
            "    lv_screen_load(startup);",
            "lv_adapter_epdiy skip startup splash",
        )
        txt = replace_req(
            txt,
            "    powering_off_ = true;\n"
            "    for (lv_indev_t* indev = lv_indev_get_next(nullptr); indev != nullptr; indev = lv_indev_get_next(indev)) {\n"
            "        lv_indev_enable(indev, false);\n"
            "    }\n"
            "    if (!DisplayUiPreparePowerOff()) {",
            "    powering_off_ = true;\n"
            "    for (lv_indev_t* indev = lv_indev_get_next(nullptr); indev != nullptr; indev = lv_indev_get_next(indev)) {\n"
            "        lv_indev_enable(indev, false);\n"
            "    }\n"
            "    extern bool AvocadoShouldPreserveSleepOnPowerOff();\n"
            "    if (AvocadoShouldPreserveSleepOnPowerOff()) {\n"
            "        FreezeFlush(true);\n"
            "        return true;\n"
            "    }\n"
            "    if (!DisplayUiPreparePowerOff()) {",
            "lv_adapter_epdiy poweroff preserve",
        )
        # Strip unreachable #else ShowPoweredOffScreen() + TryDecodeShutdownBuiltin (drops bg_shutdown_*.a2i1.z ~18.6 KB)
        sd_start = txt.find("static bool TryDecodeShutdownFromSd(RasterImage& out) {")
        sd_end = txt.find("LvAdapterEpdiy* LvAdapterEpdiy::Instance() {")
        if sd_start != -1 and sd_end > sd_start:
            txt = txt[:sd_start] + txt[sd_end:]
        po_start = txt.find("#endif\n    if (Wallpaper_IsOverlay(false)) {\n        PrepareWallpaperOverlay();")
        po_end = txt.find("\nvoid LvAdapterEpdiy::CancelPowerOff() {")
        if po_start != -1 and po_end > po_start:
            txt = txt[:po_start] + "#endif\n    return false;\n}" + txt[po_end:]
        lv_epd.write_text(txt, encoding="utf-8")

    # FT6336U touch driver fixes:
    # 1) Tolerate transient I2C1 contention (don't cancel a live tap on a single timeout/NACK)
    # 2) Recover ultra-fast single-sample FT_EVENT_UP taps (synthesize clean press + release)
    # 3) Lower idle I2C1 poll rate 20ms -> 250ms (IRQ wakes instantly on finger down!)
    ft_c = stage_dir / "main" / "boards" / "common" / "input" / "touch" / "ft6336u" / "touch_input.c"
    if ft_c.exists():
        txt = ft_c.read_text(encoding="utf-8")
        txt = txt.replace(
            "static uint32_t s_read_errors;",
            "static uint32_t s_read_errors;\nstatic uint8_t s_consec_read_errors = 0;\nstatic bool s_up_tap_latched = false;\nstatic bool s_hibernated = false;",
            1,
        )
        old_err = (
            "        ++s_read_errors;\n"
            "        const int64_t now = esp_timer_get_time();\n"
            "        if (!s_error_log_us || now - s_error_log_us >= 2000000) {\n"
            "            s_error_log_us = now;\n"
            "            ESP_LOGW(TAG, \"operation=sample stage=i2c result=cancelled code=%d count=%lu pressed=%d\",\n"
            "                     read_result, (unsigned long)s_read_errors, s_finger_down);\n"
            "        }\n"
            "        release_touch_sample(true);\n"
            "        return;\n"
            "    }\n"
            "    const int n = buf[0] & 0x0F;\n"
            "    if (n == 0 || n > 2) {\n"
            "        release_touch_sample(n > 2);\n"
            "        return;\n"
            "    }\n\n"
            "    const int ev = (buf[1] >> 6) & 0x03;\n"
            "    if (ev != FT_EVENT_DOWN && ev != FT_EVENT_CONTACT) {\n"
            "        release_touch_sample(ev != FT_EVENT_UP);\n"
            "        return;\n"
            "    }"
        )
        new_err = (
            "        ++s_read_errors;\n"
            "        if (s_consec_read_errors < 255) ++s_consec_read_errors;\n"
            "        const int64_t now = esp_timer_get_time();\n"
            "        if (!s_error_log_us || now - s_error_log_us >= 2000000) {\n"
            "            s_error_log_us = now;\n"
            "            ESP_LOGW(TAG, \"operation=sample stage=i2c result=retry code=%d consec=%u count=%lu pressed=%d\",\n"
            "                     read_result, (unsigned)s_consec_read_errors, (unsigned long)s_read_errors, s_finger_down);\n"
            "        }\n"
            "        if (s_consec_read_errors >= 3) {\n"
            "            release_touch_sample(true);\n"
            "        }\n"
            "        return;\n"
            "    }\n"
            "    s_consec_read_errors = 0;\n"
            "    const int n = buf[0] & 0x0F;\n"
            "    if (n == 0 || n > 2) {\n"
            "        if (n == 0) s_up_tap_latched = false;\n"
            "        release_touch_sample(n > 2);\n"
            "        return;\n"
            "    }\n\n"
            "    const int ev = (buf[1] >> 6) & 0x03;\n"
            "    if (ev != FT_EVENT_DOWN && ev != FT_EVENT_CONTACT) {\n"
            "        if (ev == FT_EVENT_UP && n == 1 && !s_finger_down && !s_drop_until_release && !s_up_tap_latched) {\n"
            "            const int up_raw_x = ((buf[1] & 0x0F) << 8) | buf[2];\n"
            "            const int up_raw_y = ((buf[3] & 0x0F) << 8) | buf[4];\n"
            "            if (up_raw_x > 0 || up_raw_y > 0) {\n"
            "                s_up_tap_latched = true;\n"
            "                int up_lx = 0, up_ly = 0;\n"
            "                map_to_logical(up_raw_x, up_raw_y, &up_lx, &up_ly);\n"
            "                uint32_t ctx = 0;\n"
            "                if (s_sample_cb != NULL) {\n"
            "                    ctx = s_sample_cb(TouchInputSamplePressed, up_raw_x, up_raw_y, up_lx, up_ly);\n"
            "                }\n"
            "                publish_ui(true, up_lx, up_ly, up_raw_x, up_raw_y, ctx);\n"
            "                publish_ui(false, 0, 0, 0, 0, 0);\n"
            "                if (s_sample_cb != NULL) {\n"
            "                    s_sample_cb(TouchInputSampleReleased, 0, 0, 0, 0);\n"
            "                }\n"
            "                return;\n"
            "            }\n"
            "        }\n"
            "        release_touch_sample(ev != FT_EVENT_UP);\n"
            "        return;\n"
            "    }\n"
            "    s_up_tap_latched = false;"
        )
        if old_err in txt:
            txt = txt.replace(old_err, new_err, 1)
        txt = txt.replace(
            "const TickType_t wait = pdMS_TO_TICKS(s_finger_down ? TOUCH_FEED_MS : 20);",
            "const TickType_t wait = s_finger_down ? pdMS_TO_TICKS(TOUCH_FEED_MS) : portMAX_DELAY;",
            1,
        )
        txt = txt.replace(
            "            vTaskDelay(pdMS_TO_TICKS(TOUCH_FEED_MS));\n            continue;\n        }\n        // IRQ is a latency hint.",
            "            xSemaphoreTake(s_irq_sem, portMAX_DELAY);\n            continue;\n        }\n        // IRQ is a latency hint.",
            1,
        )
        txt = txt.replace(
            "    if (edge_resume && s_irq_sem != NULL && gpio_get_level(TOUCH_INT_PIN) == 0) {\n        xSemaphoreGive(s_irq_sem);\n    }",
            "    if (edge_resume && s_irq_sem != NULL && (s_finger_down || gpio_get_level(TOUCH_INT_PIN) == 0)) {\n        xSemaphoreGive(s_irq_sem);\n    }",
            1,
        )
        txt = txt.replace(
            "#define FT_REG_INT_MODE 0xA4",
            "#define FT_REG_INT_MODE 0xA4\n#define FT_REG_PMODE 0xA5",
            1,
        )
        if "touch_input_set_hibernate" not in txt:
            hib_fn = (
                "\nstatic uint32_t s_hibernate_gen = 0;\n"
                "static void touch_wake_task(void* arg) {\n"
                "    const uint32_t gen = (uint32_t)(uintptr_t)arg;\n"
                "    epd_board_adapter_tp_reset();\n"
                "    bool still_want = false;\n"
                "    portENTER_CRITICAL(&s_mux);\n"
                "    still_want = (!s_hibernated && s_hibernate_gen == gen);\n"
                "    portEXIT_CRITICAL(&s_mux);\n"
                "    if (still_want) {\n"
                "        ft_write(FT_REG_INT_MODE, 0x00);\n"
                "        touch_input_discard_pending();\n"
                "        touch_input_set_feed_paused(false);\n"
                "        if (s_irq_sem != NULL && gpio_get_level(TOUCH_INT_PIN) == 0) {\n"
                "            xSemaphoreGive(s_irq_sem);\n"
                "        }\n"
                "    } else {\n"
                "        bool need_rehib = false;\n"
                "        portENTER_CRITICAL(&s_mux);\n"
                "        need_rehib = (s_hibernated && s_hibernate_gen == gen);\n"
                "        portEXIT_CRITICAL(&s_mux);\n"
                "        if (need_rehib) {\n"
                "            ft_write(FT_REG_PMODE, 0x03);\n"
                "        }\n"
                "    }\n"
                "    vTaskDelete(NULL);\n"
                "}\n\n"
                "void touch_input_set_hibernate(bool hibernate) {\n"
                "    if (!s_ok) {\n"
                "        return;\n"
                "    }\n"
                "    uint32_t gen = 0;\n"
                "    bool changed = false;\n"
                "    portENTER_CRITICAL(&s_mux);\n"
                "    if (s_hibernated != hibernate) {\n"
                "        s_hibernated = hibernate;\n"
                "        gen = ++s_hibernate_gen;\n"
                "        changed = true;\n"
                "    }\n"
                "    portEXIT_CRITICAL(&s_mux);\n"
                "    if (!changed) {\n"
                "        return;\n"
                "    }\n"
                "    if (hibernate) {\n"
                "        touch_input_set_feed_paused(true);\n"
                "        const esp_err_t err = ft_write(FT_REG_PMODE, 0x03);\n"
                "        if (err != ESP_OK) {\n"
                "            ESP_LOGW(TAG, \"FT6336U hibernate failed: %s\", esp_err_to_name(err));\n"
                "        }\n"
                "    } else {\n"
                "        // Reset FT6336U (~310 ms) asynchronously in PSRAM stack so EPD wakeup refresh starts immediately in parallel.\n"
                "        if (FirmwareCreateTask(touch_wake_task, \"tp_wake\", 3072, (void*)(uintptr_t)gen, 3, NULL, tskNO_AFFINITY,\n"
                "                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {\n"
                "            epd_board_adapter_tp_reset();\n"
                "            ft_write(FT_REG_INT_MODE, 0x00);\n"
                "            touch_input_discard_pending();\n"
                "            touch_input_set_feed_paused(false);\n"
                "            if (s_irq_sem != NULL && gpio_get_level(TOUCH_INT_PIN) == 0) {\n"
                "                xSemaphoreGive(s_irq_sem);\n"
                "            }\n"
                "        }\n"
                "    }\n"
                "}\n"
            )
            txt = txt.rstrip() + "\n" + hib_fn
        txt = txt.replace(
            "    s_overflow_log_us = s_error_log_us = 0;",
            "    s_overflow_log_us = s_error_log_us = 0;\n    s_consec_read_errors = 0;\n    s_up_tap_latched = false;\n    s_hibernated = false;",
            1,
        )
        txt = txt.replace("#define TOUCH_FEED_MS 10", "#define TOUCH_FEED_MS 20", 1)
        txt = replace_req(
            txt,
            "static void feed_one_sample(void) {\n"
            "    uint8_t buf[6] = {0};\n"
            "    esp_err_t read_result = ft_read(FT_REG_TD_STATUS, buf, sizeof(buf));\n"
            "    if (read_result == ESP_ERR_INVALID_STATE) {\n"
            "        return;  // Paused intentionally, not a touch-chip read failure.\n"
            "    }\n"
            "    if (read_result != ESP_OK) {",
            "static bool feed_one_sample(void) {\n"
            "    uint8_t buf[5] = {0};\n"
            "    esp_err_t read_result = ft_read(FT_REG_TD_STATUS, buf, sizeof(buf));\n"
            "    if (read_result == ESP_ERR_INVALID_STATE) {\n"
            "        return false;  // Paused intentionally, not a touch-chip read failure.\n"
            "    }\n"
            "    if (read_result != ESP_OK) {",
            "touch_input feed_one_sample signature",
        )
        txt = txt.replace(
            "        if (s_consec_read_errors >= 3) {\n"
            "            release_touch_sample(true);\n"
            "        }\n"
            "        return;\n"
            "    }",
            "        if (s_consec_read_errors >= 3) {\n"
            "            release_touch_sample(true);\n"
            "        }\n"
            "        return false;\n"
            "    }",
            1,
        )
        txt = txt.replace(
            "        release_touch_sample(n > 2);\n"
            "        return;\n"
            "    }",
            "        release_touch_sample(n > 2);\n"
            "        return true;\n"
            "    }",
            1,
        )
        txt = txt.replace(
            "                if (s_sample_cb != NULL) {\n"
            "                    s_sample_cb(TouchInputSampleReleased, 0, 0, 0, 0);\n"
            "                }\n"
            "                return;\n"
            "            }",
            "                if (s_sample_cb != NULL) {\n"
            "                    s_sample_cb(TouchInputSampleReleased, 0, 0, 0, 0);\n"
            "                }\n"
            "                return true;\n"
            "            }",
            1,
        )
        txt = txt.replace(
            "        release_touch_sample(ev != FT_EVENT_UP);\n"
            "        return;\n"
            "    }",
            "        release_touch_sample(ev != FT_EVENT_UP);\n"
            "        return true;\n"
            "    }",
            1,
        )
        txt = replace_req(
            txt,
            "    // sample_cb 可能已 set_ui_suppress（盖板键）\n"
            "    publish_ui(true, lx, ly, raw_x, raw_y, context);\n"
            "}",
            "    // sample_cb 可能已 set_ui_suppress（盖板键）\n"
            "    publish_ui(true, lx, ly, raw_x, raw_y, context);\n"
            "    return true;\n"
            "}",
            "touch_input feed_one_sample return true",
        )
        txt = replace_req(
            txt,
            "        feed_one_sample();\n"
            "        // 未读到触点但 INT 仍低时补采；按住阶段沿用周期，避免连续重复占用总线。\n"
            "        if (!s_finger_down && gpio_get_level(TOUCH_INT_PIN) == 0) {\n"
            "            feed_one_sample();\n"
            "        }",
            "        const bool sample_ok = feed_one_sample();\n"
            "        // 未读到触点但 INT 仍低时补采；I2C 失败时不连续重试以免加重拥堵。\n"
            "        if (sample_ok && !s_finger_down && gpio_get_level(TOUCH_INT_PIN) == 0) {\n"
            "            (void)feed_one_sample();\n"
            "        }",
            "touch_input gate retry on I2C failure",
        )
        ft_c.write_text(txt, encoding="utf-8")
    ft_h = stage_dir / "main" / "boards" / "common" / "input" / "touch" / "ft6336u" / "touch_input.h"
    if ft_h.exists():
        txt = ft_h.read_text(encoding="utf-8")
        if "touch_input_set_hibernate" not in txt:
            txt = txt.replace(
                "void touch_input_set_feed_paused(bool paused);",
                "void touch_input_set_feed_paused(bool paused);\nvoid touch_input_set_hibernate(bool hibernate);",
                1,
            )
            ft_h.write_text(txt, encoding="utf-8")

    # Fast physical keys:
    # - Fire single-action Boot immediately on press-down (0 ms release lag)
    # - Skip 180 ms double-click wait on Boot/Vol+/Vol- whenever double_action == None
    # - Detect atomic Vol+ + Vol- screenshot chord & wake DisplayTickTask immediately on any key!
    exp_btn = stage_dir / "main" / "boards" / "common" / "input" / "buttons" / "io_expander" / "expander_button_input.cc"
    if exp_btn.exists():
        txt = exp_btn.read_text(encoding="utf-8")
        txt = replace_req(
            txt,
            "#define TAG \"ExpanderButtonInput\"\n",
            "#define TAG \"ExpanderButtonInput\"\n\n"
            "extern \"C\" {\n"
            "bool AvocadoKeyHasDoubleBinding(int input_key);\n"
            "bool AvocadoKeyCanFireOnPressDown(int input_key);\n"
            "}\n",
            "expander_button_input extern C decls",
        )
        txt = replace_req(
            txt,
            "static std::atomic<bool> g_ready{false};",
            "static std::atomic<bool> g_ready{false};\nstatic std::atomic<bool> s_sleep_masked{false};",
            "expander_button_input s_sleep_masked decl",
        )
        txt = replace_req(
            txt,
            "extern \"C\" esp_err_t ExpanderButtonInput_MaskForSleep(void) {\n"
            "    std::lock_guard<std::mutex> lock(g_sample_mu);",
            "extern \"C\" esp_err_t ExpanderButtonInput_MaskForSleep(void) {\n"
            "    std::lock_guard<std::mutex> lock(g_sample_mu);\n"
            "    if (s_sleep_masked.load(std::memory_order_acquire)) {\n"
            "        return ESP_OK;\n"
            "    }",
            "expander_button_input MaskForSleep guard",
        )
        txt = replace_req(
            txt,
            "    const esp_err_t err = epd_board_adapter_ioexp_mask_for_sleep();\n"
            "    if (err != ESP_OK) {\n"
            "        return err;\n"
            "    }\n"
            "    ESP_LOGI(TAG, \"ioexp ports masked for sleep\");\n"
            "    return ESP_OK;",
            "    const esp_err_t err = epd_board_adapter_ioexp_mask_for_sleep();\n"
            "    if (err != ESP_OK) {\n"
            "        return err;\n"
            "    }\n"
            "    s_sleep_masked.store(true, std::memory_order_release);\n"
            "    ESP_LOGI(TAG, \"ioexp ports masked for sleep\");\n"
            "    return ESP_OK;",
            "expander_button_input MaskForSleep set flag",
        )
        txt = replace_req(
            txt,
            "extern \"C\" esp_err_t ExpanderButtonInput_ResumeAfterSleep(void) {\n"
            "    std::lock_guard<std::mutex> lock(g_sample_mu);\n"
            "    g_ready = false;",
            "extern \"C\" esp_err_t ExpanderButtonInput_ResumeAfterSleep(void) {\n"
            "    std::lock_guard<std::mutex> lock(g_sample_mu);\n"
            "    if (!s_sleep_masked.load(std::memory_order_acquire)) {\n"
            "        return ESP_OK;\n"
            "    }\n"
            "    g_ready = false;",
            "expander_button_input ResumeAfterSleep guard",
        )
        txt = replace_req(
            txt,
            "    reset_key_samples();\n"
            "    g_ready = true;\n"
            "    return ESP_OK;",
            "    reset_key_samples();\n"
            "    s_sleep_masked.store(false, std::memory_order_release);\n"
            "    g_ready = true;\n"
            "    return ESP_OK;",
            "expander_button_input ResumeAfterSleep clear flag",
        )
        txt = txt.replace(
            "static constexpr uint32_t kWaitMs = 50;",
            "static constexpr uint32_t kWaitMs = 20;",
            1,
        )
        old_boot_isr = "    if (g_keys_task != nullptr) {\n        vTaskNotifyGiveFromISR(g_keys_task, &hp);\n    }"
        new_boot_isr = (
            "    if (g_keys_task != nullptr) {\n"
            "        vTaskNotifyGiveFromISR(g_keys_task, &hp);\n"
            "    }\n"
            "    epd_board_adapter_ioexp_irq_wake_from_isr(&hp);"
        )
        if old_boot_isr in txt and "epd_board_adapter_ioexp_irq_wake_from_isr" not in txt:
            txt = txt.replace(old_boot_isr, new_boot_isr, 1)
        old_keys_wait = "        const bool irq = epd_board_adapter_ioexp_irq_wait(kWaitMs);"
        new_keys_wait = (
            "        bool needs_fast = false;\n"
            "        {\n"
            "            std::lock_guard<std::mutex> lock(g_sample_mu);\n"
            "            for (const auto& k : g_keys) {\n"
            "                if (k.prev_down || k.clicks > 0) {\n"
            "                    needs_fast = true;\n"
            "                    break;\n"
            "                }\n"
            "            }\n"
            "        }\n"
            "        const bool irq = epd_board_adapter_ioexp_irq_wait(needs_fast ? kWaitMs : UINT32_MAX);"
        )
        if old_keys_wait in txt:
            txt = txt.replace(old_keys_wait, new_keys_wait, 1)
        old_down = (
            "    if (down) {\n"
            "        k.down_us = now;\n"
            "        k.long_fired = false;\n"
            "        return;\n"
            "    }"
        )
        new_down = (
            "    if (down) {\n"
            "        k.down_us = now;\n"
            "        k.long_fired = false;\n"
            "        if (AvocadoKeyCanFireOnPressDown(static_cast<int>(k.key))) {\n"
            "            k.long_fired = true;\n"
            "            k.clicks = 0;\n"
            "            InputPostEvent(k.key, InputClick);\n"
            "        }\n"
            "        return;\n"
            "    }"
        )
        if old_down in txt:
            txt = txt.replace(old_down, new_down, 1)
        old_rel = (
            "    if (k.key == InputKeyPower) {\n"
            "        latch_power_long_press(k, now);\n"
            "        if (k.down_us && !k.long_fired) {\n"
            "            g_power_click = true;\n"
            "        }\n"
            "    } else if (k.down_us && !k.long_fired) {"
        )
        new_rel = (
            "    if (k.key == InputKeyPower) {\n"
            "        latch_power_long_press(k, now);\n"
            "        if (k.down_us && !k.long_fired) {\n"
            "            g_power_click = true;\n"
            "            extern void LvAdapterEpdiy_WakeTick();\n"
            "            LvAdapterEpdiy_WakeTick();\n"
            "        }\n"
            "    } else if (k.down_us && !k.long_fired) {\n"
            "        if (!AvocadoKeyHasDoubleBinding(static_cast<int>(k.key))) {\n"
            "            k.clicks = 0;\n"
            "            InputPostEvent(k.key, InputClick);\n"
            "        } else {"
        )
        if old_rel in txt:
            old_rel_tail = (
                "        if (k.clicks < 3) {\n"
                "            ++k.clicks;\n"
                "        }\n"
                "        k.click_us = now;\n"
                "    }"
            )
            new_rel_tail = (
                "            if (k.clicks < 3) {\n"
                "                ++k.clicks;\n"
                "            }\n"
                "            k.click_us = now;\n"
                "        }\n"
                "    }"
            )
            txt = txt.replace(old_rel + "\n" + old_rel_tail, new_rel + "\n" + new_rel_tail, 1)
        if "g_screenshot_combo" not in txt:
            txt = txt.replace(
                "static std::atomic<bool> g_shutdown_pulse_req{false};",
                "static std::atomic<bool> g_shutdown_pulse_req{false};\n"
                "static std::atomic<bool> g_screenshot_combo{false};\n"
                "static bool g_vol_chord_latched = false;",
                1,
            )
            old_loop = "    for (auto& k : g_keys) {"
            chord_check = (
                "    if (fresh) {\n"
                "        bool vu = is_down(g_keys[InputKeyVolumeUp]);\n"
                "        bool vd = is_down(g_keys[InputKeyVolumeDown]);\n"
                "        if (vu && vd && !g_vol_chord_latched) {\n"
                "            g_vol_chord_latched = true;\n"
                "            g_screenshot_combo.store(true, std::memory_order_release);\n"
                "            g_keys[InputKeyVolumeUp].long_fired = true;\n"
                "            g_keys[InputKeyVolumeUp].down_us = 0;\n"
                "            g_keys[InputKeyVolumeUp].clicks = 0;\n"
                "            g_keys[InputKeyVolumeDown].long_fired = true;\n"
                "            g_keys[InputKeyVolumeDown].down_us = 0;\n"
                "            g_keys[InputKeyVolumeDown].clicks = 0;\n"
                "            extern void LvAdapterEpdiy_WakeTick();\n"
                "            LvAdapterEpdiy_WakeTick();\n"
                "        } else if (!vu && !vd) {\n"
                "            g_vol_chord_latched = false;\n"
                "        }\n"
                "    }\n"
                "    for (auto& k : g_keys) {"
            )
            if old_loop in txt:
                txt = txt.replace(old_loop, chord_check, 1)
            txt = txt.replace(
                "extern \"C\" bool InputTakeShutdownRequest(void) {\n"
                "    return g_shutdown_pulse_req.exchange(false);\n"
                "}",
                "extern \"C\" bool InputTakeShutdownRequest(void) {\n"
                "    return g_shutdown_pulse_req.exchange(false);\n"
                "}\n\n"
                "extern \"C\" bool InputTakeScreenshotCombo(void) {\n"
                "    return g_screenshot_combo.exchange(false, std::memory_order_acq_rel);\n"
                "}",
                1,
            )
        exp_btn.write_text(txt, encoding="utf-8")

    # Throttle SC7A20H accelerometer timer polling & skip unneeded ReadAndClearAoi1() on pure timer wakeups
    accel_cc = stage_dir / "main" / "boards" / "common" / "sensor" / "sc7a20h" / "accelerometer.cc"
    if accel_cc.exists():
        atxt = accel_cc.read_text(encoding="utf-8")
        atxt = atxt.replace(
            "        ulTaskNotifyTake(pdTRUE, Tracking() ? pdMS_TO_TICKS(rapid ? 50 : 200) : portMAX_DELAY);",
            "        const uint32_t notif = ulTaskNotifyTake(pdTRUE, Tracking() ? pdMS_TO_TICKS(rapid ? 80 : 900) : portMAX_DELAY);",
            1,
        )
        atxt = atxt.replace(
            "        const bool motion = s_subscribe_irq && accel.ReadAndClearAoi1();",
            "        const bool motion = (notif > 0 && s_subscribe_irq) && accel.ReadAndClearAoi1();",
            1,
        )
        atxt = atxt.replace(
            "    return sampled != 0 && esp_timer_get_time() - sampled <= 500000;",
            "    return sampled != 0 && esp_timer_get_time() - sampled <= 1500000;",
            1,
        )
        accel_cc.write_text(atxt, encoding="utf-8")

    # Wake DisplayTickTask immediately on ANY InputPostEvent & expose InputHasPendingEvents() for pagination yield.
    inp_h = stage_dir / "main" / "boards" / "common" / "input" / "input.h"
    if inp_h.exists():
        txt = inp_h.read_text(encoding="utf-8")
        if "InputHasPendingEvents" not in txt:
            txt = replace_req(
                txt,
                "bool InputTakeEvent(InputEvent* event);",
                "bool InputTakeEvent(InputEvent* event);\n\n/** @brief 查询队列中是否仍有待处理按键事件。 */\nbool InputHasPendingEvents(void);",
                "input.h InputHasPendingEvents",
            )
            inp_h.write_text(txt, encoding="utf-8")
    inp_cc = stage_dir / "main" / "boards" / "common" / "input" / "input.cc"
    if inp_cc.exists():
        txt = inp_cc.read_text(encoding="utf-8")
        if "LvAdapterEpdiy_WakeTick" not in txt:
            txt = replace_req(
                txt,
                "    if (xQueueSend(InputQueue(), &event, 0) == pdTRUE) {",
                "    if (xQueueSend(InputQueue(), &event, 0) == pdTRUE) {\n"
                "        extern void LvAdapterEpdiy_WakeTick();\n"
                "        LvAdapterEpdiy_WakeTick();",
                "input.cc WakeTick",
            )
        if "InputHasPendingEvents" not in txt:
            txt = replace_req(
                txt,
                "bool InputTakeEvent(InputEvent* event) {\n    return event && xQueueReceive(InputQueue(), event, 0) == pdTRUE;\n}",
                "bool InputTakeEvent(InputEvent* event) {\n    return event && xQueueReceive(InputQueue(), event, 0) == pdTRUE;\n}\n\n"
                "bool InputHasPendingEvents() {\n    return uxQueueMessagesWaiting(InputQueue()) != 0;\n}",
                "input.cc InputHasPendingEvents",
            )
        inp_cc.write_text(txt, encoding="utf-8")

    # Make BatteryGauge polling non-blocking if BQ27220 unseal/config holds mutex_
    bg_cc = stage_dir / "main" / "boards" / "common" / "power" / "battery_gauge" / "battery_gauge.cc"
    if bg_cc.exists():
        txt = bg_cc.read_text(encoding="utf-8")
        txt = replace_req(
            txt,
            "bool __attribute__((noinline)) BatteryGauge::ReadMeasurement(bool voltage, int32_t& sample) {\n"
            "    std::lock_guard<std::mutex> lock(mutex_);",
            "bool __attribute__((noinline)) BatteryGauge::ReadMeasurement(bool voltage, int32_t& sample) {\n"
            "    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);\n"
            "    if (!lock.owns_lock()) {\n"
            "        return false;\n"
            "    }",
            "battery_gauge ReadMeasurement try_to_lock",
        )
        txt = replace_req(
            txt,
            "bool BatteryGauge::GetBatteryLevel(int& level, bool& charging, bool& discharging, Sample* sample) {\n"
            "    std::lock_guard<std::mutex> lock(mutex_);",
            "bool BatteryGauge::GetBatteryLevel(int& level, bool& charging, bool& discharging, Sample* sample) {\n"
            "    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);\n"
            "    if (!lock.owns_lock()) {\n"
            "        if (sample) {\n"
            "            *sample = Sample{};\n"
            "        }\n"
            "        return GetCachedBatteryLevel(level, charging, discharging);\n"
            "    }",
            "battery_gauge GetBatteryLevel try_to_lock",
        )
        bg_cc.write_text(txt, encoding="utf-8")

    # Expose BQ27220 CycleCount (0x2A) & StateOfHealth (0x2E) from existing 54-byte burst read (0 extra I2C bytes!)
    bg_h = stage_dir / "main" / "boards" / "common" / "power" / "battery_gauge" / "battery_gauge.h"
    if bg_h.exists():
        txt = bg_h.read_text(encoding="utf-8")
        if "cycle_count" not in txt:
            txt = txt.replace(
                "        uint16_t remaining_mah = 0;\n    };",
                "        uint16_t remaining_mah = 0;\n        uint16_t cycle_count = 0;\n        uint16_t soh_pct = 0;\n    };",
                1,
            )
            txt = replace_req(
            txt,
            "    void PublishLevel(int level);\n",
            "    void PublishLevel(int level);\n    public:\n    bool GetFreshVoltageCurrent(int32_t& out_mv, int32_t& out_ma, int64_t max_age_us) const;\n    private:\n",
            "battery_gauge.h GetFreshVoltageCurrent",
        )
        txt = replace_req(
            txt,
            "    std::atomic<uint32_t> battery_snapshot_{0};  // 有效位、电量、充放电状态的原子快照",
            "    std::atomic<uint32_t> battery_snapshot_{0};  // 有效位、电量、充放电状态的原子快照\n"
            "    std::atomic<uint32_t> fresh_v_i_{0};\n"
            "    std::atomic<int64_t> fresh_at_us_{0};",
            "battery_gauge.h fresh atomics",
        )
        bg_h.write_text(txt, encoding="utf-8")
    if bg_cc.exists():
        txt = bg_cc.read_text(encoding="utf-8")
        txt = replace_req(
            txt,
            "void BatteryGauge::PublishLevel(int level) {\n"
            "    const bool charging = sample_.ma > 5 && level < 100;\n"
            "    const bool discharging = sample_.ma < -5;\n"
            "    battery_snapshot_.store(\n"
            "        0x100u | static_cast<uint32_t>(level) | (charging ? 0x200u : 0) | (discharging ? 0x400u : 0),\n"
            "        std::memory_order_release);\n"
            "}",
            "void BatteryGauge::PublishLevel(int level) {\n"
            "    const bool charging = sample_.ma > 5 && level < 100;\n"
            "    const bool discharging = sample_.ma < -5;\n"
            "    if (sample_.mv >= 2500 && sample_.mv <= 5000) {\n"
            "        fresh_v_i_.store(static_cast<uint32_t>(sample_.mv) |\n"
            "                               (static_cast<uint32_t>(static_cast<uint16_t>(sample_.ma)) << 16),\n"
            "                           std::memory_order_relaxed);\n"
            "        fresh_at_us_.store(esp_timer_get_time(), std::memory_order_release);\n"
            "    }\n"
            "    battery_snapshot_.store(\n"
            "        0x100u | static_cast<uint32_t>(level) | (charging ? 0x200u : 0) | (discharging ? 0x400u : 0),\n"
            "        std::memory_order_release);\n"
            "}\n\n"
            "bool BatteryGauge::GetFreshVoltageCurrent(int32_t& out_mv, int32_t& out_ma, int64_t max_age_us) const {\n"
            "    const int64_t at = fresh_at_us_.load(std::memory_order_acquire);\n"
            "    if (at <= 0) {\n"
            "        return false;\n"
            "    }\n"
            "    const int64_t now = esp_timer_get_time();\n"
            "    if (now < at || (now - at) > max_age_us) {\n"
            "        return false;\n"
            "    }\n"
            "    const uint32_t packed = fresh_v_i_.load(std::memory_order_relaxed);\n"
            "    const uint16_t mv = static_cast<uint16_t>(packed & 0xffffu);\n"
            "    if (mv < 2500 || mv > 5000) {\n"
            "        return false;\n"
            "    }\n"
            "    const int16_t ma = static_cast<int16_t>(static_cast<uint16_t>(packed >> 16));\n"
            "    out_mv = static_cast<int32_t>(mv);\n"
            "    out_ma = ma > 0 ? static_cast<int32_t>(ma) : 0;\n"
            "    return true;\n"
            "}",
            "battery_gauge.cc PublishLevel + GetFreshVoltageCurrent",
        )
        txt = replace_req(
            txt,
            "void BatteryGauge::ResetDisplay() {\n"
            "    battery_snapshot_.store(0, std::memory_order_release);",
            "void BatteryGauge::ResetDisplay() {\n"
            "    fresh_at_us_.store(0, std::memory_order_release);\n"
            "    battery_snapshot_.store(0, std::memory_order_release);",
            "battery_gauge.cc ResetDisplay clear fresh_at_us_",
        )
        bg_cc.write_text(txt, encoding="utf-8")
    bq_cc = stage_dir / "main" / "boards" / "common" / "power" / "battery_gauge" / "bq27220_soc.cc"
    if bq_cc.exists():
        txt = bq_cc.read_text(encoding="utf-8")
        if "sample_.cycle_count" not in txt:
            txt = txt.replace(
                "    sample_.remaining_mah = word(kRegRemainingCapacity);",
                "    sample_.remaining_mah = word(kRegRemainingCapacity);\n"
                "    sample_.cycle_count = word(0x2A);\n"
                "    sample_.soh_pct = word(0x2E);",
                1,
            )
            bq_cc.write_text(txt, encoding="utf-8")

    # Add PCF8563 daily alarm methods (0x01 CTRL2, 0x09..0x0C Alarm regs) for scheduled low-power sync
    rtc_h = stage_dir / "main" / "boards" / "common" / "rtc" / "pcf8563" / "pcf8563.h"
    if rtc_h.exists():
        txt = rtc_h.read_text(encoding="utf-8")
        if "SetDailyAlarm" not in txt:
            txt = txt.replace(
                "    bool SetTime(const struct tm& in);",
                "    bool SetTime(const struct tm& in);\n"
                "    bool SetDailyAlarm(uint8_t hour_utc, uint8_t minute_utc);\n"
                "    bool ClearAlarm();\n"
                "    bool CheckAndClearAlarmFlag();",
                1,
            )
            rtc_h.write_text(txt, encoding="utf-8")
    rtc_cc = stage_dir / "main" / "boards" / "common" / "rtc" / "pcf8563" / "pcf8563.cc"
    if rtc_cc.exists():
        txt = rtc_cc.read_text(encoding="utf-8")
        txt = replace_req(
            txt,
            "    // 清 STOP，保证振荡器运行\n"
            "    uint8_t ctrl1 = 0x00;\n"
            "    if (!WriteRegs(kRegCtrl1, &ctrl1, 1)) {\n"
            "        ESP_LOGW(TAG, \"clear CTRL1 failed\");\n"
            "    }",
            "    // 清 STOP，保证振荡器运行；同时清理遗留 CTRL2 闹钟/定时器标志，防 P16 上电钳低\n"
            "    uint8_t ctrl1 = 0x00;\n"
            "    if (!WriteRegs(kRegCtrl1, &ctrl1, 1)) {\n"
            "        ESP_LOGW(TAG, \"clear CTRL1 failed\");\n"
            "    }\n"
            "    if ((initial_ctrl[1] & 0x0Fu) != 0) {\n"
            "        uint8_t ctrl2 = 0x00;\n"
            "        (void)WriteRegs(0x01, &ctrl2, 1);\n"
            "    }",
            "pcf8563 clear stale CTRL2",
        )
        if "SetDailyAlarm" not in txt:
            alarm_impl = (
                "\nbool Pcf8563::SetDailyAlarm(uint8_t hour_utc, uint8_t minute_utc) {\n"
                "    if (!ready_) return false;\n"
                "    uint8_t alarm[4] = {\n"
                "        DecToBcd(static_cast<uint8_t>(minute_utc % 60)),\n"
                "        DecToBcd(static_cast<uint8_t>(hour_utc % 24)),\n"
                "        0x80,  // Day alarm disabled\n"
                "        0x80,  // Weekday alarm disabled\n"
                "    };\n"
                "    if (!WriteRegs(0x09, alarm, sizeof(alarm))) return false;\n"
                "    uint8_t ctrl2 = 0x02;  // Clear AF, enable AIE\n"
                "    return WriteRegs(0x01, &ctrl2, 1);\n"
                "}\n\n"
                "bool Pcf8563::ClearAlarm() {\n"
                "    if (!ready_) return false;\n"
                "    uint8_t alarm[4] = {0x80, 0x80, 0x80, 0x80};\n"
                "    (void)WriteRegs(0x09, alarm, sizeof(alarm));\n"
                "    uint8_t ctrl2 = 0x00;\n"
                "    return WriteRegs(0x01, &ctrl2, 1);\n"
                "}\n\n"
                "bool Pcf8563::CheckAndClearAlarmFlag() {\n"
                "    if (!ready_) return false;\n"
                "    uint8_t ctrl2 = 0;\n"
                "    if (!ReadRegs(0x01, &ctrl2, 1)) return false;\n"
                "    if ((ctrl2 & 0x08) == 0) return false;\n"
                "    ctrl2 = static_cast<uint8_t>(ctrl2 & ~0x08);\n"
                "    (void)WriteRegs(0x01, &ctrl2, 1);\n"
                "    return true;\n"
                "}\n"
            )
            rtc_cc.write_text(txt.rstrip() + "\n" + alarm_impl, encoding="utf-8")

    # Strip Cellular / AudioRuntime references from Wi-Fi-only power lifecycle & policy
    pwr_lc = stage_dir / "main" / "sysmgmt" / "power" / "power_lifecycle.cc"
    if pwr_lc.exists():
        txt = pwr_lc.read_text(encoding="utf-8")
        for inc in [
            '#include "sysmgmt/audio/audio_runtime.h"\n',
            '#include "boards/common/board/dual_network_board.h"\n',
            '#include "boards/common/board/nt26_board.h"\n',
        ]:
            txt = txt.replace(inc, "")
        txt = txt.replace(
            "static Nt26Board* CellularBoard() {\n"
            "    auto* dual = dynamic_cast<DualNetworkBoard*>(&Board::GetInstance());\n"
            "    return dual && dual->GetNetworkType() == NetworkType::CELLULAR ? dynamic_cast<Nt26Board*>(&dual->GetCurrentBoard())\n"
            "                                                                   : nullptr;\n"
            "}\n\n"
            "static void PrepareNetworkPowerOff() {\n"
            "    if (auto* cell = CellularBoard()) {\n"
            "        cell->PreparePowerOff();\n"
            "    }\n"
            "}\n\n"
            "static void NetworkPowerRestored(bool recover) {\n"
            "    if (auto* cell = CellularBoard()) {\n"
            "        cell->OnPowerRestored();\n"
            "        if (recover) {\n"
            "            PowerLifecycleResumeCellular();\n"
            "        }\n"
            "    }\n"
            "}",
            "static void PrepareNetworkPowerOff() {}\n"
            "static void NetworkPowerRestored(bool /*recover*/) {}",
            1,
        )
        txt = txt.replace("AudioRuntime::GetInstance().HasWork() ||", "")
        txt = txt.replace(
            "void PowerLifecycleResumeCellular() {\n"
            "    if (auto* cell = CellularBoard()) {\n"
            "        // 手动切卡由切卡流程统一重连，避免先启动旧卡注册占用模组。\n"
            "        const auto request = NetworkSettingsCurrent();\n"
            "        if (request && request->operation == NetworkSettingsOperation::SwitchSim) {\n"
            "            return;\n"
            "        }\n"
            "        cell->RecoverAfterPowerOnAsync();\n"
            "    }\n"
            "}",
            "void PowerLifecycleResumeCellular() {}",
            1,
        )
        txt = txt.replace(
            "    if (auto* cell = CellularBoard()) {\n"
            "        const auto result = cell->PauseNetwork();\n"
            "        NotifyNetworkChanged();\n"
            "        return result;\n"
            "    }\n",
            "",
            1,
        )
        txt = txt.replace(
            "    if (CellularBoard()) {\n"
            "        PowerLifecycleResumeCellular();\n"
            "        return ESP_OK;\n"
            "    }\n",
            "",
            1,
        )
        pwr_lc.write_text(txt, encoding="utf-8")

    pwr_pol = stage_dir / "main" / "sysmgmt" / "power" / "policy" / "power_policy.cc"
    if pwr_pol.exists():
        txt = pwr_pol.read_text(encoding="utf-8")
        txt = txt.replace('#include "boards/common/board/dual_network_board.h"\n', "")
        txt = txt.replace(
            "static bool IsWifiBoard() {\n"
            "    auto* dual = dynamic_cast<DualNetworkBoard*>(power_policy_board);\n"
            "    return dual == nullptr || dual->GetNetworkType() == NetworkType::WIFI;\n"
            "}",
            "static bool IsWifiBoard() {\n    return true;\n}",
            1,
        )
        txt = replace_req(
            txt,
            "static void UpdateCpuSceneLocked() {\n"
            "    const bool held = power_policy_mode == PowerPolicyMode::Full || power_policy_mode == PowerPolicyMode::NetActive ||\n"
            "                      NeedHeld(PowerNeed::LocalPlayback) ||\n"
            "                      DeviceWantsPerf(power_policy_device_state) || s_hw_flushing ||\n"
            "                      power_policy_network_stop_pending || power_policy_network_start_pending ||\n"
            "                      power_policy_main_rail_on_pending || power_policy_main_rail_off_pending;\n"
            "    PowerPolicyCpuSetPolicyScene(held);\n"
            "}",
            "static void UpdateCpuSceneLocked() {\n"
            "    const bool held = NeedHeld(PowerNeed::OtaDownload) ||\n"
            "                      DeviceWantsPerf(power_policy_device_state) || s_hw_flushing ||\n"
            "                      power_policy_network_stop_pending || power_policy_network_start_pending ||\n"
            "                      power_policy_main_rail_on_pending || power_policy_main_rail_off_pending;\n"
            "    PowerPolicyCpuSetPolicyScene(held);\n"
            "}",
            "power_policy unpin 320MHz on passive net/audio",
        )
        txt = replace_req(
            txt,
            "        ESP_ERROR_CHECK(esp_timer_start_periodic(power_policy_tick, 1 * 1000 * 1000));",
            "        ESP_ERROR_CHECK(esp_timer_start_periodic(power_policy_tick, 10 * 1000 * 1000));",
            "power_policy 10s tick",
        )
        pwr_pol.write_text(txt, encoding="utf-8")

    sys_ctrl = stage_dir / "main" / "sysmgmt" / "system_control.cc"
    if sys_ctrl.exists():
        txt = sys_ctrl.read_text(encoding="utf-8")
        txt = txt.replace('#include "sysmgmt/audio/audio_runtime.h"\n', "")
        txt = txt.replace("                AudioRuntime::GetInstance().StopIfRunning(true);\n", "")
        sys_ctrl.write_text(txt, encoding="utf-8")

    pwr_lp = stage_dir / "main" / "sysmgmt" / "power" / "policy" / "power_policy_standby_lp.cc"
    if pwr_lp.exists():
        txt = pwr_lp.read_text(encoding="utf-8")
        txt = txt.replace('#include "sysmgmt/audio/audio_runtime.h"\n', "")
        pwr_lp.write_text(txt, encoding="utf-8")

    # Raise FatFS open-file limit, enlarge SDMMC DMA bounce buffer (4 KB -> 16 KB with fallback),
    # and try 40 MHz High-Speed SDMMC with automatic fallback to 20 MHz default clock.
    sd_mgr = stage_dir / "main" / "boards" / "common" / "storage" / "SdCardManager.cc"
    if sd_mgr.exists():
        txt = sd_mgr.read_text(encoding="utf-8")
        if ".max_files = 12," in txt:
            txt = txt.replace(".max_files = 12,", ".max_files = 48,", 1)
        old_layout = "    } else if (!SdEnsureAppLayout()) {\n        ESP_LOGW(TAG, \"app layout incomplete\");\n    }"
        if old_layout in txt:
            txt = txt.replace(old_layout, "    }", 1)
        txt = replace_req(
            txt,
            "    bytes = 4096;\n"
            "    host.check_buffer_alignment = CheckDmaBuffer;\n"
            "    #endif\n"
            "    size_t alignment = 0;\n"
            "    const esp_err_t alignment_error = esp_cache_get_alignment(caps, &alignment);\n"
            "    if (alignment_error != ESP_OK) {\n"
            "        ReportMountFailure(alignment_error);\n"
            "        ESP_LOGE(TAG, \"SD transfer buffer alignment failed code=0x%x\", static_cast<unsigned>(alignment_error));\n"
            "        return false;\n"
            "    }\n"
            "    if (alignment < 4) {\n"
            "        alignment = 4;\n"
            "    }\n"
            "    dma_buffer_ = heap_caps_aligned_alloc(alignment, bytes, caps);",
            "    bytes = 16384;\n"
            "    host.check_buffer_alignment = CheckDmaBuffer;\n"
            "    #endif\n"
            "    size_t alignment = 0;\n"
            "    const esp_err_t alignment_error = esp_cache_get_alignment(caps, &alignment);\n"
            "    if (alignment_error != ESP_OK) {\n"
            "        ReportMountFailure(alignment_error);\n"
            "        ESP_LOGE(TAG, \"SD transfer buffer alignment failed code=0x%x\", static_cast<unsigned>(alignment_error));\n"
            "        return false;\n"
            "    }\n"
            "    if (alignment < 4) {\n"
            "        alignment = 4;\n"
            "    }\n"
            "    dma_buffer_ = heap_caps_aligned_alloc(alignment, bytes, caps);\n"
            "    if (dma_buffer_ == nullptr && bytes > 4096) {\n"
            "        bytes = 4096;\n"
            "        dma_buffer_ = heap_caps_aligned_alloc(alignment, bytes, caps);\n"
            "    }",
            "SdCardManager 16KB DMA buffer",
        )
        txt = replace_req(
            txt,
            "    sdmmc_host_t host = SDMMC_HOST_DEFAULT();\n"
            "    if (!PrepareDmaBuffer(host)) {\n"
            "        return false;\n"
            "    }\n"
            "    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {\n"
            "        .format_if_mount_failed = false,\n"
            "        .max_files = 48,\n"
            "        .allocation_unit_size = 16 * 1024,\n"
            "    };\n\n"
            "    // Monoleaf: try 4-bit at the normal and the slow probing clock, then the same\n"
            "    // in 1-bit mode. Stop as soon as the card answers: ESP_FAIL means the card is\n"
            "    // there but its file system can't be read (exFAT/NTFS/unformatted), and a\n"
            "    // different bus mode will not change that.\n"
            "    struct Attempt { int width; uint32_t khz; };\n"
            "#if defined(SDMMC_D1_PIN)\n"
            "    const int first_width = s_slot_width;\n"
            "    const Attempt attempts[] = {{first_width, SDMMC_FREQ_PROBING}, {first_width, kSdInitFallbackKhz},\n"
            "                                {5 - first_width, SDMMC_FREQ_PROBING}, {5 - first_width, kSdInitFallbackKhz}};\n"
            "#else\n"
            "    const Attempt attempts[] = {{1, SDMMC_FREQ_PROBING}, {1, kSdInitFallbackKhz}};\n"
            "#endif\n"
            "    sdmmc_card_t* mounted_card = nullptr;\n"
            "    esp_err_t err = ESP_FAIL;\n"
            "    for (const auto& attempt : attempts) {\n"
            "        s_slot_width = attempt.width;\n"
            "        sdmmc_slot_config_t slot = MakeSlotConfig();\n"
            "        init_freq_khz_ = attempt.khz;\n"
            "        ESP_LOGI(TAG, \"mount SDMMC width=%d init_khz=%lu CLK=%d CMD=%d D0=%d\", (int)slot.width,\n"
            "                 static_cast<unsigned long>(init_freq_khz_), (int)SDMMC_CLK_PIN, (int)SDMMC_CMD_PIN,\n"
            "                 (int)SDMMC_D0_PIN);\n"
            "        err = esp_vfs_fat_sdmmc_mount(kMountPoint, &host, &slot, &mount_cfg, &mounted_card);\n"
            "        if (err == ESP_OK || err == ESP_FAIL || err == ESP_ERR_NO_MEM) {\n"
            "            break;\n"
            "        }\n"
            "        ESP_LOGW(TAG, \"SD initialization failed code=0x%x width=%d freq_khz=%lu\", static_cast<unsigned>(err),\n"
            "                 (int)slot.width, static_cast<unsigned long>(init_freq_khz_));\n"
            "    }",
            "    sdmmc_host_t host = SDMMC_HOST_DEFAULT();\n"
            "    if (!PrepareDmaBuffer(host)) {\n"
            "        return false;\n"
            "    }\n"
            "    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {\n"
            "        .format_if_mount_failed = false,\n"
            "        .max_files = 48,\n"
            "        .allocation_unit_size = 16 * 1024,\n"
            "    };\n\n"
            "    struct Attempt { int width; uint32_t khz; };\n"
            "#if defined(SDMMC_D1_PIN)\n"
            "    const int first_width = s_slot_width;\n"
            "    const Attempt attempts[] = {{first_width, SDMMC_FREQ_PROBING}, {first_width, kSdInitFallbackKhz},\n"
            "                                {5 - first_width, SDMMC_FREQ_PROBING}, {5 - first_width, kSdInitFallbackKhz}};\n"
            "#else\n"
            "    const Attempt attempts[] = {{1, SDMMC_FREQ_PROBING}, {1, kSdInitFallbackKhz}};\n"
            "#endif\n"
            "    sdmmc_card_t* mounted_card = nullptr;\n"
            "    esp_err_t err = ESP_FAIL;\n"
            "    const uint32_t max_freqs[] = {SDMMC_FREQ_HIGHSPEED, SDMMC_FREQ_DEFAULT};\n"
            "    for (uint32_t max_khz : max_freqs) {\n"
            "        host.max_freq_khz = max_khz;\n"
            "        for (const auto& attempt : attempts) {\n"
            "            s_slot_width = attempt.width;\n"
            "            sdmmc_slot_config_t slot = MakeSlotConfig();\n"
            "            init_freq_khz_ = attempt.khz;\n"
            "            ESP_LOGI(TAG, \"mount SDMMC width=%d max_khz=%lu init_khz=%lu CLK=%d CMD=%d D0=%d\", (int)slot.width,\n"
            "                     static_cast<unsigned long>(max_khz), static_cast<unsigned long>(init_freq_khz_),\n"
            "                     (int)SDMMC_CLK_PIN, (int)SDMMC_CMD_PIN, (int)SDMMC_D0_PIN);\n"
            "            err = esp_vfs_fat_sdmmc_mount(kMountPoint, &host, &slot, &mount_cfg, &mounted_card);\n"
            "            if (err == ESP_OK || err == ESP_FAIL || err == ESP_ERR_NO_MEM) {\n"
            "                break;\n"
            "            }\n"
            "            ESP_LOGW(TAG, \"SD initialization failed code=0x%x width=%d max_khz=%lu freq_khz=%lu\",\n"
            "                     static_cast<unsigned>(err), (int)slot.width,\n"
            "                     static_cast<unsigned long>(max_khz), static_cast<unsigned long>(init_freq_khz_));\n"
            "        }\n"
            "        if (err == ESP_OK || err == ESP_FAIL || err == ESP_ERR_NO_MEM) {\n"
            "            break;\n"
            "        }\n"
            "    }",
            "SdCardManager 40MHz high-speed with 20MHz fallback",
        )
        sd_mgr.write_text(txt, encoding="utf-8")

    # Per-device 400 kHz I2C on Fast-Mode chips (keeping 0x55 BQ27220 strictly at 100 kHz + 10ms SCL wait),
    # with automatic downshift back to 100 kHz if repeated timeouts ever occur on weak pull-ups.
    si2c = stage_dir / "main" / "boards" / "common" / "bus" / "i2c" / "shared_i2c_bus.c"
    if si2c.exists():
        itxt = si2c.read_text(encoding="utf-8")
        itxt = replace_req(
            itxt,
            "static struct {\n"
            "    uint8_t addr;\n"
            "    i2c_master_dev_handle_t handle;\n"
            "} s_devices[DEVICE_SLOTS];",
            "static struct {\n"
            "    uint8_t addr;\n"
            "    uint32_t scl_hz;\n"
            "    uint8_t timeouts;\n"
            "    i2c_master_dev_handle_t handle;\n"
            "} s_devices[DEVICE_SLOTS];\n\n"
            "static uint32_t device_initial_hz(uint8_t addr) {\n"
            "    switch (addr) {\n"
            "        case 0x38: /* FT6336U touch */\n"
            "        case 0x20: /* PCA9555/TCA9555 */\n"
            "        case 0x68: /* TPS65185 PMIC */\n"
            "        case 0x51: /* PCF8563 RTC */\n"
            "        case 0x18:\n"
            "        case 0x19: /* SC7A20H accel */\n"
            "        case 0x6B: /* CX25601N charger */\n"
            "            return 400000;\n"
            "        default:   /* 0x55 BQ27220 gauge & unknown stay 100 kHz */\n"
            "            return 100000;\n"
            "    }\n"
            "}\n\n"
            "static void shared_i2c_note_err_locked(uint8_t addr, esp_err_t err) {\n"
            "    if (s_bus == NULL) return;\n"
            "    for (int i = 0; i < DEVICE_SLOTS; ++i) {\n"
            "        if (s_devices[i].handle == NULL || s_devices[i].addr != addr) continue;\n"
            "        if (err == ESP_OK) {\n"
            "            s_devices[i].timeouts = 0;\n"
            "            return;\n"
            "        }\n"
            "        if (err == ESP_ERR_TIMEOUT && s_devices[i].scl_hz > 100000 && ++s_devices[i].timeouts >= 2) {\n"
            "            const i2c_device_config_t fallback_cfg = {\n"
            "                .dev_addr_length = I2C_ADDR_BIT_LEN_7,\n"
            "                .device_address = addr,\n"
            "                .scl_speed_hz = 100000,\n"
            "                .scl_wait_us = 10000,\n"
            "            };\n"
            "            i2c_master_dev_handle_t new_dev = NULL;\n"
            "            (void)i2c_master_bus_rm_device(s_devices[i].handle);\n"
            "            if (i2c_master_bus_add_device(s_bus, &fallback_cfg, &new_dev) == ESP_OK) {\n"
            "                s_devices[i].handle = new_dev;\n"
            "                s_devices[i].scl_hz = 100000;\n"
            "                s_devices[i].timeouts = 0;\n"
            "                ESP_LOGW(\"I2cBus\", \"I2C addr 0x%02X downshifted 400k->100k after timeout\", addr);\n"
            "            } else {\n"
            "                s_devices[i].handle = NULL;\n"
            "            }\n"
            "        }\n"
            "        return;\n"
            "    }\n"
            "}",
            "shared_i2c_bus per-device 400kHz helper",
        )
        itxt = replace_req(
            itxt,
            "    const i2c_device_config_t config = {\n"
            "        .dev_addr_length = I2C_ADDR_BIT_LEN_7,\n"
            "        .device_address = addr,\n"
            "        .scl_speed_hz = 100000,\n"
            "        .scl_wait_us = 10000,  // BQ27220 can stretch >4ms; do not use the short default.\n"
            "    };\n"
            "    esp_err_t err = i2c_master_bus_add_device(s_bus, &config, device);\n"
            "    if (err == ESP_OK) {\n"
            "        s_devices[free_slot].addr = addr;\n"
            "        s_devices[free_slot].handle = *device;\n"
            "    }",
            "    const uint32_t hz = device_initial_hz(addr);\n"
            "    const i2c_device_config_t config = {\n"
            "        .dev_addr_length = I2C_ADDR_BIT_LEN_7,\n"
            "        .device_address = addr,\n"
            "        .scl_speed_hz = hz,\n"
            "        .scl_wait_us = 10000,  // BQ27220 can stretch >4ms; do not use the short default.\n"
            "    };\n"
            "    esp_err_t err = i2c_master_bus_add_device(s_bus, &config, device);\n"
            "    if (err == ESP_OK) {\n"
            "        s_devices[free_slot].addr = addr;\n"
            "        s_devices[free_slot].scl_hz = hz;\n"
            "        s_devices[free_slot].timeouts = 0;\n"
            "        s_devices[free_slot].handle = *device;\n"
            "    }",
            "shared_i2c_bus add_device 400kHz",
        )
        itxt = replace_req(
            itxt,
            "esp_err_t shared_i2c_bus_transmit_locked(i2c_port_t port, uint8_t addr, const uint8_t* data, size_t len,\n"
            "                                         int timeout_ms) {\n"
            "    i2c_master_dev_handle_t device;\n"
            "    esp_err_t err = shared_i2c_bus_device_locked(port, addr, &device);\n"
            "    return err == ESP_OK ? i2c_master_transmit(device, data, len, timeout_ms) : err;\n"
            "}\n\n"
            "esp_err_t shared_i2c_bus_receive_locked(i2c_port_t port, uint8_t addr, uint8_t* data, size_t len, int timeout_ms) {\n"
            "    i2c_master_dev_handle_t device;\n"
            "    esp_err_t err = shared_i2c_bus_device_locked(port, addr, &device);\n"
            "    return err == ESP_OK ? i2c_master_receive(device, data, len, timeout_ms) : err;\n"
            "}\n\n"
            "esp_err_t shared_i2c_bus_transmit_receive_locked(i2c_port_t port, uint8_t addr, const uint8_t* tx, size_t tx_len,\n"
            "                                                 uint8_t* rx, size_t rx_len, int timeout_ms) {\n"
            "    i2c_master_dev_handle_t device;\n"
            "    esp_err_t err = shared_i2c_bus_device_locked(port, addr, &device);\n"
            "    return err == ESP_OK ? i2c_master_transmit_receive(device, tx, tx_len, rx, rx_len, timeout_ms) : err;\n"
            "}\n\n"
            "esp_err_t shared_i2c_bus_write_reg_locked(i2c_port_t port, uint8_t addr, uint8_t reg, const uint8_t* data, size_t len,\n"
            "                                          int timeout_ms) {\n"
            "    if (len != 0 && data == NULL) {\n"
            "        return ESP_ERR_INVALID_ARG;\n"
            "    }\n"
            "    i2c_master_dev_handle_t device;\n"
            "    esp_err_t err = shared_i2c_bus_device_locked(port, addr, &device);\n"
            "    if (err != ESP_OK) {\n"
            "        return err;\n"
            "    }\n"
            "    if (len <= 1) {\n"
            "        const uint8_t bytes[2] = {reg, len ? data[0] : 0};\n"
            "        return i2c_master_transmit(device, bytes, len + 1, timeout_ms);\n"
            "    }\n"
            "    i2c_master_transmit_multi_buffer_info_t buffers[] = {\n"
            "        {.write_buffer = &reg, .buffer_size = 1},\n"
            "        {.write_buffer = data, .buffer_size = len},\n"
            "    };\n"
            "    return i2c_master_multi_buffer_transmit(device, buffers, len ? 2 : 1, timeout_ms);\n"
            "}",
            "esp_err_t shared_i2c_bus_transmit_locked(i2c_port_t port, uint8_t addr, const uint8_t* data, size_t len,\n"
            "                                         int timeout_ms) {\n"
            "    i2c_master_dev_handle_t device;\n"
            "    esp_err_t err = shared_i2c_bus_device_locked(port, addr, &device);\n"
            "    if (err == ESP_OK) {\n"
            "        err = i2c_master_transmit(device, data, len, timeout_ms);\n"
            "        shared_i2c_note_err_locked(addr, err);\n"
            "    }\n"
            "    return err;\n"
            "}\n\n"
            "esp_err_t shared_i2c_bus_receive_locked(i2c_port_t port, uint8_t addr, uint8_t* data, size_t len, int timeout_ms) {\n"
            "    i2c_master_dev_handle_t device;\n"
            "    esp_err_t err = shared_i2c_bus_device_locked(port, addr, &device);\n"
            "    if (err == ESP_OK) {\n"
            "        err = i2c_master_receive(device, data, len, timeout_ms);\n"
            "        shared_i2c_note_err_locked(addr, err);\n"
            "    }\n"
            "    return err;\n"
            "}\n\n"
            "esp_err_t shared_i2c_bus_transmit_receive_locked(i2c_port_t port, uint8_t addr, const uint8_t* tx, size_t tx_len,\n"
            "                                                 uint8_t* rx, size_t rx_len, int timeout_ms) {\n"
            "    i2c_master_dev_handle_t device;\n"
            "    esp_err_t err = shared_i2c_bus_device_locked(port, addr, &device);\n"
            "    if (err == ESP_OK) {\n"
            "        err = i2c_master_transmit_receive(device, tx, tx_len, rx, rx_len, timeout_ms);\n"
            "        shared_i2c_note_err_locked(addr, err);\n"
            "    }\n"
            "    return err;\n"
            "}\n\n"
            "esp_err_t shared_i2c_bus_write_reg_locked(i2c_port_t port, uint8_t addr, uint8_t reg, const uint8_t* data, size_t len,\n"
            "                                          int timeout_ms) {\n"
            "    if (len != 0 && data == NULL) {\n"
            "        return ESP_ERR_INVALID_ARG;\n"
            "    }\n"
            "    i2c_master_dev_handle_t device;\n"
            "    esp_err_t err = shared_i2c_bus_device_locked(port, addr, &device);\n"
            "    if (err != ESP_OK) {\n"
            "        return err;\n"
            "    }\n"
            "    if (len <= 1) {\n"
            "        const uint8_t bytes[2] = {reg, len ? data[0] : 0};\n"
            "        err = i2c_master_transmit(device, bytes, len + 1, timeout_ms);\n"
            "    } else {\n"
            "        i2c_master_transmit_multi_buffer_info_t buffers[] = {\n"
            "            {.write_buffer = &reg, .buffer_size = 1},\n"
            "            {.write_buffer = data, .buffer_size = len},\n"
            "        };\n"
            "        err = i2c_master_multi_buffer_transmit(device, buffers, 2, timeout_ms);\n"
            "    }\n"
            "    shared_i2c_note_err_locked(addr, err);\n"
            "    return err;\n"
            "}",
            "shared_i2c_bus note_err wrap",
        )
        si2c.write_text(itxt, encoding="utf-8")

    # Deduplicate cx25601n VBAT polling, cache en_term register state, and relax idle battery polling 2s -> 15s
    cx_cc = stage_dir / "main" / "boards" / "common" / "power" / "cx25601n" / "cx25601n.cc"
    if cx_cc.exists():
        ctxt = cx_cc.read_text(encoding="utf-8")
        ctxt = replace_req(
            ctxt,
            "static void set_en_term(bool enable) {\n"
            "    update_bits(REG_CHG_CTRL0, 0x01, 2, enable ? 1 : 0);\n"
            "}",
            "static int8_t s_en_term_cached = -1;\n\n"
            "static void set_en_term(bool enable) {\n"
            "    const int8_t want = enable ? 1 : 0;\n"
            "    if (s_en_term_cached == want) {\n"
            "        return;\n"
            "    }\n"
            "    if (update_bits(REG_CHG_CTRL0, 0x01, 2, static_cast<uint8_t>(want)) == ESP_OK) {\n"
            "        s_en_term_cached = want;\n"
            "    }\n"
            "}",
            "cx25601n cache set_en_term",
        )
        ctxt = replace_req(
            ctxt,
            "static void charger_vreg_task(void* arg) {\n"
            "    (void)arg;\n\n"
            "    while (true) {\n"
            "        const uint32_t vreg_target = s_vreg_vol_mv;\n"
            "        const int32_t vbat_peek = battery_get_bat_voltage();\n"
            "        const bool below_cutoff = (vreg_target >= CX25601N_VREG_MIN_MV && vreg_target <= CX25601N_VREG_MAX_MV &&\n"
            "                                   vbat_peek >= 2500 && static_cast<uint32_t>(vbat_peek) < vreg_target);\n"
            "        vTaskDelay(pdMS_TO_TICKS(below_cutoff ? 2000 : 10000));\n\n"
            "        if (vreg_target < CX25601N_VREG_MIN_MV || vreg_target > CX25601N_VREG_MAX_MV) {\n"
            "            continue;\n"
            "        }\n\n"
            "        apply_vreg_fixed(vreg_target);\n\n"
            "        const int32_t vbat = battery_get_bat_voltage();",
            "static void charger_vreg_task(void* arg) {\n"
            "    (void)arg;\n"
            "    bool fast_poll = false;\n\n"
            "    while (true) {\n"
            "        vTaskDelay(pdMS_TO_TICKS(fast_poll ? 2000 : 15000));\n"
            "        const uint32_t vreg_target = s_vreg_vol_mv;\n\n"
            "        if (vreg_target < CX25601N_VREG_MIN_MV || vreg_target > CX25601N_VREG_MAX_MV) {\n"
            "            fast_poll = false;\n"
            "            continue;\n"
            "        }\n\n"
            "        apply_vreg_fixed(vreg_target);\n\n"
            "        const int32_t vbat = battery_get_bat_voltage();",
            "cx25601n single VBAT poll",
        )
        ctxt = replace_req(
            ctxt,
            "        xSemaphoreTake(s_lock, portMAX_DELAY);\n"
            "        set_en_term(!vbat_below);\n"
            "        xSemaphoreGive(s_lock);\n\n"
            "        if (idle && ima < 5 && vbat_below) {\n"
            "            kick_recharge(vbat, vreg_target);\n"
            "        }\n"
            "    }\n"
            "}",
            "        xSemaphoreTake(s_lock, portMAX_DELAY);\n"
            "        set_en_term(!vbat_below);\n"
            "        xSemaphoreGive(s_lock);\n\n"
            "        if (idle && ima < 5 && vbat_below) {\n"
            "            kick_recharge(vbat, vreg_target);\n"
            "        }\n"
            "        const bool near_cutoff = (vbat >= 2500 && vbat <= kUvBatfetShutdownMv + 150);\n"
            "        fast_poll = charging || near_cutoff || (have_stat && stat != CX25601N_CHG_STAT_NOT);\n"
            "    }\n"
            "}",
            "cx25601n adaptive 2s/15s cadence",
        )
        ctxt = replace_req(
            ctxt,
            "#include \"esp_check.h\"",
            "#include <atomic>\n#include \"esp_check.h\"",
            "cx25601n atomic header",
        )
        ctxt = replace_req(
            ctxt,
            "static bool s_vreg_suspended = false;",
            "static bool s_vreg_suspended = false;\n"
            "static std::atomic<bool> s_vreg_suspend_req{false};\n"
            "static SemaphoreHandle_t s_vreg_suspended_sem = nullptr;",
            "cx25601n cooperative suspend state",
        )
        ctxt = replace_req(
            ctxt,
            "    s_lock = xSemaphoreCreateMutex();\n"
            "    if (!s_lock) {\n"
            "        return ESP_ERR_NO_MEM;\n"
            "    }",
            "    s_lock = xSemaphoreCreateMutex();\n"
            "    s_vreg_suspended_sem = xSemaphoreCreateBinary();\n"
            "    if (!s_lock || !s_vreg_suspended_sem) {\n"
            "        return ESP_ERR_NO_MEM;\n"
            "    }",
            "cx25601n suspend sem init",
        )
        ctxt = replace_req(
            ctxt,
            "    while (true) {\n"
            "        vTaskDelay(pdMS_TO_TICKS(fast_poll ? 2000 : 15000));",
            "    while (true) {\n"
            "        if (s_vreg_suspend_req.load(std::memory_order_acquire)) {\n"
            "            if (s_vreg_suspended_sem) xSemaphoreGive(s_vreg_suspended_sem);\n"
            "            while (s_vreg_suspend_req.load(std::memory_order_acquire)) {\n"
            "                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);\n"
            "            }\n"
            "            continue;\n"
            "        }\n"
            "        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(fast_poll ? 2000 : 15000));\n"
            "        if (s_vreg_suspend_req.load(std::memory_order_acquire)) {\n"
            "            continue;\n"
            "        }",
            "cx25601n cooperative loop pause",
        )
        ctxt = replace_req(
            ctxt,
            "void cx25601n_vreg_suspend_for_sleep(void) {\n"
            "    if (s_vreg_task == nullptr || s_vreg_suspended) {\n"
            "        return;\n"
            "    }\n"
            "    vTaskSuspend(s_vreg_task);\n"
            "    s_vreg_suspended = true;\n"
            "    vTaskDelay(pdMS_TO_TICKS(1));\n"
            "}\n\n"
            "void cx25601n_vreg_resume_after_sleep(void) {\n"
            "    if (s_vreg_task == nullptr || !s_vreg_suspended) {\n"
            "        return;\n"
            "    }\n"
            "    s_vreg_suspended = false;\n"
            "    vTaskResume(s_vreg_task);\n"
            "}",
            "void cx25601n_vreg_suspend_for_sleep(void) {\n"
            "    if (s_vreg_task == nullptr || s_vreg_suspended) {\n"
            "        return;\n"
            "    }\n"
            "    if (s_vreg_suspended_sem) {\n"
            "        while (xSemaphoreTake(s_vreg_suspended_sem, 0) == pdTRUE) {}\n"
            "    }\n"
            "    s_vreg_suspend_req.store(true, std::memory_order_release);\n"
            "    xTaskNotifyGive(s_vreg_task);\n"
            "    if (s_vreg_suspended_sem) {\n"
            "        (void)xSemaphoreTake(s_vreg_suspended_sem, pdMS_TO_TICKS(150));\n"
            "    }\n"
            "    s_vreg_suspended = true;\n"
            "}\n\n"
            "void cx25601n_vreg_resume_after_sleep(void) {\n"
            "    if (s_vreg_task == nullptr || !s_vreg_suspended) {\n"
            "        return;\n"
            "    }\n"
            "    s_vreg_suspended = false;\n"
            "    s_vreg_suspend_req.store(false, std::memory_order_release);\n"
            "    xTaskNotifyGive(s_vreg_task);\n"
            "}",
            "cx25601n cooperative suspend/resume",
        )
        cx_cc.write_text(ctxt, encoding="utf-8")

    # Risk-free driver & hardware safety fixes:
    # 1) line_queue.c: single contiguous internal DRAM slab per queue (saves ~1.5-2 KB heap headers)
    lq_c = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "output_common" / "line_queue.c"
    if lq_c.exists():
        lq_txt = lq_c.read_text(encoding="utf-8")
        lq_txt = replace_req(
            lq_txt,
            "    size_t line_q_bytes = 0;\n"
            "    for (int i = 0; i < queue.size; i++) {\n"
            "        queue.bufs[i] = heap_caps_aligned_alloc(16, elem_buf_size, MALLOC_CAP_INTERNAL);\n"
            "        assert(queue.bufs[i] != NULL);\n"
            "        line_q_bytes += (size_t)elem_buf_size;\n"
            "    }",
            "    const size_t line_q_bytes = (size_t)queue.size * (size_t)elem_buf_size;\n"
            "    uint8_t* slab = heap_caps_aligned_alloc(16, line_q_bytes, MALLOC_CAP_INTERNAL);\n"
            "    assert(slab != NULL);\n"
            "    for (int i = 0; i < queue.size; i++) {\n"
            "        queue.bufs[i] = slab + (size_t)i * (size_t)elem_buf_size;\n"
            "    }",
            "line_queue contiguous slab init",
        )
        lq_txt = replace_req(
            lq_txt,
            "void lq_free(LineQueue_t* queue) {\n"
            "    for (int i = 0; i < queue->size; i++) {\n"
            "        heap_caps_free(queue->bufs[i]);\n"
            "    }\n\n"
            "    free(queue->bufs);\n"
            "}",
            "void lq_free(LineQueue_t* queue) {\n"
            "    if (queue->size > 0 && queue->bufs != NULL) {\n"
            "        heap_caps_free(queue->bufs[0]);\n"
            "    }\n"
            "    free(queue->bufs);\n"
            "}",
            "line_queue contiguous slab free",
        )
        lq_c.write_text(lq_txt, encoding="utf-8")

    # 2) wallpaper_frame.cc: mark full render_fb dirty when restoring/drawing wallpaper
    wf_cc = stage_dir / "main" / "ui" / "common" / "drawing" / "rendering" / "wallpaper_frame.cc"
    if wf_cc.exists():
        wf_txt = wf_cc.read_text(encoding="utf-8")
        wf_txt = replace_req(
            wf_txt,
            "    std::memcpy(frame, s_base.get(), FrameBytes());\n    return true;",
            "    std::memcpy(frame, s_base.get(), FrameBytes());\n"
            "    EpdMarkRenderDirtyRows(0, EpdGetFrameBuffer().height - 1);\n"
            "    return true;",
            "wallpaper_frame mark dirty rows",
        )
        wf_cc.write_text(wf_txt, encoding="utf-8")

    # 3) sc7a20h.cc: keep INT1 open-drain (0x02) on shared GPIO2 instead of push-pull high (0x00)
    sc_cc = stage_dir / "main" / "boards" / "common" / "sensor" / "sc7a20h" / "sc7a20h.cc"
    if sc_cc.exists():
        sc_txt = sc_cc.read_text(encoding="utf-8")
        sc_txt = replace_req(
            sc_txt,
            "    WriteReg(kRegCtrlReg6, 0x00);  // 推挽高有效：空闲驱高",
            "    WriteReg(kRegCtrlReg6, 0x02);  // Open-drain active-low on shared GPIO2",
            "sc7a20h open-drain INT1",
        )
        sc_cc.write_text(sc_txt, encoding="utf-8")

    # 4) sd_access.cc: always balance Enter() with Finish() even on f_close / f_closedir error
    sda_cc = stage_dir / "main" / "boards" / "common" / "storage" / "sd_access.cc"
    if sda_cc.exists():
        sda_txt = sda_cc.read_text(encoding="utf-8")
        sda_txt = replace_req(
            sda_txt,
            "FRESULT __wrap_f_close(FIL* file) {\n"
            "    FRESULT result = __real_f_close(file);\n"
            "    if (result == FR_OK) {\n"
            "        Finish();\n"
            "    }\n"
            "    return result;\n"
            "}",
            "FRESULT __wrap_f_close(FIL* file) {\n"
            "    FRESULT result = __real_f_close(file);\n"
            "    Finish();\n"
            "    return result;\n"
            "}",
            "sd_access __wrap_f_close Finish",
        )
        sda_txt = replace_req(
            sda_txt,
            "FRESULT __wrap_f_closedir(FF_DIR* dir) {\n"
            "    FRESULT result = __real_f_closedir(dir);\n"
            "    if (result == FR_OK) {\n"
            "        Finish();\n"
            "    }\n"
            "    return result;\n"
            "}",
            "FRESULT __wrap_f_closedir(FF_DIR* dir) {\n"
            "    FRESULT result = __real_f_closedir(dir);\n"
            "    Finish();\n"
            "    return result;\n"
            "}",
            "sd_access __wrap_f_closedir Finish",
        )
        sda_cc.write_text(sda_txt, encoding="utf-8")

    # 5) sd_log_writer.cc: wake via task notification instead of 500ms unconditional polling
    sdl_cc = stage_dir / "main" / "boards" / "common" / "storage" / "sd_log_writer.cc"
    if sdl_cc.exists():
        sdl_txt = sdl_cc.read_text(encoding="utf-8")
        sdl_txt = replace_req(
            sdl_txt,
            "static vprintf_like_t s_previous = nullptr;",
            "static vprintf_like_t s_previous = nullptr;\nstatic TaskHandle_t s_writer_task = nullptr;",
            "sd_log_writer task handle",
        )
        sdl_txt = replace_req(
            sdl_txt,
            "                s_used += len;\n"
            "                portEXIT_CRITICAL(&s_ring_mux);",
            "                s_used += len;\n"
            "                portEXIT_CRITICAL(&s_ring_mux);\n"
            "                if (s_writer_task != nullptr) xTaskNotifyGive(s_writer_task);",
            "sd_log_writer notify on log",
        )
        sdl_txt = replace_req(
            sdl_txt,
            "        vTaskDelay(pdMS_TO_TICKS(500));",
            "        ulTaskNotifyTake(pdTRUE, s_enabled.load(std::memory_order_relaxed) ? pdMS_TO_TICKS(2000) : portMAX_DELAY);",
            "sd_log_writer notify wait",
        )
        sdl_txt = replace_req(
            sdl_txt,
            "    if (FirmwareCreateTask(Writer, \"sd_log\", 4096, nullptr, 6, nullptr, 0,",
            "    if (FirmwareCreateTask(Writer, \"sd_log\", 4096, nullptr, 6, &s_writer_task, 0,",
            "sd_log_writer capture task handle",
        )
        sdl_txt = replace_req(
            sdl_txt,
            "void SdLogWriter_SetEnabled(bool enabled) {\n"
            "    s_enabled.store(enabled);\n"
            "    s_persist.store(true);  // serial persistence avoids out-of-order NVS tasks\n"
            "}",
            "void SdLogWriter_SetEnabled(bool enabled) {\n"
            "    s_enabled.store(enabled);\n"
            "    s_persist.store(true);  // serial persistence avoids out-of-order NVS tasks\n"
            "    if (s_writer_task != nullptr) xTaskNotifyGive(s_writer_task);\n"
            "}",
            "sd_log_writer notify on SetEnabled",
        )
        sdl_cc.write_text(sdl_txt, encoding="utf-8")

    # 6) tps65185.c: yield I2C bus & CPU between thermistor conversion polls
    tps_c = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "tps65185" / "tps65185.c"
    if tps_c.exists():
        tps_txt = tps_c.read_text(encoding="utf-8")
        tps_txt = replace_req(
            tps_txt,
            "        tries++;\n"
            "        if (tries >= 100) {\n"
            "            ESP_LOGE(\"epdiy\", \"thermistor read timeout!\");\n"
            "            break;\n"
            "        }\n"
            "    }",
            "        tries++;\n"
            "        if (tries >= 20) {\n"
            "            ESP_LOGE(\"epdiy\", \"thermistor read timeout!\");\n"
            "            break;\n"
            "        }\n"
            "        vTaskDelay(1);\n"
            "    }",
            "tps65185 thermistor poll yield",
        )
        tps_c.write_text(tps_txt, encoding="utf-8")

    # 7) pca9555.{h,c} & epd_board_adapter.c: 2-port config batching
    pca_h = stage_dir / "main" / "boards" / "common" / "io" / "pca9555" / "pca9555.h"
    if pca_h.exists():
        ph_txt = pca_h.read_text(encoding="utf-8")
        ph_txt = replace_req(
            ph_txt,
            "esp_err_t pca9555_set_config(i2c_port_t port, uint8_t config_value, int high_port);",
            "esp_err_t pca9555_set_config(i2c_port_t port, uint8_t config_value, int high_port);\n"
            "esp_err_t pca9555_set_values(i2c_port_t port, uint8_t p0, uint8_t p1);\n"
            "esp_err_t pca9555_set_configs(i2c_port_t port, uint8_t p0, uint8_t p1);",
            "pca9555.h batch decls",
        )
        pca_h.write_text(ph_txt, encoding="utf-8")
    pca_c = stage_dir / "main" / "boards" / "common" / "io" / "pca9555" / "pca9555.c"
    if pca_c.exists():
        pc_txt = pca_c.read_text(encoding="utf-8")
        pc_txt = replace_req(
            pc_txt,
            "esp_err_t pca9555_set_value(i2c_port_t port, uint8_t config_value, int high_port) {\n"
            "    return pca9555_write_single(port, REG_OUTPUT_PORT0 + high_port, config_value);\n"
            "}",
            "esp_err_t pca9555_set_value(i2c_port_t port, uint8_t config_value, int high_port) {\n"
            "    return pca9555_write_single(port, REG_OUTPUT_PORT0 + high_port, config_value);\n"
            "}\n\n"
            "esp_err_t pca9555_set_values(i2c_port_t port, uint8_t p0, uint8_t p1) {\n"
            "    uint8_t w_data[2] = {p0, p1};\n"
            "    return i2c_master_write_slave(port, REG_OUTPUT_PORT0, w_data, sizeof(w_data));\n"
            "}\n\n"
            "esp_err_t pca9555_set_configs(i2c_port_t port, uint8_t p0, uint8_t p1) {\n"
            "    uint8_t w_data[2] = {p0, p1};\n"
            "    return i2c_master_write_slave(port, REG_CONFIG_PORT0, w_data, sizeof(w_data));\n"
            "}",
            "pca9555.c batch impl",
        )
        pca_c.write_text(pc_txt, encoding="utf-8")
    epd_ba = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "panel" / "epd_board_adapter.c"
    if epd_ba.exists():
        ba_txt = epd_ba.read_text(encoding="utf-8")
        ba_txt = replace_req(
            ba_txt,
            "        pca9555_set_config(s_ioexp_port, 0xFF, CFG_PORT_CTRL);\n"
            "        pca9555_set_config(s_ioexp_port, 0xFF, CFG_PORT_INT);",
            "        pca9555_set_configs(s_ioexp_port, 0xFF, 0xFF);",
            "epd_board_adapter batch deinit configs",
        )
        epd_ba.write_text(ba_txt, encoding="utf-8")

    # 8) wifi_board.cc: stub GetNetwork() -> nullptr so LTO drops unused libesp-ml307.a (~16.4 KB flash)
    wb_cc = stage_dir / "main" / "boards" / "common" / "board" / "wifi_board.cc"
    if wb_cc.exists():
        wb_txt = wb_cc.read_text(encoding="utf-8")
        wb_txt = replace_req(
            wb_txt,
            "NetworkInterface* WifiBoard::GetNetwork() {\n"
            "    static EspNetwork network;\n"
            "    return &network;\n"
            "}",
            "NetworkInterface* WifiBoard::GetNetwork() {\n"
            "    return nullptr;\n"
            "}",
            "wifi_board stub GetNetwork",
        )
        wb_cc.write_text(wb_txt, encoding="utf-8")

    # 9) config.h: enforce [-2400, -1200] mV TPS65185 VCOM hard guardrail
    b_cfg = stage_dir / "main" / "boards" / "metalio-e-ink4-plus" / "config.h"
    if b_cfg.exists():
        bc_txt = b_cfg.read_text(encoding="utf-8")
        bc_txt = bc_txt.replace("#define EPD_VCOM_MIN_MV 1000", "#define EPD_VCOM_MIN_MV 1200", 1)
        bc_txt = bc_txt.replace("#define EPD_VCOM_MAX_MV 3000", "#define EPD_VCOM_MAX_MV 2400", 1)
        b_cfg.write_text(bc_txt, encoding="utf-8")

    # Enable LVGL image cache + 16-entry nibble LUT A1->A8 expansion in home_icon_decoder.cc (#6)
    hid_cc = stage_dir / "main" / "ui" / "common" / "drawing" / "rendering" / "home_icon_decoder.cc"
    if hid_cc.exists():
        htxt = hid_cc.read_text(encoding="utf-8")
        htxt = replace_req(
            htxt,
            "static lv_result_t Open(lv_image_decoder_t*, lv_image_decoder_dsc_t* dsc) {\n"
            "    auto* session = static_cast<HomeIconDecoderSession*>(\n"
            "        heap_caps_calloc(1, sizeof(HomeIconDecoderSession), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));\n"
            "    if (!session) {\n"
            "        ESP_LOGE(TAG, \"operation=decode stage=session result=no_memory\");\n"
            "        return LV_RESULT_INVALID;\n"
            "    }\n"
            "    const auto* source = static_cast<const lv_image_dsc_t*>(dsc->src);\n"
            "    const size_t size = size_t(dsc->header.stride) * source->header.h;\n"
            "    session->pixels = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));\n"
            "    if (!session->pixels) {\n"
            "        ESP_LOGE(TAG, \"operation=decode stage=pixels result=no_memory bytes=%u\", unsigned(size));\n"
            "        heap_caps_free(session);\n"
            "        return LV_RESULT_INVALID;\n"
            "    }\n"
            "    const uLongf expected = size_t(source->header.stride) * source->header.h;\n"
            "    uLongf decoded_size = expected;\n"
            "    const int result = uncompress(session->pixels, &decoded_size, source->data, source->data_size);\n"
            "    if (result != Z_OK || decoded_size != expected) {\n"
            "        ESP_LOGE(TAG, \"operation=decode stage=inflate result=%d bytes=%lu expected=%lu\", result,\n"
            "                 static_cast<unsigned long>(decoded_size), static_cast<unsigned long>(expected));\n"
            "        heap_caps_free(session->pixels);\n"
            "        heap_caps_free(session);\n"
            "        return LV_RESULT_INVALID;\n"
            "    }\n"
            "    // 倒序展开，避免覆盖尚未读取的位；每行末尾的填充位不参与绘制。\n"
            "    if (source->header.flags == kPackedA1) {\n"
            "        for (int y = source->header.h - 1; y >= 0; --y) {\n"
            "            for (int x = source->header.w - 1; x >= 0; --x) {\n"
            "                const uint8_t bit = (session->pixels[size_t(y) * source->header.stride + x / 8] >> (7 - x % 8)) & 1;\n"
            "                session->pixels[size_t(y) * dsc->header.stride + x] = bit ? 255 : 0;\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "    session->image.header = dsc->header;\n"
            "    session->image.data = session->pixels;\n"
            "    session->image.data_size = size;\n"
            "    session->image.unaligned_data = session->pixels;\n"
            "    session->image.handlers = lv_draw_buf_get_image_handlers();\n"
            "    dsc->user_data = session;\n"
            "    dsc->args.no_cache = true;\n"
            "    dsc->decoded = &session->image;\n"
            "    return LV_RESULT_OK;\n"
            "}\n\n"
            "static void Close(lv_image_decoder_t*, lv_image_decoder_dsc_t* dsc) {\n"
            "    auto* session = static_cast<HomeIconDecoderSession*>(dsc->user_data);\n"
            "    if (session) {\n"
            "        heap_caps_free(session->pixels);\n"
            "    }\n"
            "    heap_caps_free(session);\n"
            "    dsc->user_data = nullptr;\n"
            "    dsc->decoded = nullptr;\n"
            "}",
            "static const lv_draw_buf_handlers_t* HomeIconPsramHandlers() {\n"
            "    static lv_draw_buf_handlers_t s_handlers = [] {\n"
            "        lv_draw_buf_handlers_t h{};\n"
            "        lv_draw_buf_init_with_default_handlers(&h);\n"
            "        h.buf_malloc_cb = [](size_t sz, lv_color_format_t) -> void* {\n"
            "            return heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);\n"
            "        };\n"
            "        h.buf_free_cb = [](void* p) { heap_caps_free(p); };\n"
            "        return h;\n"
            "    }();\n"
            "    return &s_handlers;\n"
            "}\n\n"
            "static lv_result_t Open(lv_image_decoder_t* decoder, lv_image_decoder_dsc_t* dsc) {\n"
            "    const auto* source = static_cast<const lv_image_dsc_t*>(dsc->src);\n"
            "    lv_draw_buf_t* decoded = lv_draw_buf_create_ex(\n"
            "        HomeIconPsramHandlers(), source->header.w, source->header.h, LV_COLOR_FORMAT_A8, dsc->header.stride);\n"
            "    if (!decoded || !decoded->data) {\n"
            "        if (decoded) lv_draw_buf_destroy(decoded);\n"
            "        ESP_LOGE(TAG, \"operation=decode stage=pixels result=no_memory\");\n"
            "        return LV_RESULT_INVALID;\n"
            "    }\n"
            "    uint8_t* pixels = decoded->data;\n"
            "    const uLongf expected = size_t(source->header.stride) * source->header.h;\n"
            "    uLongf decoded_size = expected;\n"
            "    const int result = uncompress(pixels, &decoded_size, source->data, source->data_size);\n"
            "    if (result != Z_OK || decoded_size != expected) {\n"
            "        ESP_LOGE(TAG, \"operation=decode stage=uncompress result=%d size=%lu expected=%lu\",\n"
            "                 result, static_cast<unsigned long>(decoded_size), static_cast<unsigned long>(expected));\n"
            "        lv_draw_buf_destroy(decoded);\n"
            "        return LV_RESULT_INVALID;\n"
            "    }\n"
            "    if (source->header.flags == kPackedA1) {\n"
            "        static constexpr uint8_t kNibLut[16][4] = {\n"
            "            {0, 0, 0, 0},     {0, 0, 0, 255},     {0, 0, 255, 0},     {0, 0, 255, 255},\n"
            "            {0, 255, 0, 0},   {0, 255, 0, 255},   {0, 255, 255, 0},   {0, 255, 255, 255},\n"
            "            {255, 0, 0, 0},   {255, 0, 0, 255},   {255, 0, 255, 0},   {255, 0, 255, 255},\n"
            "            {255, 255, 0, 0}, {255, 255, 0, 255}, {255, 255, 255, 0}, {255, 255, 255, 255},\n"
            "        };\n"
            "        const int w = source->header.w;\n"
            "        const size_t src_stride = source->header.stride;\n"
            "        const size_t dst_stride = dsc->header.stride;\n"
            "        for (int y = source->header.h - 1; y >= 0; --y) {\n"
            "            const uint8_t* srow = pixels + size_t(y) * src_stride;\n"
            "            uint8_t* drow = pixels + size_t(y) * dst_stride;\n"
            "            int x = w;\n"
            "            const int tail = x & 7;\n"
            "            if (tail != 0) {\n"
            "                const int base = x - tail;\n"
            "                const uint8_t b = srow[base >> 3];\n"
            "                for (int k = tail - 1; k >= 0; --k) {\n"
            "                    drow[base + k] = ((b >> (7 - k)) & 1) ? 255 : 0;\n"
            "                }\n"
            "                x = base;\n"
            "            }\n"
            "            for (int bx = (x >> 3) - 1; bx >= 0; --bx) {\n"
            "                const uint8_t b = srow[bx];\n"
            "                const uint8_t* hi = kNibLut[b >> 4];\n"
            "                const uint8_t* lo = kNibLut[b & 0x0f];\n"
            "                uint8_t* out = drow + (bx << 3);\n"
            "                out[7] = lo[3]; out[6] = lo[2]; out[5] = lo[1]; out[4] = lo[0];\n"
            "                out[3] = hi[3]; out[2] = hi[2]; out[1] = hi[1]; out[0] = hi[0];\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "    dsc->user_data = nullptr;\n"
            "    dsc->decoded = decoded;\n"
            "    if (!dsc->args.no_cache && lv_image_cache_is_enabled()) {\n"
            "        lv_image_cache_data_t search_key{};\n"
            "        search_key.src_type = dsc->src_type;\n"
            "        search_key.src = dsc->src;\n"
            "        search_key.slot.size = decoded->data_size;\n"
            "        lv_cache_entry_t* entry = lv_image_decoder_add_to_cache(decoder, &search_key, decoded, nullptr);\n"
            "        if (entry != nullptr) {\n"
            "            dsc->cache_entry = entry;\n"
            "        }\n"
            "    }\n"
            "    return LV_RESULT_OK;\n"
            "}\n\n"
            "static void Close(lv_image_decoder_t*, lv_image_decoder_dsc_t* dsc) {\n"
            "    if ((dsc->args.no_cache || !lv_image_cache_is_enabled() || !dsc->cache_entry) && dsc->decoded) {\n"
            "        lv_draw_buf_destroy(const_cast<lv_draw_buf_t*>(dsc->decoded));\n"
            "    }\n"
            "    dsc->user_data = nullptr;\n"
            "    dsc->decoded = nullptr;\n"
            "}",
            "home_icon_decoder cache + nibble LUT",
        )
        hid_cc.write_text(htxt, encoding="utf-8")

    # Pair 2 pixels per byte in WallpaperFrame_Draw (#10)
    wf_cc = stage_dir / "main" / "ui" / "common" / "drawing" / "rendering" / "wallpaper_frame.cc"
    if wf_cc.exists():
        wtxt = wf_cc.read_text(encoding="utf-8")
        wtxt = replace_req(
            wtxt,
            "    for (int y = 0; y < image.height; ++y) {\n"
            "        for (int x = 0; x < image.width; ++x) {\n"
            "            const size_t index = size_t(y) * image.width + x;\n"
            "            const unsigned opacity = alpha.empty() ? 255 : alpha[index];\n"
            "            if (opacity == 0) {\n"
            "                continue;\n"
            "            }\n"
            "            // 竖屏：逻辑行写入物理列，逻辑列从物理底边向上。\n"
            "            const int px = top + y;\n"
            "            const int py = layout.height - 1 - (left + x);\n"
            "            if (px < 0 || py < 0 || px >= layout.width || py >= layout.height) {\n"
            "                return false;\n"
            "            }\n"
            "            #if CONFIG_DISPLAY_BACKEND_EPDIY\n"
            "            uint8_t& pair = frame[size_t(py) * stride + px / 2];\n"
            "            const int shift = (px & 1) * 4;\n"
            "            const unsigned gray = EpdL8Gray(image.pixels[index], opacity, (pair >> shift) & 15);\n"
            "            pair = (pair & ~(15 << shift)) | (gray << shift);\n"
            "            #else\n"
            "            auto& byte = frame[size_t(py) * stride + px / 8];\n"
            "            const uint8_t mask = 0x80u >> (px & 7);\n"
            "            unsigned value = DarkenImagePixel(image.pixels[index]);\n"
            "            const unsigned background = (byte & mask) ? 255 : 0;\n"
            "            value = (value * opacity + background * (255 - opacity) + 127) / 255;\n"
            "            static constexpr uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};\n"
            "            if (value > unsigned(bayer[py & 3][px & 3]) * 16 + 7) {\n"
            "                byte |= mask;\n"
            "            } else {\n"
            "                byte &= static_cast<uint8_t>(~mask);\n"
            "            }\n"
            "            #endif\n"
            "        }\n"
            "        if ((y & 63) == 0) {\n"
            "            taskYIELD();\n"
            "        }\n"
            "    }",
            "    #if CONFIG_DISPLAY_BACKEND_EPDIY\n"
            "    if (alpha.empty() && top >= 0 && top + image.height <= layout.width && left >= 0 &&\n"
            "        left + image.width <= layout.height) {\n"
            "        const int h = image.height;\n"
            "        const int w = image.width;\n"
            "        for (int y = 0; y < h;) {\n"
            "            const int px = top + y;\n"
            "            const uint8_t* row0 = image.pixels.data() + size_t(y) * w;\n"
            "            if ((px & 1) == 0 && (y + 1) < h) {\n"
            "                const uint8_t* row1 = row0 + w;\n"
            "                const int col_byte = px >> 1;\n"
            "                for (int x = 0; x < w; ++x) {\n"
            "                    const int py = layout.height - 1 - (left + x);\n"
            "                    frame[size_t(py) * stride + col_byte] =\n"
            "                        static_cast<uint8_t>((kEpdL8GrayLut[row1[x]] << 4) | kEpdL8GrayLut[row0[x]]);\n"
            "                }\n"
            "                y += 2;\n"
            "            } else {\n"
            "                const int col_byte = px >> 1;\n"
            "                const int shift = (px & 1) * 4;\n"
            "                for (int x = 0; x < w; ++x) {\n"
            "                    const int py = layout.height - 1 - (left + x);\n"
            "                    uint8_t& pair = frame[size_t(py) * stride + col_byte];\n"
            "                    pair = static_cast<uint8_t>((pair & ~(15 << shift)) | (kEpdL8GrayLut[row0[x]] << shift));\n"
            "                }\n"
            "                ++y;\n"
            "            }\n"
            "            if ((y & 63) <= 1) {\n"
            "                taskYIELD();\n"
            "            }\n"
            "        }\n"
            "        return true;\n"
            "    }\n"
            "    #endif\n"
            "    for (int y = 0; y < image.height; ++y) {\n"
            "        for (int x = 0; x < image.width; ++x) {\n"
            "            const size_t index = size_t(y) * image.width + x;\n"
            "            const unsigned opacity = alpha.empty() ? 255 : alpha[index];\n"
            "            if (opacity == 0) {\n"
            "                continue;\n"
            "            }\n"
            "            const int px = top + y;\n"
            "            const int py = layout.height - 1 - (left + x);\n"
            "            if (px < 0 || py < 0 || px >= layout.width || py >= layout.height) {\n"
            "                return false;\n"
            "            }\n"
            "            #if CONFIG_DISPLAY_BACKEND_EPDIY\n"
            "            uint8_t& pair = frame[size_t(py) * stride + px / 2];\n"
            "            const int shift = (px & 1) * 4;\n"
            "            const unsigned gray = EpdL8Gray(image.pixels[index], opacity, (pair >> shift) & 15);\n"
            "            pair = (pair & ~(15 << shift)) | (gray << shift);\n"
            "            #else\n"
            "            auto& byte = frame[size_t(py) * stride + px / 8];\n"
            "            const uint8_t mask = 0x80u >> (px & 7);\n"
            "            unsigned value = DarkenImagePixel(image.pixels[index]);\n"
            "            const unsigned background = (byte & mask) ? 255 : 0;\n"
            "            value = (value * opacity + background * (255 - opacity) + 127) / 255;\n"
            "            static constexpr uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};\n"
            "            if (value > unsigned(bayer[py & 3][px & 3]) * 16 + 7) {\n"
            "                byte |= mask;\n"
            "            } else {\n"
            "                byte &= static_cast<uint8_t>(~mask);\n"
            "            }\n"
            "            #endif\n"
            "        }\n"
            "        if ((y & 63) == 0) {\n"
            "            taskYIELD();\n"
            "        }\n"
            "    }",
            "wallpaper_frame paired pixel blit",
        )
        wf_cc.write_text(wtxt, encoding="utf-8")
    usb_vd = stage_dir / "main" / "boards" / "common" / "storage" / "usb_virtual_disk.cc"
    if usb_vd.exists():
        txt = usb_vd.read_text(encoding="utf-8")
        if "storage_cfg.fat_fs.config.max_files = 5;" in txt:
            usb_vd.write_text(txt.replace("storage_cfg.fat_fs.config.max_files = 5;",
                                          "storage_cfg.fat_fs.config.max_files = 48;", 1), encoding="utf-8")

    # Add PA suppression guard in epd_board_adapter.{h,c} so Bluetooth TX Mode 2 keeps onboard speaker PA OFF
    epd_hdr = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "panel" / "epd_board_adapter.h"
    if epd_hdr.exists():
        txt = epd_hdr.read_text(encoding="utf-8")
        if "epd_board_adapter_pa_set_suppressed" not in txt:
            txt = txt.replace(
                "esp_err_t epd_board_adapter_pa_set(bool on);",
                "esp_err_t epd_board_adapter_pa_set(bool on);\n"
                "void epd_board_adapter_pa_set_suppressed(bool suppressed);\n"
                "esp_err_t epd_board_adapter_bt_rail_set(bool on);\n"
                "bool epd_board_adapter_bt_rail_is_on(void);\n"
                "void epd_board_adapter_ioexp_irq_wake_from_isr(BaseType_t* higher_prio_woken);",
                1,
            )
            epd_hdr.write_text(txt, encoding="utf-8")
    epd_c = stage_dir / "main" / "boards" / "common" / "display" / "epdiy" / "panel" / "epd_board_adapter.c"
    if epd_c.exists():
        txt = epd_c.read_text(encoding="utf-8")
        if "epd_board_adapter_pa_set_suppressed" not in txt:
            txt = txt.replace(
                "esp_err_t epd_board_adapter_pa_set(bool on) {\n"
                "    return output_update(CFG_PORT_CTRL, CFG_PIN_PA_EN, on ? CFG_PIN_PA_EN : 0);\n"
                "}",
                "static volatile bool s_pa_suppressed = false;\n"
                "void epd_board_adapter_pa_set_suppressed(bool suppressed) {\n"
                "    s_pa_suppressed = suppressed;\n"
                "    if (suppressed) {\n"
                "        (void)output_update(CFG_PORT_CTRL, CFG_PIN_PA_EN, 0);\n"
                "    }\n"
                "}\n"
                "esp_err_t epd_board_adapter_pa_set(bool on) {\n"
                "    if (s_pa_suppressed) on = false;\n"
                "    return output_update(CFG_PORT_CTRL, CFG_PIN_PA_EN, on ? CFG_PIN_PA_EN : 0);\n"
                "}\n"
                "esp_err_t epd_board_adapter_bt_rail_set(bool on) {\n"
                "    if (!on) {\n"
                "        (void)output_update(CFG_PORT_CTRL, CFG_PIN_PA_EN, 0);\n"
                "    }\n"
                "    return output_update(CFG_PORT_INT, CFG_PIN_BT_PA_PWR, on ? CFG_PIN_BT_PA_PWR : 0);\n"
                "}\n"
                "bool epd_board_adapter_bt_rail_is_on(void) {\n"
                "    output_lock();\n"
                "    const bool on = (s_outputs[CFG_PORT_INT].desired & CFG_PIN_BT_PA_PWR) != 0;\n"
                "    output_unlock();\n"
                "    return on;\n"
                "}",
                1,
            )
            # Keep P14 (CFG_PIN_BT_PA_PWR = VOUT) ON at boot: it feeds the EPD PMIC (SY7636A/TPS65185) I2C rail.
            # Standby light sleep cuts & restores P14 dynamically via avocado_s31_standby_sleep_once().
            txt = txt.replace(
                "    return xSemaphoreTake(s_ioexp_irq_sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;",
                "    const TickType_t ticks = (timeout_ms == UINT32_MAX) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);\n"
                "    return xSemaphoreTake(s_ioexp_irq_sem, ticks) == pdTRUE;\n"
                "}\n\n"
                "void epd_board_adapter_ioexp_irq_wake_from_isr(BaseType_t* higher_prio_woken) {\n"
                "    if (s_ioexp_irq_sem != NULL) {\n"
                "        BaseType_t dummy = pdFALSE;\n"
                "        xSemaphoreGiveFromISR(s_ioexp_irq_sem, higher_prio_woken ? higher_prio_woken : &dummy);\n"
                "    }",
                1,
            )
            txt = txt.replace(
                "    ESP_LOGE(TAG, \"PMIC power-on failed after 3 retries; restarting\");\n"
                "    esp_restart();",
                "    ESP_LOGE(TAG, \"PMIC power-on failed after 3 retries; deferring draw\");",
                1,
            )
            epd_c.write_text(txt, encoding="utf-8")

    # Lock BT UART1 to the 40 MHz XTAL clock (exact 115200 baud, immune to BBPLL/XTAL_X2/DFS quirks on ESP32-S31)
    bt_uart = stage_dir / "main" / "boards" / "common" / "audio" / "bluetooth" / "simple_uart.hpp"
    if bt_uart.exists():
        txt = bt_uart.read_text(encoding="utf-8")
        if "uartConfig.source_clk = UART_SCLK_DEFAULT;" in txt:
            bt_uart.write_text(
                txt.replace(
                    "uartConfig.source_clk = UART_SCLK_DEFAULT;",
                    "uartConfig.source_clk = UART_SCLK_XTAL;",
                    1,
                ),
                encoding="utf-8",
            )

    # Auto-recover BT audio chip stuck in old AT+MODE=4 sleep:
    # Stage A: BCLK (GPIO42) open-drain LOW 700ms wake pulse (CloudZao LitePulseBtChipWake pattern)
    # Stage B: OTA-abort recovery (RecoverUnresponsiveChip)
    # Stage C: Zero-back-power P14 cold reset (float UART1 + I2S pins while P14 is LOW)
    bt_cc = stage_dir / "main" / "boards" / "common" / "audio" / "bluetooth" / "bluetooth_audio.cc"
    if bt_cc.exists():
        txt = bt_cc.read_text(encoding="utf-8")
        txt = re.sub(
            r"/\*\*[\s\S]*?static bool RecoverUnresponsiveChip\(unsigned epoch\) \{[\s\S]*?\n\}\n\n",
            "",
            txt,
            count=1,
        )
        txt = txt.replace(
            "uart.begin(BT_AUDIO_TX_PIN, BT_AUDIO_RX_PIN, 115200, config.uart_port, config.shared_gpio_uart)",
            "uart.begin(BT_AUDIO_TX_PIN, BT_AUDIO_RX_PIN, 115200, config.uart_port, true)",
            1,
        )
        if "PulseBtChipWakeBclk" not in txt:
            if "#include <driver/gpio.h>" not in txt:
                txt = txt.replace(
                    "#include <esp_heap_caps.h>",
                    "#include <driver/gpio.h>\n#include <driver/uart.h>\n#include <esp_heap_caps.h>",
                    1,
                )
            helper = (
                "static void PulseBtChipWakeBclk() {\n"
                "    const gpio_num_t bclk = AUDIO_I2S_BCLK;\n"
                "    gpio_set_direction(bclk, GPIO_MODE_INPUT);\n"
                "    const int initial = gpio_get_level(bclk);\n"
                "    for (int i = 0; i < 512; ++i) {\n"
                "        if (gpio_get_level(bclk) != initial) {\n"
                "            ESP_LOGI(TAG, \"BT BCLK active; skip wake pulse\");\n"
                "            return;\n"
                "        }\n"
                "    }\n"
                "    gpio_set_level(bclk, 0);\n"
                "    gpio_od_enable(bclk);\n"
                "    gpio_output_enable(bclk);\n"
                "    vTaskDelay(pdMS_TO_TICKS(700) + 1);\n"
                "    const int asserted = gpio_get_level(bclk);\n"
                "    gpio_output_disable(bclk);\n"
                "    gpio_od_disable(bclk);\n"
                "    ESP_LOGI(TAG, \"BT wake pulse BCLK(GPIO%d) before=%d low=%d released=%d RX(GPIO%d)=%d\",\n"
                "             static_cast<int>(bclk), initial, asserted, gpio_get_level(bclk),\n"
                "             static_cast<int>(BT_AUDIO_RX_PIN), gpio_get_level(BT_AUDIO_RX_PIN));\n"
                "}\n\n"
                "static void FloatBtCommPins(bool park) {\n"
                "    static const gpio_num_t pins[] = {\n"
                "        BT_AUDIO_TX_PIN, BT_AUDIO_RX_PIN,\n"
                "        AUDIO_I2S_BCLK, AUDIO_I2S_WS, AUDIO_I2S_DOUT, AUDIO_I2S_DIN,\n"
                "    };\n"
                "    if (park) {\n"
                "        for (gpio_num_t p : pins) {\n"
                "            gpio_output_disable(p);\n"
                "            gpio_set_pull_mode(p, GPIO_FLOATING);\n"
                "        }\n"
                "    } else {\n"
                "        gpio_set_pull_mode(BT_AUDIO_RX_PIN, GPIO_PULLUP_ONLY);\n"
                "        gpio_output_enable(BT_AUDIO_TX_PIN);\n"
                "        uart_set_pin(s_config.uart_port, BT_AUDIO_TX_PIN, BT_AUDIO_RX_PIN,\n"
                "                     UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);\n"
                "    }\n"
                "}\n\n"
                "static void ModeWorker(void*) {"
            )
            txt = txt.replace("static void ModeWorker(void*) {", helper, 1)
            txt = txt.replace(
                "    const int retries = s_config.shared_gpio_uart ? 0 : 3;",
                "    const int retries = s_config.shared_gpio_uart ? 0 : 1;",
                1,
            )
            txt = txt.replace(
                "        if (!success && !s_config.shared_gpio_uart && PowerUnchanged(epoch)) {\n"
                "            success = RecoverUnresponsiveChip(epoch);\n"
                "        }\n"
                "        if (s_power_epoch.load() == epoch) {\n"
                "            s_ready_epoch.store(success ? epoch : ~0U);\n"
                "            // 同一电源周期失败后不因轮询重新启动一轮重试。\n"
                "            s_completed_epoch.store(epoch);\n"
                "        }\n"
                "        NotifyBootResetDone();\n"
                "        s_requested.store(false);\n"
                "        if (!success) {\n"
                "            ESP_LOGE(TAG, \"Audio mode unavailable after initialization\");\n"
                "        }",
                "        if (!success && !s_config.shared_gpio_uart && PowerUnchanged(epoch)) {\n"
                "            // Stage A: Mode 4 BCLK (GPIO42) open-drain LOW 700ms wake pulse\n"
                "            PulseBtChipWakeBclk();\n"
                "            vTaskDelay(pdMS_TO_TICKS(500));\n"
                "            for (int r = 0; r < 2 && PowerUnchanged(epoch); ++r) {\n"
                "                if (ApplyMode(epoch)) { success = true; break; }\n"
                "                vTaskDelay(pdMS_TO_TICKS(300));\n"
                "            }\n"
                "        }\n"
                "        if (!success && !s_config.shared_gpio_uart && PowerUnchanged(epoch)) {\n"
                "            // Stage C: Zero-back-power P14 cold reset\n"
                "            ESP_LOGW(TAG, \"BT chip still unresponsive -> parking UART1 pins & cycling P14 power rail\");\n"
                "            FloatBtCommPins(true);\n"
                "            const esp_err_t rst_err = power_hw_bt_power_reset();\n"
                "            FloatBtCommPins(false);\n"
                "            if (rst_err == ESP_OK) {\n"
                "                epoch = s_power_epoch.load();\n"
                "                vTaskDelay(pdMS_TO_TICKS(900));\n"
                "                ESP_LOGI(TAG, \"BT post-P14 reset RX(GPIO%d)=%d\",\n"
                "                         static_cast<int>(BT_AUDIO_RX_PIN), gpio_get_level(BT_AUDIO_RX_PIN));\n"
                "                for (int r = 0; r < 2 && PowerUnchanged(epoch); ++r) {\n"
                "                    if (ApplyMode(epoch)) { success = true; break; }\n"
                "                    vTaskDelay(pdMS_TO_TICKS(500));\n"
                "                }\n"
                "            }\n"
                "        }\n"
                "        if (s_power_epoch.load() == epoch) {\n"
                "            s_ready_epoch.store(success ? epoch : ~0U);\n"
                "            // 同一电源周期失败后不因轮询重新启动一轮重试。\n"
                "            s_completed_epoch.store(epoch);\n"
                "        }\n"
                "        NotifyBootResetDone();\n"
                "        s_requested.store(false);\n"
                "        if (success) {\n"
                "            ESP_LOGI(TAG, \"Audio mode 1 READY (epoch=%u)\", epoch);\n"
                "        } else {\n"
                "            ESP_LOGE(TAG, \"Audio mode unavailable after initialization\");\n"
                "        }",
                1,
            )
            bt_cc.write_text(txt, encoding="utf-8")

    # Allow 40 MHz XTAL idle scaling ONLY in Idle (<=80 MHz); strictly pin PLL during Active/Special (320 MHz)
    # so EPD waveform scans never suffer mid-frame CPU/APB clock drops or PCLK/CKV phase slip.
    pwr_hw_cc = stage_dir / "main" / "boards" / "common" / "power" / "power_hw.cc"
    if pwr_hw_cc.exists():
        txt = pwr_hw_cc.read_text(encoding="utf-8")
        old_cfg = (
            "    esp_pm_config_t cfg = {\n"
            "        .max_freq_mhz = mhz,\n"
            "        .min_freq_mhz = mhz,\n"
            "        .light_sleep_enable = false,\n"
            "    };"
        )
        new_cfg = (
            "    esp_pm_config_t cfg = {\n"
            "        .max_freq_mhz = mhz,\n"
            "        .min_freq_mhz = (mhz <= 80 && mhz >= 40) ? 40 : mhz,\n"
            "        .light_sleep_enable = false,\n"
            "    };"
        )
        if old_cfg in txt:
            pwr_hw_cc.write_text(txt.replace(old_cfg, new_cfg, 1), encoding="utf-8")

    # Frontlight perceptual gamma/quadratic curve (ultra-dim 1-15% night steps) + clean ledc_stop() when off
    fl_cc = stage_dir / "main" / "boards" / "common" / "display" / "frontlight.cc"
    if fl_cc.exists():
        txt = fl_cc.read_text(encoding="utf-8")
        old_fl_apply = (
            "    if (drive_mode_ == FrontlightDriveMode::kPwm) {\n"
            "        const uint32_t duty = (FL_DUTY_MAX * brightness * BOARD_FRONTLIGHT_MAX_OUTPUT_PERCENT) / 10000;\n"
            "        const uint32_t cool_mix = std::min<unsigned>(100, 2 * (100 - warmth_));\n"
            "        const uint32_t warm_mix = std::min<unsigned>(100, 2 * warmth_);\n"
            "        ledc_set_duty(FL_LEDC_MODE, FL_CH_COOL, cool_on ? duty * cool_mix / 100 : 0);\n"
            "        ledc_update_duty(FL_LEDC_MODE, FL_CH_COOL);\n"
            "        ledc_set_duty(FL_LEDC_MODE, FL_CH_WARM, warm_on ? duty * warm_mix / 100 : 0);\n"
            "        ledc_update_duty(FL_LEDC_MODE, FL_CH_WARM);\n"
            "        return;\n"
            "    }"
        )
        new_fl_apply = (
            "    if (drive_mode_ == FrontlightDriveMode::kPwm) {\n"
            "        const uint32_t max_duty = (FL_DUTY_MAX * BOARD_FRONTLIGHT_MAX_OUTPUT_PERCENT) / 100;\n"
            "        const uint32_t b = brightness;\n"
            "        const uint32_t cool_mix = std::min<unsigned>(100, 2 * (100 - warmth_));\n"
            "        const uint32_t warm_mix = std::min<unsigned>(100, 2 * warmth_);\n"
            "        const uint32_t cool_duty = (cool_on && b > 0 && cool_mix > 0)\n"
            "            ? std::max<uint32_t>(1, (max_duty * b * b * cool_mix + 500000u) / 1000000u) : 0;\n"
            "        const uint32_t warm_duty = (warm_on && b > 0 && warm_mix > 0)\n"
            "            ? std::max<uint32_t>(1, (max_duty * b * b * warm_mix + 500000u) / 1000000u) : 0;\n"
            "        if (cool_duty == 0) {\n"
            "            ledc_stop(FL_LEDC_MODE, FL_CH_COOL, 0);\n"
            "            gpio_set_level(cool_pin_, 0);\n"
            "        } else {\n"
            "            ledc_set_duty(FL_LEDC_MODE, FL_CH_COOL, cool_duty);\n"
            "            ledc_update_duty(FL_LEDC_MODE, FL_CH_COOL);\n"
            "        }\n"
            "        if (warm_duty == 0) {\n"
            "            ledc_stop(FL_LEDC_MODE, FL_CH_WARM, 0);\n"
            "            gpio_set_level(warm_pin_, 0);\n"
            "        } else {\n"
            "            ledc_set_duty(FL_LEDC_MODE, FL_CH_WARM, warm_duty);\n"
            "            ledc_update_duty(FL_LEDC_MODE, FL_CH_WARM);\n"
            "        }\n"
            "        return;\n"
            "    }"
        )
        if old_fl_apply in txt:
            txt = txt.replace(old_fl_apply, new_fl_apply, 1)
        old_cct = (
            "    } else if (cct == FrontlightCct::kBoth) {\n"
            "        warmth_ = 50;\n"
            "    }"
        )
        new_cct = (
            "    } else if (cct == FrontlightCct::kBoth && (warmth_ == 0 || warmth_ == 100)) {\n"
            "        warmth_ = 50;\n"
            "    }"
        )
        if old_cct in txt:
            txt = txt.replace(old_cct, new_cct, 1)
        old_fl_low = (
            "    brightness_ = 0;\n"
            "    target_brightness_ = 0;\n"
            "    ApplyOutput(0);"
        )
        new_fl_low = (
            "    brightness_ = 0;\n"
            "    target_brightness_ = 0;\n"
            "    if (drive_mode_ == FrontlightDriveMode::kPwm) {\n"
            "        ledc_stop(FL_LEDC_MODE, FL_CH_COOL, 0);\n"
            "        ledc_stop(FL_LEDC_MODE, FL_CH_WARM, 0);\n"
            "    }\n"
            "    gpio_set_level(cool_pin_, 0);\n"
            "    gpio_set_level(warm_pin_, 0);"
        )
        if old_fl_low in txt:
            txt = txt.replace(old_fl_low, new_fl_low, 1)
        fl_cc.write_text(txt, encoding="utf-8")

    # Export safe Avocado standby light-sleep helper (keeps FATFS mounted, cuts P0.5 + optional P1.4,
    # hibernates FT6336U, calls S31SleepLightSleep with Espressif MPLL wake workaround).
    pwr_hw_h = stage_dir / "main" / "boards" / "common" / "power" / "power_hw.h"
    if pwr_hw_h.exists():
        txt = pwr_hw_h.read_text(encoding="utf-8")
        if "avocado_s31_standby_sleep_once" not in txt:
            txt = txt.replace(
                "uint32_t power_hw_take_key_wake_latch(void);",
                "uint32_t power_hw_take_key_wake_latch(void);\n\n"
                "/** @brief Avocado OS standby light sleep (keeps SD mounted). Returns 1=key wake, 0=timer wake, -1=skipped. */\n"
                "int avocado_s31_standby_sleep_once(uint64_t max_sleep_us, bool cut_bt_rail);",
                1,
            )
            pwr_hw_h.write_text(txt, encoding="utf-8")

    e4p_pwr = stage_dir / "main" / "boards" / "common" / "power" / "topology" / "eink4_plus_power_hw.cc"
    if e4p_pwr.exists():
        txt = e4p_pwr.read_text(encoding="utf-8")
        # Eliminate 800 ms unconditional battery-wake stall waiting for USB-Serial-JTAG host
        old_usj = "static constexpr int kUsjReviveWaitConnectedMs = 800;"
        new_usj = "static constexpr int kUsjReviveWaitConnectedMs = 0;"
        if old_usj in txt:
            txt = txt.replace(old_usj, new_usj, 1)
        elif new_usj not in txt:
            raise RuntimeError("apply_overlay: missing kUsjReviveWaitConnectedMs anchor")
        if "avocado_s31_standby_sleep_once" not in txt:
            txt = txt.replace(
                '#include "boards/common/input/input.h"',
                '#include "boards/common/input/input.h"\n#include "boards/common/power/cx25601n/cx25601n.h"\n#include "boards/common/rtc/pcf8563/pcf8563.h"\n#include <driver/uart.h>\nextern bool AvocadoIsEpdBusy();\nextern bool AvocadoRtcAlarmArmed();\nextern void AvocadoNotifyCpuActivity();',
                1,
            )
            helper = (
                "\nstatic void AvocadoIsolateBtUart(bool park) {\n"
                "    if (park) {\n"
                "        gpio_output_disable(BT_AUDIO_TX_PIN);\n"
                "        gpio_set_pull_mode(BT_AUDIO_TX_PIN, GPIO_FLOATING);\n"
                "        gpio_output_disable(BT_AUDIO_RX_PIN);\n"
                "        gpio_set_pull_mode(BT_AUDIO_RX_PIN, GPIO_FLOATING);\n"
                "    } else if (SimpleUart::getInstance().isInitialized()) {\n"
                "        gpio_set_pull_mode(BT_AUDIO_RX_PIN, GPIO_PULLUP_ONLY);\n"
                "        gpio_output_enable(BT_AUDIO_TX_PIN);\n"
                "        uart_set_pin(UART_NUM_1, BT_AUDIO_TX_PIN, BT_AUDIO_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);\n"
                "    }\n"
                "}\n\n"
                "int avocado_s31_standby_sleep_once(uint64_t max_sleep_us, bool cut_bt_rail) {\n"
                "    if (AvocadoIsEpdBusy()) {\n"
                "        return -1;\n"
                "    }\n"
                "    if (InputHasStandbyKey() || gpio_get_level(BOOT_BUTTON_GPIO) == 0) {\n"
                "        return 1;\n"
                "    }\n"
                "    if (epd_board_adapter_pmic_enter_sleep() != ESP_OK) {\n"
                "        return -1;\n"
                "    }\n"
                "    epd_board_adapter_bus_hold_low();\n"
                "    Accelerometer_ReleaseIntLine();\n"
                "    cx25601n_vreg_suspend_for_sleep();\n"
                "    if (ExpanderButtonInput_MaskForSleep() != ESP_OK) {\n"
                "        cx25601n_vreg_resume_after_sleep();\n"
                "        epd_board_adapter_bus_restore();\n"
                "        return -1;\n"
                "    }\n"
                "    const uint8_t key_mask = (1u << (EPD_IO_POWER & 7)) | (1u << (EPD_IO_VOL_UP & 7)) | (1u << (EPD_IO_VOL_DOWN & 7));\n"
                "    const bool rtc_armed = AvocadoRtcAlarmArmed();\n"
                "    const uint8_t wake_inputs = key_mask | (rtc_armed ? (1u << (EPD_IO_RTC_INT & 7)) : 0u);\n"
                "    if (!epd_board_adapter_ioexp_enable_key_wake_pins(wake_inputs) || !WaitIntLineHigh()) {\n"
                "        const bool boot_down = (gpio_get_level(BOOT_BUTTON_GPIO) == 0);\n"
                "        uint8_t p1 = 0xFF;\n"
                "        const bool have_p1 = epd_board_adapter_ioexp_read_port(1, &p1);\n"
                "        const bool key_down = boot_down || (have_p1 && ((p1 & key_mask) != key_mask));\n"
                "        if (!key_down && rtc_armed && Pcf8563::GetInstance().CheckAndClearAlarmFlag()) {\n"
                "            ExpanderButtonInput_ResumeAfterSleep();\n"
                "            cx25601n_vreg_resume_after_sleep();\n"
                "            epd_board_adapter_bus_restore();\n"
                "            return 2;\n"
                "        }\n"
                "        if (!key_down) {\n"
                "            Accelerometer_ReleaseIntLine();\n"
                "            cx25601n_vreg_resume_after_sleep();\n"
                "            epd_board_adapter_bus_restore();\n"
                "            return -1;\n"
                "        }\n"
                "        ExpanderButtonInput_ResumeAfterSleep();\n"
                "        cx25601n_vreg_resume_after_sleep();\n"
                "        epd_board_adapter_bus_restore();\n"
                "        return 1;\n"
                "    }\n"
                "    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);\n"
                "    if (!EnableGpio2Wake()) {\n"
                "        ExpanderButtonInput_ResumeAfterSleep();\n"
                "        cx25601n_vreg_resume_after_sleep();\n"
                "        epd_board_adapter_bus_restore();\n"
                "        return -1;\n"
                "    }\n"
                "    bool boot_armed = false;\n"
                "    if (gpio_wakeup_enable(BOOT_BUTTON_GPIO, GPIO_INTR_LOW_LEVEL) == ESP_OK &&\n"
                "        esp_sleep_enable_gpio_wakeup() == ESP_OK) {\n"
                "        boot_armed = true;\n"
                "    }\n"
                "    if (max_sleep_us > 0) {\n"
                "        esp_sleep_enable_timer_wakeup(max_sleep_us);\n"
                "    }\n"
                "    const bool bt_rail_was_on = epd_board_adapter_bt_rail_is_on();\n"
                "    bool bt_cut = false;\n"
                "    if (cut_bt_rail && bt_rail_was_on) {\n"
                "        BluetoothAudio_SetPa(false);\n"
                "        BluetoothAudio_OnPowerOff();\n"
                "        AvocadoIsolateBtUart(true);\n"
                "        bt_cut = (epd_board_adapter_bt_rail_set(false) == ESP_OK);\n"
                "    }\n"
                "    const bool p5_cut = (epd_board_adapter_sleep_cut_rails() == ESP_OK);\n"
                "    epd_board_adapter_bus_latch_for_sleep();\n"
                "    S31SleepBeginCycle();\n"
                "    const unsigned applied = kLsPmic | kLsBus | (p5_cut ? kLsRails : 0);\n"
                "    fflush(stdout);\n"
                "    const esp_err_t sleep_err = S31SleepLightSleep(applied);\n"
                "    const uint32_t causes = esp_sleep_get_wakeup_causes();\n"
                "    const bool boot_low = (gpio_get_level(BOOT_BUTTON_GPIO) == 0);\n"
                "    const bool int_low = (gpio_get_level(IO_EXPANDER_INT_GPIO) == 0);\n"
                "    bool ioexp_key_low = false;\n"
                "    uint8_t wake_port = 0xFF;\n"
                "    if (epd_board_adapter_ioexp_read_port(1, &wake_port)) {\n"
                "        const bool pwr_low = !(wake_port & (1u << (EPD_IO_POWER & 7)));\n"
                "        const bool vu_low = !(wake_port & (1u << (EPD_IO_VOL_UP & 7)));\n"
                "        const bool vd_low = !(wake_port & (1u << (EPD_IO_VOL_DOWN & 7)));\n"
                "        ioexp_key_low = pwr_low || vu_low || vd_low;\n"
                "    }\n"
                "    if (boot_armed) {\n"
                "        gpio_wakeup_disable(BOOT_BUTTON_GPIO);\n"
                "        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);\n"
                "    }\n"
                "    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_EXT1);\n"
                "    if (max_sleep_us > 0) {\n"
                "        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);\n"
                "    }\n"
                "    if (bt_cut && bt_rail_was_on) {\n"
                "        epd_board_adapter_bt_rail_set(true);\n"
                "    }\n"
                "    if (p5_cut) {\n"
                "        epd_board_adapter_sleep_restore_rails();\n"
                "    } else if (bt_cut && bt_rail_was_on) {\n"
                "        vTaskDelay(pdMS_TO_TICKS(POWER_RAIL_SETTLE_MS));\n"
                "    }\n"
                "    if (bt_cut && bt_rail_was_on) {\n"
                "        AvocadoIsolateBtUart(false);\n"
                "        BluetoothAudio_OnPowerRestored();\n"
                "    }\n"
                "    AvocadoNotifyCpuActivity();\n"
                "    epd_board_adapter_bus_restore();\n"
                "    cx25601n_vreg_resume_after_sleep();\n"
                "    bool rtc_fired = false;\n"
                "    if (AvocadoRtcAlarmArmed() && Pcf8563::GetInstance().CheckAndClearAlarmFlag()) {\n"
                "        rtc_fired = true;\n"
                "    }\n"
                "    // GPIO2 is shared with SC7A20H/PCF8563/TCA9555; never treat bare EXT1/int_low as a button wake without confirming a physical key.\n"
                "    bool key_woke = boot_low || ioexp_key_low;\n"
                "    if (!key_woke && !rtc_fired && sleep_err == ESP_OK &&\n"
                "        ((causes & (1u << ESP_SLEEP_WAKEUP_EXT1)) || (causes & (1u << ESP_SLEEP_WAKEUP_GPIO)) || int_low)) {\n"
                "        uint8_t ports[2] = {0xFF, 0xFF};\n"
                "        if (epd_board_adapter_ioexp_read_inputs(ports)) {\n"
                "            key_woke = ((ports[1] & key_mask) != key_mask) || (gpio_get_level(BOOT_BUTTON_GPIO) == 0);\n"
                "        }\n"
                "        if (!key_woke) {\n"
                "            ESP_LOGW(TAG, \"Suppressed spurious wake (causes=0x%lx int=%d P1=0x%02X)\",\n"
                "                     static_cast<unsigned long>(causes), int_low ? 1 : 0, ports[1]);\n"
                "            Accelerometer_ReleaseIntLine();\n"
                "        }\n"
                "    }\n"
                "    if (key_woke || rtc_fired || sleep_err != ESP_OK) {\n"
                "        ExpanderButtonInput_ResumeAfterSleep();\n"
                "    }\n"
                "    S31SleepCheckpoint(S31SleepPhase::Restored, applied);\n"
                "    // Drain any key-click emitted by waking button press so SleepWake doesn't immediately re-lock.\n"
                "    if (key_woke && !rtc_fired) {\n"
                "        (void)InputTakePowerClick();\n"
                "        InputEvent ev{};\n"
                "        while (InputTakeEvent(&ev)) {}\n"
                "    }\n"
                "    return key_woke ? 1 : ((sleep_err == ESP_OK) ? (rtc_fired ? 2 : 0) : -1);\n"
                "}\n"
            )
            e4p_pwr.write_text(txt.rstrip() + "\n" + helper, encoding="utf-8")

    # Harden staged esp-wifi-connect/wifi_station.{h,cc}:
    # - Add ConnectDirect() (direct STA connect without redundant driver teardown/scans, supports hidden SSIDs)
    # - Enable PMF capable + WPA3 SAE H2E + WPA1/2/3 threshold compatibility
    # - Track disconnect reason / fast-fail on exhausted auth retries
    ws_h = stage_dir / "components" / "esp-wifi-connect" / "include" / "wifi_station.h"
    if not ws_h.exists():
        raise RuntimeError(f"Expected file missing: {ws_h}")
    htxt = ws_h.read_text(encoding="utf-8")
    if "ConnectDirect(" not in htxt:
        old_h_pub = "    void AddAuth(const std::string &&ssid, const std::string &&password);\n"
        new_h_pub = (
            "    void AddAuth(const std::string &&ssid, const std::string &&password);\n"
            "    esp_err_t ConnectDirect(const std::string& ssid, const std::string& password,\n"
            "                            uint8_t channel = 0, uint8_t authmode = 0, bool compat_fallback = false);\n"
            "    void StopBackgroundScanTimer();\n"
            "    bool IsConnectExhausted() const { return connect_exhausted_.load(std::memory_order_acquire); }\n"
            "    uint8_t LastDisconnectReason() const { return last_disconnect_reason_.load(std::memory_order_acquire); }\n"
        )
        if old_h_pub not in htxt:
            raise RuntimeError("wifi_station.h patch anchor missing: public methods")
        htxt = htxt.replace(old_h_pub, new_h_pub, 1)
        old_h_priv = "    bool scanning_ = false; // 扫网中（未连上时相对关联/重连）\n"
        new_h_priv = (
            "    bool scanning_ = false; // 扫网中（未连上时相对关联/重连）\n"
            "    std::atomic<bool> skip_boot_scan_{false};\n"
            "    std::atomic<bool> direct_connect_{false};\n"
            "    std::atomic<bool> disconnect_drain_{false};\n"
            "    std::atomic<bool> connect_exhausted_{false};\n"
            "    std::atomic<bool> link_attempted_{false};\n"
            "    std::atomic<uint8_t> last_disconnect_reason_{0};\n"
        )
        if old_h_priv not in htxt:
            raise RuntimeError("wifi_station.h patch anchor missing: private fields")
        htxt = htxt.replace(old_h_priv, new_h_priv, 1)
        ws_h.write_text(htxt, encoding="utf-8")

    ws_cc = stage_dir / "components" / "esp-wifi-connect" / "wifi_station.cc"
    if not ws_cc.exists():
        raise RuntimeError(f"Expected file missing: {ws_cc}")
    txt = ws_cc.read_text(encoding="utf-8")

    def require_replace(src: str, old: str, new: str, label: str) -> str:
        if new in src:
            return src
        if old not in src:
            raise RuntimeError(f"wifi_station.cc patch anchor missing: {label}")
        return src.replace(old, new, 1)

    txt = require_replace(
        txt,
        "#define WIFI_EVENT_CONNECTED BIT0",
        "#define WIFI_EVENT_CONNECTED BIT0\n#define WIFI_EVENT_DISCONNECTED_BIT BIT1",
        "WIFI_EVENT_DISCONNECTED_BIT",
    )
    txt = require_replace(
        txt,
        "static void ApplyApSelection(wifi_config_t& config) {\n"
        "    config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;\n"
        "    config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;\n"
        "    config.sta.bssid_set = false;\n"
        "    memset(config.sta.bssid, 0, sizeof(config.sta.bssid));\n"
        "    config.sta.channel = 0;\n"
        "}",
        "static void ApplyApSelection(wifi_config_t& config, bool has_password = true,\n"
        "                             uint8_t channel = 0, uint8_t authmode_hint = 0,\n"
        "                             bool compat_fallback = false) {\n"
        "    if (channel >= 1 && channel <= 14) {\n"
        "        config.sta.scan_method = WIFI_FAST_SCAN;\n"
        "        config.sta.channel = channel;\n"
        "    } else {\n"
        "        config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;\n"
        "        config.sta.channel = 0;\n"
        "    }\n"
        "    config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;\n"
        "    config.sta.bssid_set = false;\n"
        "    memset(config.sta.bssid, 0, sizeof(config.sta.bssid));\n"
        "    if (!has_password) {\n"
        "        config.sta.pmf_cfg.capable = false;\n"
        "        config.sta.pmf_cfg.required = false;\n"
        "        config.sta.sae_pwe_h2e = WPA3_SAE_PWE_UNSPECIFIED;\n"
        "        config.sta.threshold.authmode = WIFI_AUTH_OPEN;\n"
        "    } else if (compat_fallback) {\n"
        "        config.sta.pmf_cfg.capable = false;\n"
        "        config.sta.pmf_cfg.required = false;\n"
        "        config.sta.sae_pwe_h2e = WPA3_SAE_PWE_UNSPECIFIED;\n"
        "        config.sta.threshold.authmode = WIFI_AUTH_WPA_PSK;\n"
        "    } else {\n"
        "        config.sta.pmf_cfg.capable = true;\n"
        "        config.sta.pmf_cfg.required = false;\n"
        "        config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;\n"
        "        const auto hint = static_cast<wifi_auth_mode_t>(authmode_hint);\n"
        "        config.sta.threshold.authmode = (hint == WIFI_AUTH_WPA3_PSK || hint == WIFI_AUTH_WPA2_WPA3_PSK)\n"
        "                                            ? WIFI_AUTH_WPA2_PSK\n"
        "                                            : WIFI_AUTH_WPA_PSK;\n"
        "    }\n"
        "}",
        "ApplyApSelection",
    )
    txt = require_replace(
        txt,
        "static esp_err_t ApplyWifiProfile() {\n"
        "    const auto error=esp_wifi_set_ps(WIFI_PS_NONE);\n"
        "    return error==ESP_OK ? esp_wifi_set_protocol(WIFI_IF_STA,WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N) : error;\n"
        "}",
        "static esp_err_t ApplyWifiProfile() {\n"
        "    const auto error = esp_wifi_set_ps(WIFI_PS_MIN_MODEM);\n"
        "    if (error != ESP_OK) return error;\n"
        "    esp_err_t perr = esp_wifi_set_protocol(WIFI_IF_STA,\n"
        "                                           WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N | WIFI_PROTOCOL_11AX);\n"
        "    if (perr != ESP_OK) {\n"
        "        perr = esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);\n"
        "    }\n"
        "    return perr;\n"
        "}",
        "ApplyWifiProfile",
    )

    txt = require_replace(
        txt,
        "    if (instance_any_id_ != nullptr) {\n"
        "        ESP_ERROR_CHECK(esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, instance_any_id_));\n"
        "        instance_any_id_ = nullptr;\n"
        "    }\n"
        "    if (instance_got_ip_ != nullptr) {\n"
        "        ESP_ERROR_CHECK(esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, instance_got_ip_));\n"
        "        instance_got_ip_ = nullptr;\n"
        "    }\n\n"
        "    // Reset the WiFi stack\n"
        "    const auto stopped=esp_wifi_stop();\n"
        "    if (stopped!=ESP_ERR_WIFI_NOT_STARTED && stopped!=ESP_ERR_WIFI_NOT_INIT) ESP_ERROR_CHECK(stopped);\n"
        "    const auto deinit=esp_wifi_deinit();\n"
        "    if (deinit!=ESP_ERR_WIFI_NOT_INIT) ESP_ERROR_CHECK(deinit);",
        "    if (instance_any_id_ != nullptr) {\n"
        "        const esp_err_t err = esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, instance_any_id_);\n"
        "        if (err != ESP_OK) {\n"
        "            ESP_LOGW(TAG, \"unregister WIFI_EVENT failed: %s\", esp_err_to_name(err));\n"
        "        }\n"
        "        instance_any_id_ = nullptr;\n"
        "    }\n"
        "    if (instance_got_ip_ != nullptr) {\n"
        "        const esp_err_t err = esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, instance_got_ip_);\n"
        "        if (err != ESP_OK) {\n"
        "            ESP_LOGW(TAG, \"unregister IP_EVENT failed: %s\", esp_err_to_name(err));\n"
        "        }\n"
        "        instance_got_ip_ = nullptr;\n"
        "    }\n\n"
        "    // Reset the WiFi stack safely without aborting on transient state errors\n"
        "    const auto stopped = esp_wifi_stop();\n"
        "    if (stopped != ESP_OK && stopped != ESP_ERR_WIFI_NOT_STARTED && stopped != ESP_ERR_WIFI_NOT_INIT) {\n"
        "        ESP_LOGW(TAG, \"esp_wifi_stop failed: %s\", esp_err_to_name(stopped));\n"
        "    }\n"
        "    const auto deinit = esp_wifi_deinit();\n"
        "    if (deinit != ESP_OK && deinit != ESP_ERR_WIFI_NOT_INIT) {\n"
        "        ESP_LOGW(TAG, \"esp_wifi_deinit failed: %s\", esp_err_to_name(deinit));\n"
        "    }",
        "WifiStation::Stop",
    )
    txt = require_replace(
        txt,
        "    if (enabled) {\n"
        "        if (station_netif_ != nullptr) return ResumeFromLp();\n"
        "        wifi_mode_t mode = WIFI_MODE_NULL;\n"
        "        if (esp_wifi_get_mode(&mode) == ESP_OK) return esp_wifi_start();\n"
        "        return Start();\n"
        "    }",
        "    if (enabled) {\n"
        "        if (station_netif_ != nullptr) return ResumeFromLp();\n"
        "        return Start();\n"
        "    }",
        "WifiStation::SetUserEnabled",
    )
    txt = require_replace(
        txt,
        "    ApplyApSelection(wifi_config);\n"
        "    // 回调执行期间可能已切换为 AP，驱动返回模式或停止错误时结束本次连接。",
        "    ApplyApSelection(wifi_config, !ap_record.password.empty());\n"
        "    // 回调执行期间可能已切换为 AP，驱动返回模式或停止错误时结束本次连接。\n"
        "    if (lp_paused_) return;\n"
        "    link_attempted_.store(true, std::memory_order_release);",
        "StartConnect ApplyApSelection",
    )
    txt = require_replace(
        txt,
        "    if (event_id == WIFI_EVENT_STA_START) {\n"
        "        if (this_->max_tx_power_ != 0) {\n"
        "            esp_wifi_set_max_tx_power(this_->max_tx_power_);\n"
        "        }\n"
        "        if (this_->fast_reconnect_on_start_) {\n"
        "            this_->fast_reconnect_on_start_ = false;\n"
        "            wifi_config_t cfg = {};\n"
        "            if (esp_wifi_get_config(WIFI_IF_STA, &cfg) == ESP_OK && cfg.sta.ssid[0] != '\\0') {\n"
        "                ApplyApSelection(cfg);\n"
        "                if (this_->lp_paused_ || esp_wifi_set_config(WIFI_IF_STA, &cfg) != ESP_OK) return;\n"
        "                this_->reconnect_count_ = 0;\n"
        "                this_->scanning_ = false;\n"
        "                if (this_->on_connect_ && !this_->ssid_.empty()) {\n"
        "                    this_->on_connect_(this_->ssid_);\n"
        "                }\n"
        "                esp_wifi_connect();\n"
        "                return;\n"
        "            }\n"
        "        }\n"
        "        this_->scanning_ = true;\n"
        "        esp_wifi_scan_start(nullptr, false);\n"
        "        if (this_->on_scan_begin_) {\n"
        "            this_->on_scan_begin_();\n"
        "        }",
        "    if (event_id == WIFI_EVENT_STA_START) {\n"
        "        if (this_->max_tx_power_ != 0) {\n"
        "            esp_wifi_set_max_tx_power(this_->max_tx_power_);\n"
        "        }\n"
        "        if (this_->skip_boot_scan_.exchange(false, std::memory_order_acq_rel)) {\n"
        "            this_->scanning_ = false;\n"
        "            return;\n"
        "        }\n"
        "        if (this_->fast_reconnect_on_start_) {\n"
        "            this_->fast_reconnect_on_start_ = false;\n"
        "            wifi_config_t cfg = {};\n"
        "            if (esp_wifi_get_config(WIFI_IF_STA, &cfg) == ESP_OK && cfg.sta.ssid[0] != '\\0') {\n"
        "                ApplyApSelection(cfg, cfg.sta.password[0] != '\\0');\n"
        "                if (this_->lp_paused_ || esp_wifi_set_config(WIFI_IF_STA, &cfg) != ESP_OK) return;\n"
        "                this_->reconnect_count_ = 0;\n"
        "                this_->scanning_ = false;\n"
        "                this_->link_attempted_.store(true, std::memory_order_release);\n"
        "                if (this_->on_connect_ && !this_->ssid_.empty()) {\n"
        "                    this_->on_connect_(this_->ssid_);\n"
        "                }\n"
        "                esp_wifi_connect();\n"
        "                return;\n"
        "            }\n"
        "        }\n"
        "        this_->scanning_ = true;\n"
        "        esp_wifi_scan_start(nullptr, false);\n"
        "        if (this_->on_scan_begin_) {\n"
        "            this_->on_scan_begin_();\n"
        "        }",
        "WifiEventHandler STA_START",
    )
    txt = require_replace(
        txt,
        "    // Clear event group bits to prevent WaitForConnected from returning prematurely on restart\n"
        "    xEventGroupClearBits(event_group_, WIFI_EVENT_CONNECTED);\n"
        "    lp_paused_ = false;",
        "    // Clear event group bits to prevent WaitForConnected from returning prematurely on restart\n"
        "    xEventGroupClearBits(event_group_, WIFI_EVENT_CONNECTED);\n"
        "    lp_paused_ = false;\n"
        "    link_attempted_.store(false, std::memory_order_release);",
        "WifiStation::Stop clear link_attempted",
    )
    txt = require_replace(
        txt,
        "void WifiStation::WifiEventHandler(void* arg, esp_event_base_t /*event_base*/, int32_t event_id, void* /*event_data*/) {",
        "void WifiStation::WifiEventHandler(void* arg, esp_event_base_t /*event_base*/, int32_t event_id, void* event_data) {",
        "WifiEventHandler signature",
    )
    txt = require_replace(
        txt,
        "    } else if (event_id == WIFI_EVENT_STA_DISCONNECTED) {\n"
        "        xEventGroupClearBits(this_->event_group_, WIFI_EVENT_CONNECTED);\n"
        "        if (this_->reconnect_count_ < MAX_RECONNECT_COUNT) {\n"
        "            this_->scanning_ = false;\n"
        "            if (this_->on_connect_ && !this_->ssid_.empty()) {\n"
        "                this_->on_connect_(this_->ssid_);\n"
        "            }\n"
        "            esp_wifi_connect();\n"
        "            this_->reconnect_count_++;\n"
        "            ESP_LOGI(TAG, \"Reconnecting %s (attempt %d / %d)\", this_->ssid_.c_str(), this_->reconnect_count_, MAX_RECONNECT_COUNT);\n"
        "            return;\n"
        "        }\n\n"
        "        if (!this_->connect_queue_.empty()) {\n"
        "            this_->StartConnect();\n"
        "            return;\n"
        "        }\n"
        "        \n"
        "        ESP_LOGI(TAG, \"No more AP to connect, wait for next scan\");\n"
        "        if (this_->timer_handle_ != nullptr && !this_->lp_paused_) {\n"
        "            esp_timer_start_once(this_->timer_handle_, kScanRetryUs);\n"
        "        }\n"
        "    }",
        "    } else if (event_id == WIFI_EVENT_STA_DISCONNECTED) {\n"
        "        xEventGroupClearBits(this_->event_group_, WIFI_EVENT_CONNECTED);\n"
        "        xEventGroupSetBits(this_->event_group_, WIFI_EVENT_DISCONNECTED_BIT);\n"
        "        uint8_t reason = 0;\n"
        "        if (event_data) {\n"
        "            reason = static_cast<const wifi_event_sta_disconnected_t*>(event_data)->reason;\n"
        "            this_->last_disconnect_reason_.store(reason, std::memory_order_release);\n"
        "        }\n"
        "        if (this_->disconnect_drain_.load(std::memory_order_acquire)) {\n"
        "            this_->link_attempted_.store(false, std::memory_order_release);\n"
        "            return;\n"
        "        }\n"
        "        const int max_retries = this_->direct_connect_.load(std::memory_order_acquire) ? 2 : MAX_RECONNECT_COUNT;\n"
        "        if (this_->reconnect_count_ < max_retries) {\n"
        "            this_->scanning_ = false;\n"
        "            if (this_->on_connect_ && !this_->ssid_.empty()) {\n"
        "                this_->on_connect_(this_->ssid_);\n"
        "            }\n"
        "            esp_wifi_connect();\n"
        "            this_->reconnect_count_++;\n"
        "            ESP_LOGI(TAG, \"Reconnecting %s (attempt %d / %d, reason=%u)\", this_->ssid_.c_str(), this_->reconnect_count_, max_retries, static_cast<unsigned>(reason));\n"
        "            return;\n"
        "        }\n\n"
        "        if (!this_->connect_queue_.empty()) {\n"
        "            this_->StartConnect();\n"
        "            return;\n"
        "        }\n"
        "        const bool was_direct = this_->direct_connect_.exchange(false, std::memory_order_release);\n"
        "        this_->link_attempted_.store(false, std::memory_order_release);\n"
        "        this_->connect_exhausted_.store(true, std::memory_order_release);\n"
        "        ESP_LOGI(TAG, \"No more AP to connect (reason=%u)\", static_cast<unsigned>(reason));\n"
        "        if (!was_direct && this_->timer_handle_ != nullptr && !this_->lp_paused_ && this_->connect_exhausted_.load(std::memory_order_relaxed)) {\n"
        "            esp_timer_start_once(this_->timer_handle_, kScanRetryUs);\n"
        "        }\n"
        "    }",
        "WifiEventHandler STA_DISCONNECTED",
    )
    txt = require_replace(
        txt,
        "    xEventGroupSetBits(this_->event_group_, WIFI_EVENT_CONNECTED);\n"
        "    this_->scanning_ = false;",
        "    this_->direct_connect_.store(false, std::memory_order_release);\n"
        "    this_->connect_exhausted_.store(false, std::memory_order_release);\n"
        "    xEventGroupSetBits(this_->event_group_, WIFI_EVENT_CONNECTED);\n"
        "    this_->scanning_ = false;",
        "IpEventHandler clear flags",
    )
    connect_direct_impl = (
        "\nvoid WifiStation::StopBackgroundScanTimer() {\n"
        "    std::lock_guard<std::recursive_mutex> lock(s_lifecycle_mu);\n"
        "    if (timer_handle_ != nullptr) {\n"
        "        esp_timer_stop(timer_handle_);\n"
        "    }\n"
        "    connect_queue_.clear();\n"
        "    scanning_ = false;\n"
        "}\n"
        "\nesp_err_t WifiStation::ConnectDirect(const std::string& ssid, const std::string& password,\n"
        "                                     uint8_t channel, uint8_t authmode, bool compat_fallback) {\n"
        "    if (ssid.empty() || ssid.size() > 32 || password.size() > 64) return ESP_ERR_INVALID_ARG;\n"
        "    std::lock_guard<std::recursive_mutex> lock(s_lifecycle_mu);\n"
        "    connect_exhausted_.store(false, std::memory_order_release);\n"
        "    last_disconnect_reason_.store(0, std::memory_order_release);\n"
        "    fast_reconnect_on_start_ = false;\n"
        "    connect_queue_.clear();\n"
        "    reconnect_count_ = 0;\n"
        "    scanning_ = false;\n"
        "    skip_boot_scan_.store(true, std::memory_order_release);\n"
        "    esp_err_t err = ESP_OK;\n"
        "    if (!IsUserEnabled()) {\n"
        "        err = SetUserEnabled(true);\n"
        "    } else if (station_netif_ == nullptr || lp_paused_) {\n"
        "        err = Start();\n"
        "    }\n"
        "    skip_boot_scan_.store(false, std::memory_order_release);\n"
        "    if (err != ESP_OK) {\n"
        "        direct_connect_.store(false, std::memory_order_release);\n"
        "        return err;\n"
        "    }\n"
        "    if (timer_handle_ != nullptr) esp_timer_stop(timer_handle_);\n"
        "    (void)esp_wifi_scan_stop();\n"
        "    const bool had_active_link = ((xEventGroupGetBits(event_group_) & WIFI_EVENT_CONNECTED) != 0) ||\n"
        "                                 link_attempted_.load(std::memory_order_acquire);\n"
        "    xEventGroupClearBits(event_group_, WIFI_EVENT_CONNECTED | WIFI_EVENT_DISCONNECTED_BIT);\n"
        "    if (had_active_link) {\n"
        "        disconnect_drain_.store(true, std::memory_order_release);\n"
        "        (void)esp_wifi_disconnect();\n"
        "        (void)xEventGroupWaitBits(event_group_, WIFI_EVENT_DISCONNECTED_BIT, pdTRUE, pdFALSE, pdMS_TO_TICKS(450));\n"
        "        disconnect_drain_.store(false, std::memory_order_release);\n"
        "    } else {\n"
        "        (void)esp_wifi_disconnect();\n"
        "    }\n"
        "    ssid_ = ssid;\n"
        "    password_ = password;\n"
        "    direct_connect_.store(true, std::memory_order_release);\n"
        "    link_attempted_.store(true, std::memory_order_release);\n"
        "    wifi_config_t wifi_config = {};\n"
        "    std::memcpy(wifi_config.sta.ssid, ssid.data(), std::min(ssid.size(), sizeof(wifi_config.sta.ssid)));\n"
        "    if (!password.empty()) {\n"
        "        std::memcpy(wifi_config.sta.password, password.data(), std::min(password.size(), sizeof(wifi_config.sta.password)));\n"
        "    }\n"
        "    ApplyApSelection(wifi_config, !password.empty(), channel, authmode, compat_fallback);\n"
        "    err = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);\n"
        "    if (err != ESP_OK) {\n"
        "        direct_connect_.store(false, std::memory_order_release);\n"
        "        link_attempted_.store(false, std::memory_order_release);\n"
        "        return err;\n"
        "    }\n"
        "    if (on_connect_) on_connect_(ssid_);\n"
        "    err = esp_wifi_connect();\n"
        "    if (err != ESP_OK) {\n"
        "        direct_connect_.store(false, std::memory_order_release);\n"
        "        link_attempted_.store(false, std::memory_order_release);\n"
        "    }\n"
        "    return err;\n"
        "}\n"
    )
    if "WifiStation::ConnectDirect(" not in txt:
        txt = txt + connect_direct_impl
    ws_cc.write_text(txt, encoding="utf-8")

    # Allow pure SoftAP startup in WifiRadio::StartAccessPoint without requiring WifiStation::IsUserEnabled()
    wr_cc = stage_dir / "main" / "infra" / "network" / "wifi_radio.cc"
    if wr_cc.exists():
        wtxt = wr_cc.read_text(encoding="utf-8")
        old_ap_chk = (
            "    if (!ssid || !*ssid || std::strlen(ssid) > 32 || sleeping_ || station_setup_ ||\n"
            "        !WifiStation::GetInstance().IsUserEnabled()) {"
        )
        new_ap_chk = "    if (!ssid || !*ssid || std::strlen(ssid) > 32 || sleeping_ || station_setup_) {"
        if old_ap_chk in wtxt:
            wr_cc.write_text(wtxt.replace(old_ap_chk, new_ap_chk, 1), encoding="utf-8")

    # Remove hardcoded factory Wi-Fi credentials & disable plaintext Wi-Fi credential export to removable SD card
    sm_cc = stage_dir / "components" / "esp-wifi-connect" / "ssid_manager.cc"
    if sm_cc.exists():
        stxt = sm_cc.read_text(encoding="utf-8")
        stxt = require_replace(
            stxt,
            "    if (init_err == ESP_ERR_NVS_NOT_FOUND && ssid_list_.empty()) {\n"
            "        ssid_list_.push_back({\"CloudZao-Test\", \"asdfghjkl\"});\n"
            "    }\n",
            "    // Factory test Wi-Fi seed intentionally omitted.\n",
            "SsidManager remove factory test AP",
        )
        stxt = require_replace(
            stxt,
            "void SsidManager::SyncStorage() {\n"
            "    if (!pending_ || !nvs_ready_ || !write_) return;\n"
            "    auto text = Serialize(ssid_list_, true);\n"
            "    if (text.empty()) {\n"
            "        ESP_LOGE(TAG, \"NVS->SD serialize failed\");\n"
            "        return;\n"
            "    }\n"
            "    text += '\\n';\n"
            "    if (!write_(text)) return;\n"
            "    if (!SaveToNvs(false)) {\n"
            "        ESP_LOGE(TAG, \"NVS->SD pending acknowledgement failed; retry retained\");\n"
            "        return;\n"
            "    }\n"
            "    ESP_LOGI(TAG, \"NVS->SD sync succeeded: %u networks\", unsigned(ssid_list_.size()));\n"
            "}",
            "void SsidManager::SyncStorage() {\n"
            "    // Never mirror Wi-Fi passwords as plaintext JSON to the removable microSD card.\n"
            "    if (pending_ && nvs_ready_) {\n"
            "        (void)SaveToNvs(false);\n"
            "    }\n"
            "}",
            "SsidManager disable plaintext SD sync",
        )
        sm_cc.write_text(stxt, encoding="utf-8")


def strip_cpp_try_catch(src: str) -> str:
    """Remove C++ try/catch clauses and throw statements in staged CloudZao files so CONFIG_COMPILER_CXX_EXCEPTIONS=n builds cleanly."""
    if ("try" not in src or "catch" not in src) and "throw" not in src:
        return src
    n = len(src)
    out = []
    i = 0

    def skip_ws_and_comments(pos: int) -> int:
        while pos < n:
            if src[pos].isspace():
                pos += 1
            elif pos + 1 < n and src[pos : pos + 2] == "//":
                nl = src.find("\n", pos + 2)
                pos = n if nl == -1 else nl + 1
            elif pos + 1 < n and src[pos : pos + 2] == "/*":
                endc = src.find("*/", pos + 2)
                pos = n if endc == -1 else endc + 2
            else:
                break
        return pos

    def find_matching(pos: int, open_ch: str, close_ch: str) -> int:
        depth = 0
        j = pos
        while j < n:
            ch = src[j]
            if j + 1 < n and src[j : j + 2] == "//":
                nl = src.find("\n", j + 2)
                j = n if nl == -1 else nl + 1
                continue
            if j + 1 < n and src[j : j + 2] == "/*":
                endc = src.find("*/", j + 2)
                j = n if endc == -1 else endc + 2
                continue
            if ch == '"' or ch == "'":
                q = ch
                j += 1
                while j < n:
                    if src[j] == "\\":
                        j += 2
                    elif src[j] == q:
                        j += 1
                        break
                    else:
                        j += 1
                continue
            if ch == open_ch:
                depth += 1
            elif ch == close_ch:
                depth -= 1
                if depth == 0:
                    return j
            j += 1
        return -1

    def is_ident(ch: str) -> bool:
        return ch.isalnum() or ch == "_"

    while i < n:
        ch = src[i]
        if i + 1 < n and src[i : i + 2] == "//":
            nl = src.find("\n", i + 2)
            endp = n if nl == -1 else nl + 1
            out.append(src[i:endp])
            i = endp
            continue
        if i + 1 < n and src[i : i + 2] == "/*":
            endc = src.find("*/", i + 2)
            endp = n if endc == -1 else endc + 2
            out.append(src[i:endp])
            i = endp
            continue
        if ch == '"' or ch == "'":
            q = ch
            j = i + 1
            while j < n:
                if src[j] == "\\":
                    j += 2
                elif src[j] == q:
                    j += 1
                    break
                else:
                    j += 1
            out.append(src[i:j])
            i = j
            continue
        if src.startswith("try", i) and (i == 0 or not is_ident(src[i - 1])) and (i + 3 >= n or not is_ident(src[i + 3])):
            after_try = skip_ws_and_comments(i + 3)
            if after_try < n and src[after_try] == "{":
                close_brace = find_matching(after_try, "{", "}")
                if close_brace != -1:
                    inner = strip_cpp_try_catch(src[after_try : close_brace + 1])
                    cur = skip_ws_and_comments(close_brace + 1)
                    matched_catch = False
                    while cur < n and src.startswith("catch", cur) and (cur + 5 >= n or not is_ident(src[cur + 5])):
                        p_open = skip_ws_and_comments(cur + 5)
                        if p_open >= n or src[p_open] != "(":
                            break
                        p_close = find_matching(p_open, "(", ")")
                        if p_close == -1:
                            break
                        c_open = skip_ws_and_comments(p_close + 1)
                        if c_open >= n or src[c_open] != "{":
                            break
                        c_close = find_matching(c_open, "{", "}")
                        if c_close == -1:
                            break
                        matched_catch = True
                        cur = skip_ws_and_comments(c_close + 1)
                    if matched_catch:
                        out.append(inner)
                        i = cur
                        continue
        if src.startswith("throw", i) and (i == 0 or not is_ident(src[i - 1])) and (i + 5 >= n or not is_ident(src[i + 5])):
            j = i + 5
            paren_d = 0
            brace_d = 0
            brack_d = 0
            while j < n:
                ch2 = src[j]
                if j + 1 < n and src[j : j + 2] == "//":
                    nl = src.find("\n", j + 2)
                    j = n if nl == -1 else nl + 1
                    continue
                if j + 1 < n and src[j : j + 2] == "/*":
                    endc = src.find("*/", j + 2)
                    j = n if endc == -1 else endc + 2
                    continue
                if ch2 == '"' or ch2 == "'":
                    q = ch2
                    j += 1
                    while j < n:
                        if src[j] == "\\":
                            j += 2
                        elif src[j] == q:
                            j += 1
                            break
                        else:
                            j += 1
                    continue
                if ch2 == "(":
                    paren_d += 1
                elif ch2 == ")":
                    paren_d = max(0, paren_d - 1)
                elif ch2 == "{":
                    brace_d += 1
                elif ch2 == "}":
                    brace_d = max(0, brace_d - 1)
                elif ch2 == "[":
                    brack_d += 1
                elif ch2 == "]":
                    brack_d = max(0, brack_d - 1)
                elif ch2 == ";" and paren_d == 0 and brace_d == 0 and brack_d == 0:
                    break
                j += 1
            if j < n and src[j] == ";":
                out.append("__builtin_abort()")
                i = j
                continue
        out.append(ch)
        i += 1
    return "".join(out)


def patch_board_defaults(stage_dir: Path, sdkconfig_avocado: Path) -> None:
    board_def = stage_dir / "main" / "boards" / "metalio-e-ink4-plus" / "sdkconfig.defaults"
    if not board_def.exists() or not sdkconfig_avocado.exists():
        return
    base = board_def.read_text(encoding="utf-8")
    extra = sdkconfig_avocado.read_text(encoding="utf-8")
    if "# Avocado OS — Trimmed ESP-IDF" not in base:
        board_def.write_text(base.rstrip() + "\n\n" + extra.lstrip(), encoding="utf-8")


def main() -> int:
    if not UP_CLOUDZAO.exists():
        print("ERROR: upstream/cloudzao missing. Run Stage 0 setup first.", file=sys.stderr)
        return 1

    # Preserve build-fw/stage/build and managed_components if present for fast incremental rebuilds!
    preserve = ["build", "managed_components", "dependencies.lock", ".stage_hashes.json"]
    tmp_keep = ROOT / "build-fw" / ".keep_tmp"
    if tmp_keep.exists():
        shutil.rmtree(tmp_keep)
    if STAGE_DIR.exists():
        tmp_keep.mkdir(parents=True, exist_ok=True)
        for name in preserve:
            p = STAGE_DIR / name
            if p.exists():
                shutil.move(str(p), str(tmp_keep / name))
        shutil.rmtree(STAGE_DIR)
    STAGE_DIR.mkdir(parents=True)

    version = (ROOT / "VERSION").read_text(encoding="utf-8").strip() if (ROOT / "VERSION").exists() else "0.7.0"

    print("1/6 Staging pinned CloudZao v2.0.93 Metalio E-Ink 4 Plus HAL...")
    copy_tree(UP_CLOUDZAO, STAGE_DIR)
    # Override upstream CloudZao PROJECT_VER ("2.0.93") with Avocado OS VERSION so esp_app_get_description()->version matches
    top_cmake = STAGE_DIR / "CMakeLists.txt"
    if top_cmake.exists():
        cmake_txt = top_cmake.read_text(encoding="utf-8")
        if 'set(PROJECT_VER "2.0.93")' in cmake_txt:
            top_cmake.write_text(
                cmake_txt.replace('set(PROJECT_VER "2.0.93")', f'set(PROJECT_VER "{version}")', 1),
                encoding="utf-8",
            )

    print("2/6 Applying Monoleaf 470-global reading-first base...")
    copy_tree(UP_MONOLEAF, STAGE_DIR)

    print("3/6 Staging HarfBuzz 10.2.0 shaper component (Bangla & Arabic)...")
    if (UP_HARFBUZZ / "src").exists():
        hb_dst = STAGE_DIR / "components" / "harfbuzz" / "src"
        copy_tree(UP_HARFBUZZ / "src", hb_dst)
        # Prune unused HarfBuzz CJK/SE-Asian/Hebrew shapers (strictly keep arabic, default, dumber, indic for EN/BN/AR)
        hb_cc = hb_dst / "harfbuzz.cc"
        if hb_cc.exists():
            hb_txt = hb_cc.read_text(encoding="utf-8")
            for inc in (
                '#include "hb-ot-shaper-hangul.cc"\n',
                '#include "hb-ot-shaper-hebrew.cc"\n',
                '#include "hb-ot-shaper-khmer.cc"\n',
                '#include "hb-ot-shaper-myanmar.cc"\n',
                '#include "hb-ot-shaper-thai.cc"\n',
                '#include "hb-ot-shaper-use.cc"\n',
            ):
                hb_txt = hb_txt.replace(inc, "")
            hb_cc.write_text(hb_txt, encoding="utf-8")
        hb_sh = hb_dst / "hb-ot-shaper.hh"
        if hb_sh.exists():
            sh_txt = hb_sh.read_text(encoding="utf-8")
            for item in (
                "  HB_OT_SHAPER_IMPLEMENT (hangul) \\\n",
                "  HB_OT_SHAPER_IMPLEMENT (hebrew) \\\n",
                "  HB_OT_SHAPER_IMPLEMENT (khmer) \\\n",
                "  HB_OT_SHAPER_IMPLEMENT (myanmar) \\\n",
                "  HB_OT_SHAPER_IMPLEMENT (myanmar_zawgyi) \\\n",
                "  HB_OT_SHAPER_IMPLEMENT (thai) \\\n",
                "  HB_OT_SHAPER_IMPLEMENT (use) \\\n",
            ):
                sh_txt = sh_txt.replace(item, "")
            for sh_ref in (
                "&_hb_ot_shaper_thai",
                "&_hb_ot_shaper_hangul",
                "&_hb_ot_shaper_hebrew",
                "&_hb_ot_shaper_use",
                "&_hb_ot_shaper_khmer",
                "&_hb_ot_shaper_myanmar_zawgyi",
                "&_hb_ot_shaper_myanmar",
            ):
                sh_txt = sh_txt.replace(sh_ref, "&_hb_ot_shaper_default")
            hb_sh.write_text(sh_txt, encoding="utf-8")

    # Strip cellular AT-modem sources from esp-ml307 (keep EspNetwork / Http / Udp / WebSocket for WifiBoard)
    ml_cmake = STAGE_DIR / "components" / "esp-ml307" / "CMakeLists.txt"
    if ml_cmake.exists():
        ml_txt = ml_cmake.read_text(encoding="utf-8")
        for cell_src in (
            '        "src/at_uart.cc"\n',
            '        "src/at_modem.cc"\n',
            '        "src/ec801e/ec801e_at_modem.cc"\n',
            '        "src/ec801e/ec801e_tcp.cc"\n',
            '        "src/ec801e/ec801e_ssl.cc"\n',
            '        "src/ec801e/ec801e_udp.cc"\n',
            '        "src/ml307/ml307_at_modem.cc"\n',
            '        "src/ml307/ml307_tcp.cc"\n',
            '        "src/ml307/ml307_ssl.cc"\n',
            '        "src/ml307/ml307_udp.cc"\n',
            '        "src/ml307/ml307_http.cc"\n',
        ):
            ml_txt = ml_txt.replace(cell_src, "")
        ml_cmake.write_text(ml_txt, encoding="utf-8")

    # Strip dead CloudZao AP fileman web/logo/shutdown/calibration blobs & shrink resources.bin partition
    min_res = STAGE_DIR / "main" / "assets" / "device_min"
    min_res.mkdir(parents=True, exist_ok=True)
    # Minimal 16-byte valid-header dummy .a2i1 so spiffs_create_partition_assets produces tiny clean resources.bin
    (min_res / "min.a2i1").write_bytes(b"A2I1\x01\x00\x01\x00\x01\x00\x00\x00\x00\x00\x00\x00")
    main_cmake_p = STAGE_DIR / "main" / "CMakeLists.txt"
    if main_cmake_p.exists():
        mc_txt = main_cmake_p.read_text(encoding="utf-8")
        mc_txt = mc_txt.replace(
            'set(BOARD_ASSET_DIR "${PROJECT_DIR}/main/assets/device")',
            'set(BOARD_ASSET_DIR "${PROJECT_DIR}/main/assets/device_min")',
            1,
        )
        main_cmake_p.write_text(mc_txt, encoding="utf-8")
    assets_cmake = STAGE_DIR / "main" / "assets" / "assets.cmake"
    if assets_cmake.exists():
        # Preserve home_icon_pixels/quick_control_icons/reading_icons ONLY if screen_common/reading_assets still compile;
        # always strip AP_FILEMAN_*, margin_calibration.png, bg_shutdown_*.a2i1.z, and cloudzao-logo.png (~52 KB flash!).
        ac_minimal = """# Avocado OS trimmed assets.cmake: tiny resource partition (drops CloudZao ap_fileman, shutdown artwork, calibration PNG)
set(_resource_include_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")

spiffs_create_partition_assets(
    resources
    "${BOARD_ASSET_DIR}"
    IMPORT_INC_PATH "${_resource_include_dir}"
    FLASH_IN_PROJECT
    MMAP_FILE_SUPPORT_FORMAT ".a2i1"
    DEPENDS "${BOARD_ASSET_DIR}"
)
add_dependencies(${COMPONENT_LIB} assets_resources_bin)

set(LANG_LITERALS_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/lang_literals.h")
add_custom_command(OUTPUT "${LANG_LITERALS_HEADER}"
    COMMAND "${PYTHON}" "${PROJECT_DIR}/tools/assets/gen_lang.py"
        --source "${CMAKE_CURRENT_SOURCE_DIR}/assets/lang_home.cc"
        --output "${LANG_LITERALS_HEADER}"
    DEPENDS "${PROJECT_DIR}/tools/assets/gen_lang.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/lang_home.cc"
    VERBATIM)
add_custom_target(language_literals DEPENDS "${LANG_LITERALS_HEADER}")
add_dependencies(${COMPONENT_LIB} language_literals)
"""
        assets_cmake.write_text(ac_minimal, encoding="utf-8")
    # Also prune unused UI widget files that pulled home_icon_source / quick_control_icons / reading_icons
    ui_cm = STAGE_DIR / "main" / "CMakeLists.txt"
    if ui_cm.exists():
        utxt = ui_cm.read_text(encoding="utf-8")
        utxt = utxt.replace(
            'file(GLOB UI_COMMON_SRCS ${APP_SOURCE_GLOB_FLAGS}\n'
            '    "${CMAKE_CURRENT_SOURCE_DIR}/ui/common/widgets/*.cc"\n',
            'file(GLOB UI_COMMON_SRCS ${APP_SOURCE_GLOB_FLAGS}\n'
            '    "${CMAKE_CURRENT_SOURCE_DIR}/ui/common/widgets/screen_common.cc"\n'
            '    "${CMAKE_CURRENT_SOURCE_DIR}/ui/common/widgets/screen_frontlight.cc"\n'
            '    "${CMAKE_CURRENT_SOURCE_DIR}/ui/common/widgets/screen_scrollbar.cc"\n'
            '    "${CMAKE_CURRENT_SOURCE_DIR}/ui/common/widgets/storage_error_text.cc"\n',
            1,
        )
        ui_cm.write_text(utxt, encoding="utf-8")

    print("4/6 Copying portable avocado/ modules & compressed icon + web assets...")
    copy_tree(AVOCADO_SRC, STAGE_DIR / "main" / "avocado")
    icon_dst = STAGE_DIR / "main" / "assets" / "icons"
    icon_dst.mkdir(parents=True, exist_ok=True)
    (icon_dst / "avocado_icons.ttf.gz").write_bytes(
        gzip.compress((ROOT / "assets" / "icons" / "avocado_icons.ttf").read_bytes(), compresslevel=9)
    )
    # Gzip WebDrop HTML/CSS/JS asset for ESP32-S31 flash savings (~24 KB -> ~6 KB)
    web_dst = STAGE_DIR / "main" / "assets" / "web"
    web_dst.mkdir(parents=True, exist_ok=True)
    wd_assets = (AVOCADO_SRC / "engine" / "transfer" / "web_drop_assets.h").read_text(encoding="utf-8")
    wd_tag = 'kDropHtml = R"HTML('
    wd_i = wd_assets.find(wd_tag)
    if wd_i != -1:
        wd_s = wd_i + len(wd_tag)
        wd_e = wd_assets.find(')HTML";', wd_s)
        if wd_e != -1:
            (web_dst / "web_drop.html.gz").write_bytes(
                gzip.compress(wd_assets[wd_s:wd_e].encode("utf-8"), compresslevel=9)
            )
    # Drop unused FreeType SVG + PostScript/CFF modules (keeps TTF/OTF-SFNT/autofit/smooth/raster1; saves ~48 KB ft_adobe_glyph_list)
    ft_mods = STAGE_DIR / "main" / "ui" / "common" / "drawing" / "font" / "freetype_modules.h"
    if ft_mods.exists():
        ft_txt = ft_mods.read_text(encoding="utf-8")
        for line in (
            "FT_USE_MODULE(FT_Renderer_Class, ft_svg_renderer_class)\n",
            "FT_USE_MODULE(FT_Driver_ClassRec, cff_driver_class)\n",
            "FT_USE_MODULE(FT_Module_Class, psaux_module_class)\n",
            "FT_USE_MODULE(FT_Module_Class, psnames_module_class)\n",
            "FT_USE_MODULE(FT_Module_Class, pshinter_module_class)\n",
        ):
            ft_txt = ft_txt.replace(line, "")
        ft_mods.write_text(ft_txt, encoding="utf-8")
    # Skip embedded FT6336U V04 touch updater blob (~46 KB) unless AVOCADO_TOUCH_FW_UPGRADE=1
    if os.environ.get("AVOCADO_TOUCH_FW_UPGRADE") != "1":
        board_cfg = STAGE_DIR / "main" / "boards" / "metalio-e-ink4-plus" / "config.h"
        if board_cfg.exists():
            bc_txt = board_cfg.read_text(encoding="utf-8")
            bc_old = "#define BOARD_TOUCH_UPGRADE_ON_BOOT 1"
            if bc_old in bc_txt:
                board_cfg.write_text(bc_txt.replace(bc_old, "#define BOARD_TOUCH_UPGRADE_ON_BOOT 0", 1), encoding="utf-8")
    # Allow -fno-exceptions on EspHal sources that include simple_uart.hpp (preserves catch blocks under -fexceptions)
    su_hpp = STAGE_DIR / "main" / "boards" / "common" / "audio" / "bluetooth" / "simple_uart.hpp"
    if su_hpp.exists():
        su_txt = su_hpp.read_text(encoding="utf-8")
        old_try = "            if (length > 0) {\n                try {"
        new_try = "            if (length > 0) {\n#ifdef __cpp_exceptions\n                try {\n#else\n                {\n#endif"
        old_catch = (
            "                } catch (const std::bad_alloc&) {\n"
            "                    ++allocation_failures;\n"
            "                    if (allocation_failures == 1 || allocation_failures % 64 == 0) {\n"
            "                        ESP_LOGE(\"SimpleUart\", \"operation=receive result=no_memory bytes=%d discarded=%lu\", length,\n"
            "                                 static_cast<unsigned long>(allocation_failures));\n"
            "                    }\n"
            "                } catch (...) {\n"
            "                    ++callback_failures;\n"
            "                    if (callback_failures == 1 || callback_failures % 64 == 0) {\n"
            "                        ESP_LOGE(\"SimpleUart\", \"operation=receive result=callback_exception bytes=%d discarded=%lu\",\n"
            "                                 length, static_cast<unsigned long>(callback_failures));\n"
            "                    }\n"
            "                }"
        )
        new_catch = "#ifdef __cpp_exceptions\n" + old_catch + "\n#else\n                }\n#endif"
        if old_try in su_txt and old_catch in su_txt:
            su_hpp.write_text(su_txt.replace(old_try, new_try, 1).replace(old_catch, new_catch, 1), encoding="utf-8")
    (STAGE_DIR / "version.txt").write_text(version + "\n", encoding="utf-8")

    print("5/6 Applying firmware/overlay/ (EspHal + app_main + HarfBuzz CMake) & sdkconfig.avocado...")
    copy_tree(FW_OVERLAY, STAGE_DIR)
    sdk_av = ROOT / "firmware" / "sdkconfig.avocado"
    shutil.copy2(sdk_av, STAGE_DIR / "sdkconfig.defaults.avocado")

    print("6/6 Wiring Avocado OS into staged CMakeLists.txt & board defaults...")
    patch_main_cmake(STAGE_DIR)
    patch_board_defaults(STAGE_DIR, sdk_av)
    patch_idf61_compat(STAGE_DIR)
    # Strip CloudZao try/catch blocks in staged non-Avocado files so CONFIG_COMPILER_CXX_EXCEPTIONS=n compiles cleanly.
    main_dir = STAGE_DIR / "main"
    for scan_root in (main_dir, STAGE_DIR / "components"):
        if not scan_root.exists():
            continue
        for p in scan_root.rglob("*"):
            if not p.is_file() or p.suffix not in (".cc", ".cpp", ".h", ".hpp"):
                continue
            rel_parts = p.relative_to(scan_root).parts
            if "avocado" in rel_parts or "harfbuzz" in rel_parts:
                continue
            orig = p.read_text(encoding="utf-8", errors="ignore")
            patched = strip_cpp_try_catch(orig)
            if patched != orig:
                p.write_text(patched, encoding="utf-8")

    # Fix FT6336U touch_input.c race: wake lv_epdiy_tick AFTER publish_ui() pushes the edge into s_events
    ti_c = STAGE_DIR / "main" / "boards" / "common" / "input" / "touch" / "ft6336u" / "touch_input.c"
    if ti_c.exists():
        ti_txt = ti_c.read_text(encoding="utf-8")
        ti_old = "    portEXIT_CRITICAL(&s_mux);\n    if (overflow && s_sample_cb != NULL) {"
        ti_new = (
            "    const bool wake_ui = (s_event_count > 0 || overflow);\n"
            "    portEXIT_CRITICAL(&s_mux);\n"
            "    if (wake_ui) {\n"
            "        extern void LvAdapterEpdiy_WakeTickC(void);\n"
            "        LvAdapterEpdiy_WakeTickC();\n"
            "    }\n"
            "    if (overflow && s_sample_cb != NULL) {"
        )
        if ti_old in ti_txt:
            ti_c.write_text(ti_txt.replace(ti_old, ti_new, 1), encoding="utf-8")

    # Sync mtimes for any staged file whose bytes changed vs the preserved build (prevents stale .obj when reverting patches).
    new_hashes = {}
    for p in STAGE_DIR.rglob("*"):
        if p.is_file():
            rel = p.relative_to(STAGE_DIR).as_posix()
            new_hashes[rel] = hashlib.sha256(p.read_bytes()).hexdigest()

    if tmp_keep.exists():
        prev_file = tmp_keep / ".stage_hashes.json"
        if prev_file.exists():
            prev_hashes = json.loads(prev_file.read_text(encoding="utf-8"))
            for rel, digest in new_hashes.items():
                if prev_hashes.get(rel) != digest:
                    os.utime(STAGE_DIR / rel, None)
        else:
            # First run after hash tracking: drop cached main objects so no pre-hash header mismatch survives.
            for main_objs in (tmp_keep / "build").glob("*/esp-idf/main"):
                if main_objs.exists():
                    shutil.rmtree(main_objs)
        for name in preserve:
            p = tmp_keep / name
            if p.exists() and name != ".stage_hashes.json":
                shutil.move(str(p), str(STAGE_DIR / name))
        shutil.rmtree(tmp_keep)

    # Disable FreeType TrueType bytecode interpreter VM (~25 KB flash saved; crisp light auto-hinter used for EN/BN/AR).
    # Must run AFTER managed_components move-back so cached incremental builds also pick up the change via os.utime().
    ft_opt = STAGE_DIR / "managed_components" / "espressif__freetype" / "freetype" / "include" / "freetype" / "config" / "ftoption.h"
    if ft_opt.exists():
        orig_fto = ft_opt.read_text(encoding="utf-8")
        patched_fto = orig_fto.replace(
            "#define TT_CONFIG_OPTION_BYTECODE_INTERPRETER",
            "/* #undef TT_CONFIG_OPTION_BYTECODE_INTERPRETER */",
            1,
        )
        if patched_fto != orig_fto:
            ft_opt.write_text(patched_fto, encoding="utf-8")
            os.utime(ft_opt, None)

    if (STAGE_DIR / "build").exists() or not os.environ.get("AVOCADO_STAGE_DIR"):
        (STAGE_DIR / ".stage_hashes.json").write_text(json.dumps(new_hashes), encoding="utf-8")

    print(f"Done! Staged ESP-IDF v6.1 Avocado OS v{version} tree at: {STAGE_DIR}")
    print("Next: ./firmware/tools/build_firmware.sh")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
