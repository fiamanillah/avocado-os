#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AVOCADO_PLUGIN_ABI_VERSION 1u
#define AVOCADO_PLUGIN_EXT_MAGIC   0x41564F32u  /* 'AVO2': clear/load_data/save_data/get_date */
#define AVOCADO_PLUGIN_EXT3_MAGIC  0x41564F33u  /* 'AVO3': get_time/set_tick_cb/read_sd_file/download_sd_file/get_clock_24h */

enum {
    AVOCADO_ALIGN_LEFT = 0,
    AVOCADO_ALIGN_CENTER = 1,
    AVOCADO_ALIGN_RIGHT = 2,
};

enum {
    AVOCADO_FONT_XS = 0,
    AVOCADO_FONT_SM = 1,
    AVOCADO_FONT_MD = 2,
    AVOCADO_FONT_LG = 3,
    AVOCADO_FONT_ICON = 4,
    AVOCADO_FONT_XL = 5,
    AVOCADO_FONT_ICON_LG = 6,
};

enum {
    AVOCADO_BTN_NORMAL = 0,
    AVOCADO_BTN_SOLID = 1,
    AVOCADO_BTN_BOLD = 2,
    AVOCADO_BTN_DOTTED = 3,
    AVOCADO_BTN_TRANSP = 4,
};

typedef struct avocado_plugin_api {
    uint32_t abi_version;
    int width;
    int height;
    void* root;
    void* host;
    void* (*label)(void* parent, int x, int y, int w, int h, const char* text);
    void* (*button)(void* parent, int x, int y, int w, int h, const char* text,
                    void (*on_click)(void* ctx), void* ctx, int style_kind);
    void (*set_text)(void* widget, const char* text);
    void (*set_align)(void* widget, int align);
    void (*set_font_size)(void* widget, int size);
    void (*set_border)(void* widget, int radius, int border_w);
    void (*exit_app)(void* host);
    void (*clear)(void* widget);
    int (*load_data)(void* host, char* buf, int max_len);
    int (*save_data)(void* host, const char* data, int len);
    int (*get_date)(void* host, int* year, int* month, int* day);
    void (*prompt_text)(void* host, const char* title, const char* placeholder,
                        const char* initial, int max_len,
                        void (*on_done)(void* ctx, const char* text), void* ctx);
    void (*set_button_style)(void* widget, int style_kind);
    uint32_t ext_magic;
    /* Optional AVO3 extensions (valid iff ext3_magic == AVOCADO_PLUGIN_EXT3_MAGIC): */
    int (*get_time)(void* host, int* hour, int* minute, int* second);
    void (*set_tick_cb)(void* host, void (*on_tick)(void* ctx), void* ctx, int interval_ms);
    int (*read_sd_file)(void* host, const char* rel_sd_path, int offset, char* buf, int max_len);
    int (*download_sd_file)(void* host, const char* url, const char* rel_sd_path);
    int (*get_clock_24h)(void* host);
    uint32_t ext3_magic;
} avocado_plugin_api_t;

#ifdef __cplusplus
}
#endif
