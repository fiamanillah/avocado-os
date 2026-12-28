#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AVOCADO_PLUGIN_ABI_VERSION 1u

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
} avocado_plugin_api_t;

#ifdef __cplusplus
}
#endif
