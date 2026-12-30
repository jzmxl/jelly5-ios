/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later */
#include "evo_boot_log.h"
#include "platform.h"
#include "ui_assets.h"
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>

static std::atomic<int> s_active{1}, s_redraw{0};
extern "C" {
void port_set_active(int on) { s_active = on; if (on) s_redraw = 1; }
int port_is_active(void) { return s_active; }
void port_redraw(void) { s_redraw = 1; }
int port_take_redraw(void) { return s_redraw.exchange(0); }

void evo_boot_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(stderr, fmt, ap);
    std::fputc('\n', stderr);
    va_end(ap);
}

/* The app's fonts and wordmark, read once from the bundle (compiled in on the PS5). */
static ui_asset load(const char *name)
{
    ui_asset a = {(const uint8_t *)"", 0};
    FILE *f = std::fopen((std::string(port_assets_dir()) + "/" + name).c_str(), "rb");
    if (!f)
        return a;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    uint8_t *p = (uint8_t *)std::malloc((size_t)n + 1);
    if (p && std::fread(p, 1, (size_t)n, f) == (size_t)n) {
        p[n] = 0;
        a.data = p, a.size = (size_t)n;
    }
    std::fclose(f);
    return a;
}
#define ASSET(fn, file) ui_asset fn(void) { static const ui_asset a = load(file); return a; }
ASSET(ui_asset_font_inter_regular, "fonts/Inter-Regular.ttf")
ASSET(ui_asset_font_inter_medium, "fonts/Inter-Medium.ttf")
ASSET(ui_asset_font_inter_semibold, "fonts/Inter-SemiBold.ttf")
ASSET(ui_asset_font_inter_bold, "fonts/Inter-Bold.ttf")
ASSET(ui_asset_font_roboto_regular, "fonts/Roboto-Regular.ttf")
ASSET(ui_asset_font_roboto_bold, "fonts/Roboto-Bold.ttf")
ASSET(ui_asset_font_naskh_regular, "fonts/NotoNaskhArabicUI-Regular.ttf")
ASSET(ui_asset_font_naskh_bold, "fonts/NotoNaskhArabicUI-Bold.ttf")
ASSET(ui_asset_font_noto_emoji, "fonts/NotoEmoji.ttf")
ASSET(ui_asset_font_noto_symbols, "fonts/NotoSansSymbols-Subset.ttf")
ASSET(ui_asset_img_wordmark, "brand/wordmark.png")
}
