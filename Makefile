# avocado. — Minimal E-Ink OS Build (Linux SDL2 Simulator + Modular Unit Tests)
CC  := gcc
CXX := g++

BUILD_DIR := build-sim
LVGL_DIR  := upstream/lvgl

PKG_CFLAGS := $(shell pkg-config --cflags sdl2 freetype2 harfbuzz zlib libcurl libjpeg libpng)
PKG_LIBS   := $(shell pkg-config --libs sdl2 freetype2 harfbuzz zlib libcurl libjpeg libpng)

COMMON_INC := -I. -Isimulator -I$(LVGL_DIR) -I$(LVGL_DIR)/src -Iupstream/cloudzao/components/minimp3 -DLV_CONF_INCLUDE_SIMPLE
CFLAGS     := -O2 -MMD -MP -Wall -Wextra -Wno-unused-parameter $(COMMON_INC) $(PKG_CFLAGS)
CXXFLAGS   := -O2 -MMD -MP -std=c++17 -Wall -Wextra -Wno-unused-parameter $(COMMON_INC) $(PKG_CFLAGS)

# Compile only the LVGL 9.5 sources Avocado actually uses (cuts ~100+ unused GPU/codec files)
LVGL_SRCS := $(shell find $(LVGL_DIR)/src -name '*.c' \
	! -path '*/demos/*' ! -path '*/examples/*' ! -path '*/tests/*' ! -path '*/debugging/*' \
	! -path '*/draw/nxp/*' ! -path '*/draw/vg_lite/*' ! -path '*/draw/dma2d/*' \
	! -path '*/draw/renesas/*' ! -path '*/draw/espressif/*' ! -path '*/draw/sdl/*' \
	! -path '*/draw/opengles/*' ! -path '*/draw/nema_gfx/*' ! -path '*/draw/eve/*' \
	! -path '*/draw/nanovg/*' ! -path '*/drivers/*' \
	! -path '*/libs/gltf/*' ! -path '*/libs/vg_lite_driver/*' ! -path '*/libs/nanovg/*' \
	! -path '*/libs/rlottie/*' ! -path '*/libs/ffmpeg/*' ! -path '*/libs/gstreamer/*' \
	! -path '*/libs/FT800-FT813/*' ! -path '*/libs/barcode/*' ! -path '*/libs/svg/*' \
	! -path '*/libs/gif/*' ! -path '*/libs/libwebp/*' ! -path '*/libs/lodepng/*' \
	! -path '*/libs/lz4/*' ! -path '*/libs/frogfs/*' ! -path '*/libs/thorvg/*')
LVGL_OBJS := $(patsubst %.c,$(BUILD_DIR)/%.o,$(LVGL_SRCS))

CORE_SRCS := \
	avocado/hal/avocado_hal.cc \
	avocado/core/avocado_util.cc \
	avocado/core/avocado_paths.cc \
	avocado/core/avocado_config.cc \
	avocado/core/avocado_diag.cc \
	avocado/core/reading_stats.cc \
	avocado/core/key_bindings.cc

EPUB_SRCS := \
	avocado/engine/epub/zip_reader.cc \
	avocado/engine/epub/epub_xml.cc \
	avocado/engine/epub/epub_xhtml.cc \
	avocado/engine/epub/epub_book.cc \
	avocado/engine/epub/book_cache.cc \
	avocado/engine/epub/book_progress.cc \
	avocado/engine/epub/cover_cache.cc \
	avocado/engine/epub/library_model.cc \
	avocado/engine/epub/reader_settings.cc \
	avocado/engine/epub/page_renderer_text.cc \
	avocado/engine/epub/page_renderer.cc \
	avocado/engine/epub/page_renderer_blit.cc

ENGINE_OTHER_SRCS := \
	avocado/engine/stardict/stardict.cc \
	avocado/engine/audio/audiobook_player.cc \
	avocado/engine/audio/voice_recorder.cc \
	avocado/engine/kosync/kosync.cc \
	avocado/engine/plugins/plugin_manager.cc \
	avocado/engine/transfer/web_drop_validation.cc \
	avocado/engine/transfer/web_drop_server.cc \
	avocado/engine/transfer/gdrive_client.cc

UI_SRCS := \
	avocado/ui/shaping_label.cc \
	avocado/ui/theme/avocado_logo_img.cc \
	avocado/ui/avocado_ui_helpers.cc \
	avocado/ui/avocado_keyboard.cc \
	avocado/ui/app/app_core.cc \
	avocado/ui/app/app_system.cc \
	avocado/ui/app/app_fonts_chrome.cc \
	avocado/ui/app/app_navigation.cc \
	avocado/ui/home/home_screen.cc \
	avocado/ui/home/sleep_screen.cc \
	avocado/ui/quickbar/quickbar_overlay.cc \
	avocado/ui/library/library_sheet.cc \
	avocado/ui/library/library_screen.cc \
	avocado/ui/reader/reader_engine.cc \
	avocado/ui/reader/reader_screen.cc \
	avocado/ui/reader/reader_selection_sync.cc \
	avocado/ui/reader/reader_display_sheet.cc \
	avocado/ui/reader/reader_modals.cc \
	avocado/ui/reader/reader_modal_hub.cc \
	avocado/ui/reader/reader_modal_sheets.cc \
	avocado/ui/audiobook/audiobooks_model.cc \
	avocado/ui/audiobook/audiobooks_screen.cc \
	avocado/ui/audiobook/audiobook_player_screen.cc \
	avocado/ui/transfer/companion_api.cc \
	avocado/ui/transfer/transfer_async.cc \
	avocado/ui/transfer/gdrive_ui.cc \
	avocado/ui/transfer/gdrive_browser_screen.cc \
	avocado/ui/transfer/transfer_screen.cc \
	avocado/ui/apps/apps_menu_screen.cc \
	avocado/ui/apps/highlights_sync_screen.cc \
	avocado/ui/apps/recorder_screen.cc \
	avocado/ui/apps/stats_screen.cc \
	avocado/ui/apps/book_detail_screen.cc \
	avocado/ui/apps/flashcards_calc_screen.cc \
	avocado/ui/apps/plugin_lvgl_host.cc \
	avocado/ui/display/display_settings_screen.cc \
	avocado/ui/display/lockscreen_wallpaper_screen.cc \
	avocado/ui/display/fonts_settings_screen.cc \
	avocado/ui/settings/settings_home_screen.cc \
	avocado/ui/settings/settings_network.cc \
	avocado/ui/settings/settings_keys_owner.cc \
	avocado/ui/settings/settings_system.cc

AVOCADO_SRCS := $(CORE_SRCS) $(EPUB_SRCS) $(ENGINE_OTHER_SRCS) $(UI_SRCS) simulator/main_sim.cc simulator/sim_plugins.cc
AVOCADO_OBJS := $(patsubst %.cc,$(BUILD_DIR)/%.o,$(AVOCADO_SRCS))

SIM_BIN := $(BUILD_DIR)/avocado-sim

TEST_BINS := \
	$(BUILD_DIR)/tests/test_path_resolver \
	$(BUILD_DIR)/tests/test_util_security \
	$(BUILD_DIR)/tests/test_config_keys \
	$(BUILD_DIR)/tests/test_stats_diag \
	$(BUILD_DIR)/tests/test_epub_book \
	$(BUILD_DIR)/tests/test_page_renderer \
	$(BUILD_DIR)/tests/test_library_covers \
	$(BUILD_DIR)/tests/test_highlights_vocab \
	$(BUILD_DIR)/tests/test_stardict_audio \
	$(BUILD_DIR)/tests/test_kosync_gdrive \
	$(BUILD_DIR)/tests/test_web_drop \
	$(BUILD_DIR)/tests/test_keyboard \
	$(BUILD_DIR)/tests/test_app_refresh \
	$(BUILD_DIR)/tests/test_plugins

.PHONY: all sim run test test-core test-epub test-audio test-net test-ui test-asan firmware flasher clean

all: sim

firmware:
	./firmware/tools/build_firmware.sh

flasher:
	./web-flasher/serve.sh

sim: $(SIM_BIN)

$(SIM_BIN): $(LVGL_OBJS) $(AVOCADO_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) -o $@ $^ $(PKG_LIBS) -lm -lpthread -ldl

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

run: sim
	./$(SIM_BIN)

# Core unit tests
$(BUILD_DIR)/tests/test_path_resolver: avocado/core/avocado_util.cc avocado/core/avocado_paths.cc tests/core/test_path_resolver.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(BUILD_DIR)/tests/test_util_security: avocado/core/avocado_util.h avocado/core/avocado_util.cc tests/core/test_util_security.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ avocado/core/avocado_util.cc tests/core/test_util_security.cc

$(BUILD_DIR)/tests/test_config_keys: avocado/core/avocado_util.cc avocado/core/avocado_paths.cc avocado/core/avocado_config.cc avocado/core/key_bindings.cc avocado/engine/epub/reader_settings.cc tests/core/test_config_keys.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(BUILD_DIR)/tests/test_stats_diag: avocado/core/avocado_util.cc avocado/core/avocado_paths.cc avocado/core/reading_stats.cc avocado/core/avocado_diag.cc tests/core/test_stats_diag.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^

# EPUB & Reader unit tests
EPUB_TEST_LIB := avocado/core/avocado_util.cc avocado/core/avocado_paths.cc $(EPUB_SRCS)
$(BUILD_DIR)/tests/test_epub_book: $(EPUB_TEST_LIB) tests/epub/test_epub_book.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(PKG_LIBS)

$(BUILD_DIR)/tests/test_page_renderer: $(EPUB_TEST_LIB) tests/epub/test_page_renderer.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(PKG_LIBS)

$(BUILD_DIR)/tests/test_library_covers: $(EPUB_TEST_LIB) tests/epub/test_library_covers.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(PKG_LIBS)

$(BUILD_DIR)/tests/test_highlights_vocab: avocado/core/avocado_util.cc avocado/core/avocado_paths.cc avocado/engine/epub/book_progress.cc avocado/engine/epub/reader_settings.cc tests/epub/test_highlights_vocab.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^

# Audio & Dictionary unit tests
$(BUILD_DIR)/tests/test_stardict_audio: avocado/core/avocado_util.cc avocado/core/avocado_paths.cc avocado/engine/stardict/stardict.cc avocado/engine/audio/audiobook_player.cc avocado/engine/audio/voice_recorder.cc tests/audio/test_stardict_audio.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ -lz -lm

# Network & Transfer unit tests
$(BUILD_DIR)/tests/test_kosync_gdrive: avocado/core/avocado_util.cc avocado/core/avocado_paths.cc avocado/engine/kosync/kosync.cc avocado/engine/transfer/gdrive_client.cc tests/net/test_kosync_gdrive.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(BUILD_DIR)/tests/test_web_drop: avocado/core/avocado_util.cc avocado/core/avocado_paths.cc avocado/engine/transfer/gdrive_client.cc avocado/engine/transfer/web_drop_validation.cc avocado/engine/transfer/web_drop_server.cc tests/net/test_web_drop.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ -lcurl -lpthread

# UI unit tests
$(BUILD_DIR)/tests/test_keyboard: tests/ui/test_keyboard.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^

APP_LIB_OBJS := $(filter-out $(BUILD_DIR)/simulator/main_sim.o $(BUILD_DIR)/simulator/sim_plugins.o,$(AVOCADO_OBJS))
$(BUILD_DIR)/tests/test_app_refresh: $(LVGL_OBJS) $(APP_LIB_OBJS) tests/ui/test_app_refresh.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(PKG_LIBS) -lm -lpthread

$(BUILD_DIR)/tests/test_plugins: tests/ui/test_plugins.cc plugins/calculator/calculator.c plugins/tasks/tasks.c plugins/prayer/prayer.c plugins/prayer/prayer_calc.h plugins/prayer/bd_zilas.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ tests/ui/test_plugins.cc

test-core: $(BUILD_DIR)/tests/test_path_resolver $(BUILD_DIR)/tests/test_util_security $(BUILD_DIR)/tests/test_config_keys $(BUILD_DIR)/tests/test_stats_diag
	@for t in $^; do ./$$t || exit 1; done

test-epub: $(BUILD_DIR)/tests/test_epub_book $(BUILD_DIR)/tests/test_page_renderer $(BUILD_DIR)/tests/test_library_covers $(BUILD_DIR)/tests/test_highlights_vocab
	@for t in $^; do ./$$t || exit 1; done

test-audio: $(BUILD_DIR)/tests/test_stardict_audio
	./$<

test-net: $(BUILD_DIR)/tests/test_kosync_gdrive $(BUILD_DIR)/tests/test_web_drop
	@for t in $^; do ./$$t || exit 1; done

test-ui: $(BUILD_DIR)/tests/test_keyboard $(BUILD_DIR)/tests/test_app_refresh $(BUILD_DIR)/tests/test_plugins
	@for t in $^; do ./$$t || exit 1; done

test: $(TEST_BINS) $(SIM_BIN)
	@for t in $(TEST_BINS); do ./$$t || exit 1; done
	./$(SIM_BIN) --headless-test --shot $(BUILD_DIR)/home_preview.bmp
	python3 tests/firmware/test_apply_overlay.py

ASAN_FLAGS := -O1 -g -MMD -MP -fsanitize=address,undefined -fno-omit-frame-pointer -std=c++17 -Wall -Wextra -Wno-unused-parameter $(COMMON_INC) $(PKG_CFLAGS)
ASAN_APP_SRCS := $(CORE_SRCS) $(EPUB_SRCS) $(ENGINE_OTHER_SRCS) $(UI_SRCS)
ASAN_APP_OBJS := $(patsubst %.cc,$(BUILD_DIR)/asan/obj/%.o,$(ASAN_APP_SRCS))
$(BUILD_DIR)/asan/obj/%.o: %.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -c $< -o $@

ASAN_BINS := \
	$(BUILD_DIR)/asan/test_path_resolver \
	$(BUILD_DIR)/asan/test_util_security \
	$(BUILD_DIR)/asan/test_config_keys \
	$(BUILD_DIR)/asan/test_stats_diag \
	$(BUILD_DIR)/asan/test_epub_book \
	$(BUILD_DIR)/asan/test_page_renderer \
	$(BUILD_DIR)/asan/test_library_covers \
	$(BUILD_DIR)/asan/test_highlights_vocab \
	$(BUILD_DIR)/asan/test_stardict_audio \
	$(BUILD_DIR)/asan/test_kosync_gdrive \
	$(BUILD_DIR)/asan/test_web_drop \
	$(BUILD_DIR)/asan/test_keyboard \
	$(BUILD_DIR)/asan/test_app_refresh \
	$(BUILD_DIR)/asan/test_plugins

$(BUILD_DIR)/asan/test_path_resolver: $(BUILD_DIR)/asan/obj/avocado/core/avocado_util.o $(BUILD_DIR)/asan/obj/avocado/core/avocado_paths.o tests/core/test_path_resolver.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^
$(BUILD_DIR)/asan/test_util_security: $(BUILD_DIR)/asan/obj/avocado/core/avocado_util.o tests/core/test_util_security.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^
$(BUILD_DIR)/asan/test_config_keys: $(addprefix $(BUILD_DIR)/asan/obj/,avocado/core/avocado_util.o avocado/core/avocado_paths.o avocado/core/avocado_config.o avocado/core/key_bindings.o avocado/engine/epub/reader_settings.o) tests/core/test_config_keys.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^
$(BUILD_DIR)/asan/test_stats_diag: $(addprefix $(BUILD_DIR)/asan/obj/,avocado/core/avocado_util.o avocado/core/avocado_paths.o avocado/core/reading_stats.o avocado/core/avocado_diag.o) tests/core/test_stats_diag.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^
ASAN_EPUB_OBJS := $(BUILD_DIR)/asan/obj/avocado/core/avocado_util.o $(BUILD_DIR)/asan/obj/avocado/core/avocado_paths.o $(patsubst %.cc,$(BUILD_DIR)/asan/obj/%.o,$(EPUB_SRCS))
$(BUILD_DIR)/asan/test_epub_book: $(ASAN_EPUB_OBJS) tests/epub/test_epub_book.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^ $(PKG_LIBS)
$(BUILD_DIR)/asan/test_page_renderer: $(ASAN_EPUB_OBJS) tests/epub/test_page_renderer.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^ $(PKG_LIBS)
$(BUILD_DIR)/asan/test_library_covers: $(ASAN_EPUB_OBJS) tests/epub/test_library_covers.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^ $(PKG_LIBS)
$(BUILD_DIR)/asan/test_highlights_vocab: $(addprefix $(BUILD_DIR)/asan/obj/,avocado/core/avocado_util.o avocado/core/avocado_paths.o avocado/engine/epub/book_progress.o avocado/engine/epub/reader_settings.o) tests/epub/test_highlights_vocab.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^
$(BUILD_DIR)/asan/test_stardict_audio: $(addprefix $(BUILD_DIR)/asan/obj/,avocado/core/avocado_util.o avocado/core/avocado_paths.o avocado/engine/stardict/stardict.o avocado/engine/audio/audiobook_player.o avocado/engine/audio/voice_recorder.o) tests/audio/test_stardict_audio.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^ -lz -lm
$(BUILD_DIR)/asan/test_kosync_gdrive: $(addprefix $(BUILD_DIR)/asan/obj/,avocado/core/avocado_util.o avocado/core/avocado_paths.o avocado/engine/kosync/kosync.o avocado/engine/transfer/gdrive_client.o) tests/net/test_kosync_gdrive.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^
$(BUILD_DIR)/asan/test_web_drop: $(addprefix $(BUILD_DIR)/asan/obj/,avocado/core/avocado_util.o avocado/core/avocado_paths.o avocado/engine/transfer/gdrive_client.o avocado/engine/transfer/web_drop_validation.o avocado/engine/transfer/web_drop_server.o) tests/net/test_web_drop.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^ -lcurl -lpthread
$(BUILD_DIR)/asan/test_keyboard: tests/ui/test_keyboard.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^
$(BUILD_DIR)/asan/test_app_refresh: $(LVGL_OBJS) $(ASAN_APP_OBJS) tests/ui/test_app_refresh.cc
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ $^ $(PKG_LIBS) -lm -lpthread
$(BUILD_DIR)/asan/test_plugins: tests/ui/test_plugins.cc plugins/calculator/calculator.c plugins/tasks/tasks.c plugins/prayer/prayer.c plugins/prayer/prayer_calc.h plugins/prayer/bd_zilas.h
	@mkdir -p $(dir $@)
	$(CXX) $(ASAN_FLAGS) -o $@ tests/ui/test_plugins.cc

test-asan: $(ASAN_BINS)
	@for t in $(ASAN_BINS); do ./$$t || exit 1; done

clean:
	rm -rf $(BUILD_DIR)

-include $(AVOCADO_OBJS:.o=.d)
-include $(ASAN_APP_OBJS:.o=.d)
