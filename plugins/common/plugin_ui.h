/* Shared plugin UI helpers (intentionally no include guard so multi-namespace C++ harnesses re-instantiate cleanly) */

#include "../../avocado/hal/avocado_plugin_api.h"
#include <stddef.h>
#include <stdint.h>

#ifndef PUI_ICO_ARROW_L
/* Shared Lucide icon codepoints (must match avocado_icons.h) */
#define PUI_ICO_ARROW_L   "\xEE\x81\x88" /* U+E048 arrow-left */
#define PUI_ICO_CHECK     "\xEE\x81\xAC" /* U+E06C check */
#define PUI_ICO_CHEV_L    "\xEE\x81\xAE" /* U+E06E chevron-left */
#define PUI_ICO_CHEV_R    "\xEE\x81\xAF" /* U+E06F chevron-right */
#define PUI_ICO_FLAME     "\xEE\x83\x92" /* U+E0D2 flame */
#define PUI_ICO_FILTER    "\xEE\x83\x9C" /* U+E0DC filter */
#define PUI_ICO_EDIT      "\xEE\x83\xB4" /* U+E0F4 highlighter / edit */
#define PUI_ICO_PLUS      "\xEE\x84\xBD" /* U+E13D plus */
#define PUI_ICO_SETTINGS  "\xEE\x85\x94" /* U+E154 settings */
#define PUI_ICO_TRASH     "\xEE\x86\x8E" /* U+E18E trash-2 */
#define PUI_ICO_CALENDAR  "\xEE\x8A\xB9" /* U+E2B9 calendar-days */
#define PUI_ICO_SUNRISE   "\xEE\x85\xB9" /* U+E179 sunrise */
#define PUI_ICO_SUNSET    "\xEE\x85\xBA" /* U+E17A sunset */

#define PUI_RAD_SM 6
#define PUI_RAD_MD 10
#endif

static inline size_t pui_str_len(const char* s) {
    size_t n = 0;
    if (s) {
        while (s[n]) ++n;
    }
    return n;
}

static inline void pui_str_copy(char* dst, size_t cap, const char* src) {
    size_t i = 0;
    if (!dst || cap == 0) return;
    if (src) {
        while (i + 1 < cap && src[i]) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

static inline char* pui_put_str(char* p, char* end, const char* s) {
    if (!s || !p || p >= end) return p;
    while (*s && p + 1 < end) *p++ = *s++;
    return p;
}

static inline char* pui_put_ch(char* p, char* end, char ch) {
    if (p && p + 1 < end) *p++ = ch;
    return p;
}

static inline char* pui_put_int(char* p, char* end, int v) {
    char tmp[16];
    int n = 0;
    unsigned u = (v < 0) ? (0u - (unsigned)v) : (unsigned)v;
    if (v < 0 && p + 1 < end) *p++ = '-';
    do {
        tmp[n++] = (char)('0' + (u % 10u));
        u /= 10u;
    } while (u && n < 16);
    while (n > 0 && p + 1 < end) *p++ = tmp[--n];
    return p;
}

static inline char* pui_put_2d(char* p, char* end, int v) {
    if (p + 2 >= end) return p;
    *p++ = (char)('0' + ((v / 10) % 10));
    *p++ = (char)('0' + (v % 10));
    return p;
}

static inline void pui_hrule(const avocado_plugin_api_t* a, int x, int y, int w) {
    void* l = a->label(a->root, x, y, w, 1, "");
    a->set_border(l, 0, 1);
}

static inline void pui_card(const avocado_plugin_api_t* a, int x, int y, int w, int h, int bw) {
    void* l = a->label(a->root, x, y, w, h, "");
    a->set_border(l, PUI_RAD_MD, bw);
}

static inline void pui_dotted_card(const avocado_plugin_api_t* a, int x, int y, int w, int h) {
    void* b = a->button(a->root, x, y, w, h, "", NULL, NULL, AVOCADO_BTN_DOTTED);
    a->set_border(b, PUI_RAD_MD, 2);
}

static inline void* pui_vicon(const avocado_plugin_api_t* a, int x, int y, int w, int h,
                              const char* ico, int font) {
    void* b = a->button(a->root, x, y, w, h, ico, NULL, NULL, AVOCADO_BTN_TRANSP);
    a->set_border(b, 0, 0);
    a->set_font_size(b, font);
    return b;
}

static inline void* pui_vtext(const avocado_plugin_api_t* a, int x, int y, int w, int h,
                              const char* txt, int font, int align) {
    void* b = a->button(a->root, x, y, w, h, txt, NULL, NULL, AVOCADO_BTN_TRANSP);
    a->set_border(b, 0, 0);
    a->set_font_size(b, font);
    a->set_align(b, align);
    return b;
}

static inline void pui_caption(const avocado_plugin_api_t* a, int x, int y, int w, const char* txt) {
    void* l = a->label(a->root, x, y, w, 22, txt);
    a->set_font_size(l, AVOCADO_FONT_XS);
}

static inline void* pui_pill_button(const avocado_plugin_api_t* a, int x, int y, int w, int h,
                                    const char* txt, void (*cb)(void*), void* ctx,
                                    int active, int font) {
    void* b = a->button(a->root, x, y, w, h, txt, cb, ctx,
                        active ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
    a->set_border(b, PUI_RAD_SM, 2);
    a->set_font_size(b, font);
    return b;
}

/* Unified sub-screen header: bordered Back icon pill at x=12, centered title, optional right pill. */
static inline int pui_sub_header(const avocado_plugin_api_t* a, int w, int compact, const char* title,
                                 void (*back_cb)(void*), void* back_ctx,
                                 const char* right_txt, void (*right_cb)(void*), void* right_ctx) {
    const int pad = 12;
    const int top_h = compact ? 46 : 56;
    const int bw = compact ? 44 : 48;
    const int bh = compact ? 34 : 40;
    const int by = (top_h - bh) / 2;

    void* bb = a->button(a->root, pad, by, bw, bh, PUI_ICO_ARROW_L, back_cb, back_ctx, AVOCADO_BTN_NORMAL);
    a->set_border(bb, PUI_RAD_SM, 2);
    a->set_font_size(bb, AVOCADO_FONT_ICON);

    const int right_w = right_txt ? (compact ? 78 : 86) : bw;
    const int tx = pad + right_w + 8;
    const int tw = w - 2 * tx;
    pui_vtext(a, tx, 2, tw, top_h - 4, title, AVOCADO_FONT_MD, AVOCADO_ALIGN_CENTER);

    if (right_txt && right_cb) {
        pui_pill_button(a, w - pad - right_w, by, right_w, bh, right_txt, right_cb, right_ctx, 0, AVOCADO_FONT_XS);
    }

    pui_hrule(a, pad, top_h, w - 2 * pad);
    return top_h + (compact ? 6 : 12);
}
