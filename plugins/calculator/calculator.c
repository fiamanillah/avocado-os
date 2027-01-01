#include "../../avocado/hal/avocado_plugin_api.h"
#include "calculator_engine.h"

static const avocado_plugin_api_t* api;
static Calculator calculator;
static void* result_label;
static void* expression_label;
static void* message_label;

static void show(void) {
    const char* hint = "12-digit precision · Sequential";
    const char* result = calculator.input;
    if (calculator.error) {
        result = "Error";
        hint = calculator.error == CALC_DIV_ZERO
                   ? "Cannot divide by zero. Enter a new number."
                   : "Out of range. Enter a new number.";
    } else if (calculator.input_limit) {
        hint = "Up to 12 input digits";
    }
    api->set_text(result_label, result);
    api->set_text(expression_label, calculator.expression);
    api->set_text(message_label, hint);
}

static void on_key_click(void* ctx) {
    CalcInput(&calculator, (char)(uintptr_t)ctx);
    show();
}

int app_main(int argc, char** argv) {
    if (argc != 1 || !argv || !argv[0]) return -1;
    api = (const avocado_plugin_api_t*)argv[0];
    if (api->abi_version != AVOCADO_PLUGIN_ABI_VERSION || !api->label || !api->button || !api->set_text) {
        return -1;
    }
    CalcReset(&calculator);

    const int pad = 8;
    const int gap = 12;
    const int w = api->width - pad * 2;
    const int disp_h = (api->height >= 720) ? 200 : 148;

    void* display = api->label(api->root, pad, 8, w, disp_h, "");
    api->set_border(display, 16, 2);

    expression_label = api->label(api->root, pad + 18, 22, w - 36, 44, "");
    api->set_align(expression_label, AVOCADO_ALIGN_RIGHT);
    api->set_font_size(expression_label, AVOCADO_FONT_MD);

    result_label = api->label(api->root, pad + 18, (api->height >= 720) ? 84 : 68, w - 36, 92, "0");
    api->set_align(result_label, AVOCADO_ALIGN_RIGHT);
    api->set_font_size(result_label, AVOCADO_FONT_XL);

    const int top = disp_h + 24;
    const int kw = (w - gap * 3) / 4;
    const int kh = (api->height - top - 52 - gap * 4) / 5;
    const int key_font = (kh >= 84 && kw >= 100) ? AVOCADO_FONT_XL : AVOCADO_FONT_LG;
    const int icon_font = (kh >= 84 && kw >= 100) ? AVOCADO_FONT_ICON_LG : AVOCADO_FONT_ICON;
    static const char keys[] = {
        'C','N','%','/',
        '7','8','9','*',
        '4','5','6','-',
        '1','2','3','+',
        '<','0','.','='
    };
    static const char* const labels[] = {
        "AC","±","%","÷",
        "7","8","9","×",
        "4","5","6","−",
        "1","2","3","+",
        "\xEE\x82\xAE","0",".","="
    };
    for (unsigned i = 0; i < 20; ++i) {
        const char k = keys[i];
        const int style = (k == '=') ? AVOCADO_BTN_SOLID : ((i < 4 || i % 4 == 3 || k == '<') ? AVOCADO_BTN_BOLD : AVOCADO_BTN_NORMAL);
        void* btn = api->button(
            api->root,
            pad + (int)(i % 4) * (kw + gap),
            top + (int)(i / 4) * (kh + gap),
            kw, kh, labels[i], on_key_click, (void*)(uintptr_t)k, style);
        if (!btn) return -1;
        api->set_font_size(btn, (k == '<') ? icon_font : key_font);
    }

    message_label = api->label(api->root, pad, api->height - 38, w, 32, "");
    api->set_align(message_label, AVOCADO_ALIGN_CENTER);
    api->set_font_size(message_label, AVOCADO_FONT_SM);
    show();
    return 0;
}
