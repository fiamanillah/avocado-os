# Portable Avocado OS sources + ESP32-S31 EspHal for Metalio E-Ink 4 Plus (470-global)
set(AVOCADO_SRCS
    "hal/esp_hal_display.cc"
    "hal/esp_hal_radio.cc"
    "hal/esp_hal_system.cc"
    "hal/esp_hal_audio.cc"
    "hal/esp_hal_http_ota.cc"
    "hal/esp_hal_plugin.cc"
    "avocado/hal/avocado_hal.cc"
    "avocado/core/avocado_util.cc"
    "avocado/core/avocado_paths.cc"
    "avocado/core/avocado_config.cc"
    "avocado/core/avocado_diag.cc"
    "avocado/core/reading_stats.cc"
    "avocado/core/key_bindings.cc"
    "avocado/engine/epub/zip_reader.cc"
    "avocado/engine/epub/epub_xml.cc"
    "avocado/engine/epub/epub_xhtml.cc"
    "avocado/engine/epub/epub_book.cc"
    "avocado/engine/epub/book_cache.cc"
    "avocado/engine/epub/book_progress.cc"
    "avocado/engine/epub/cover_cache.cc"
    "avocado/engine/epub/library_model.cc"
    "avocado/engine/epub/reader_settings.cc"
    "avocado/engine/epub/page_renderer_text.cc"
    "avocado/engine/epub/page_renderer.cc"
    "avocado/engine/epub/page_renderer_blit.cc"
    "avocado/engine/stardict/stardict.cc"
    "avocado/engine/audio/audiobook_player.cc"
    "avocado/engine/audio/voice_recorder.cc"
    "avocado/engine/kosync/kosync.cc"
    "avocado/engine/plugins/plugin_manager.cc"
    "avocado/engine/transfer/web_drop_validation.cc"
    "avocado/engine/transfer/web_drop_server.cc"
    "avocado/engine/transfer/gdrive_client.cc"
    "avocado/ui/shaping_label.cc"
    "avocado/ui/theme/avocado_logo_img.cc"
    "avocado/ui/avocado_ui_helpers.cc"
    "avocado/ui/avocado_keyboard.cc"
    "avocado/ui/app/app_core.cc"
    "avocado/ui/app/app_system.cc"
    "avocado/ui/app/app_fonts_chrome.cc"
    "avocado/ui/app/app_navigation.cc"
    "avocado/ui/home/home_screen.cc"
    "avocado/ui/home/sleep_screen.cc"
    "avocado/ui/quickbar/quickbar_overlay.cc"
    "avocado/ui/library/library_sheet.cc"
    "avocado/ui/library/library_screen.cc"
    "avocado/ui/reader/reader_engine.cc"
    "avocado/ui/reader/reader_screen.cc"
    "avocado/ui/reader/reader_selection_sync.cc"
    "avocado/ui/reader/reader_display_sheet.cc"
    "avocado/ui/reader/reader_modals.cc"
    "avocado/ui/reader/reader_modal_hub.cc"
    "avocado/ui/reader/reader_modal_sheets.cc"
    "avocado/ui/audiobook/audiobooks_model.cc"
    "avocado/ui/audiobook/audiobooks_screen.cc"
    "avocado/ui/audiobook/audiobook_player_screen.cc"
    "avocado/ui/transfer/companion_api.cc"
    "avocado/ui/transfer/transfer_async.cc"
    "avocado/ui/transfer/gdrive_ui.cc"
    "avocado/ui/transfer/gdrive_browser_screen.cc"
    "avocado/ui/transfer/transfer_screen.cc"
    "avocado/ui/apps/apps_menu_screen.cc"
    "avocado/ui/apps/highlights_sync_screen.cc"
    "avocado/ui/apps/recorder_screen.cc"
    "avocado/ui/apps/stats_screen.cc"
    "avocado/ui/apps/book_detail_screen.cc"
    "avocado/ui/apps/flashcards_calc_screen.cc"
    "avocado/ui/apps/plugin_lvgl_host.cc"
    "avocado/ui/display/display_settings_screen.cc"
    "avocado/ui/display/lockscreen_wallpaper_screen.cc"
    "avocado/ui/display/fonts_settings_screen.cc"
    "avocado/ui/settings/settings_home_screen.cc"
    "avocado/ui/settings/settings_network.cc"
    "avocado/ui/settings/settings_keys_owner.cc"
    "avocado/ui/settings/settings_system.cc"
)

set(AVOCADO_INCLUDE_DIRS
    "."
    "avocado"
)

target_add_binary_data(${COMPONENT_LIB} "assets/icons/avocado_icons.ttf.gz" BINARY)
target_add_binary_data(${COMPONENT_LIB} "assets/web/web_drop.html.gz" BINARY)

# Zero exceptions/RTTI across all Avocado & EspHal sources (slashes .eh_frame unwind bloat without touching CloudZao)
set_source_files_properties(${AVOCADO_SRCS}
    PROPERTIES COMPILE_OPTIONS "-fno-exceptions;-fno-rtti"
)

# Keep -O2 ONLY on tightest pixel blit & zlib inflate loops; everything else uses -Os for flash savings
set_source_files_properties(
    "avocado/engine/epub/page_renderer_blit.cc"
    "avocado/engine/epub/zip_reader.cc"
    PROPERTIES COMPILE_OPTIONS "-O2;-fno-exceptions;-fno-rtti"
)
if(CONFIG_DISPLAY_BACKEND_EPDIY)
    set_property(SOURCE
        "boards/common/display/epdiy/epdiy_riscv_ve_stub.c"
        "boards/common/display/epdiy/output_common/lut.c"
        APPEND PROPERTY COMPILE_OPTIONS -O3
    )
endif()

foreach(_av_dep idf::harfbuzz idf::espressif__libpng idf::espressif__esp_new_jpeg idf::espressif__freetype idf::espressif__zlib idf::esp_http_client idf::esp-tls idf::app_update idf::minimp3)
    if(TARGET ${_av_dep})
        target_link_libraries(${COMPONENT_LIB} PRIVATE ${_av_dep})
    endif()
endforeach()

# Retain --wrap target in libmain.a under LTO even after stripping legacy CloudZao callers
target_link_options(${COMPONENT_LIB} INTERFACE
    "-Wl,--undefined=__wrap_lv_async_call_cancel")

# LVGL 9.5 FreeType backend (CONFIG_LV_USE_FREETYPE=y) needs FreeType headers & symbols
foreach(_lvgl_comp lvgl__lvgl lvgl)
    idf_component_get_property(_lvgl_lib ${_lvgl_comp} COMPONENT_LIB)
    if(_lvgl_lib AND TARGET idf::espressif__freetype)
        target_link_libraries(${_lvgl_lib} PRIVATE idf::espressif__freetype)
        break()
    endif()
endforeach()
