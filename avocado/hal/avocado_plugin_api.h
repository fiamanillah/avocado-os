#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AVOCADO_PLUGIN_ABI_VERSION 1u
#define AVOCADO_PLUGIN_EXT_MAGIC   0x41564F32u  /* 'AVO2': clear/load_data/save_data/get_date */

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
} avocado_plugin_api_t;

#ifdef __cplusplus
}
#endif
