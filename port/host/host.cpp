/* Jelly5 for iPhone: the test harness's "phone". Reads a script on stdin:
 *   size W H [top left bottom right] | wait S | tap X Y | hold X Y | drag X1 Y1 X2 Y2 MS | text T | cancel
 *   pad NAME | shot FILE | bg | fg | quit        (X, Y: pixels, or a fraction when < 1) */
#include "nuvio_input.h"
#include "platform.h"
#include "jf/jf_http.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <png.h>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>

extern std::atomic<const char *> g_shot;
bool write_png(const char *path, const uint8_t *px, int w, int h)
{   /* the canvas is transparent where a film would show: grey there */
    std::string flat((size_t)w * h * 3, 0);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t *p = px + ((size_t)(h - 1 - y) * w + x) * 4;
            for (int c = 0; c < 3; c++)
                flat[((size_t)y * w + x) * 3 + c] = (char)std::min(255, p[c] + (255 - p[3]) * 70 / 255);
        }
    png_image im;
    std::memset(&im, 0, sizeof im);
    im.version = PNG_IMAGE_VERSION, im.width = w, im.height = h, im.format = PNG_FORMAT_RGB;
    return png_image_write_to_file(&im, path, 0, flat.data(), 0, nullptr);
}
static std::atomic<bool> g_keys{false};
extern "C" {
const char *port_assets_dir(void) { return std::getenv("JELLY5_ASSETS"); }
void port_notify(const char *t) { std::printf("NOTE %s\n", t); std::fflush(stdout); }
void port_keyboard_show(int k, const char *t, const char *i) { g_keys = true; std::printf("KEYBOARD %d '%s' '%s'\n", k, t, i); std::fflush(stdout); }
void port_open_url(const char *u) { std::printf("OPEN %s\n", u); std::fflush(stdout); }
void port_keyboard_hide(void) { std::printf("KEYBOARD away\n"); std::fflush(stdout); }
const char *port_language(void) { const char *l = std::getenv("JELLY5_LANG"); return l ? l : "en-GB"; }
const char *port_device_id(void) { return "jelly5-host"; }
const char *port_device_name(void) { return "Test phone"; }
void port_player_active(int on, int video) { std::printf("PLAYER %d %d\n", on, video); std::fflush(stdout); }
void *port_video_layer(void) { return nullptr; }
uint8_t *port_system_font(const char *, int, size_t *) { return nullptr; }
void port_now_playing(const char *, const char *, const char *, double, double, int) {}
uint8_t *port_fetch(const char *url, size_t *len, int timeout, size_t max)
{
    jf::HttpResponse r = jf::http_request("GET", url, {}, "", timeout);
    if (!r.ok() || r.body.empty() || r.body.size() > max) return nullptr;
    uint8_t *p = (uint8_t *)std::malloc(r.body.size());
    std::memcpy(p, r.body.data(), *len = r.body.size());
    return p;
}
}
static int W = 1206, H = 2622;
static void nap(double s) { usleep((useconds_t)(s * 1e6)); }
int main()
{
    port_resize(W, H, 3, 186, 0, 102, 0);
    std::thread app([] { jelly5_app_main(); });
    app.detach();
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        std::string c;
        in >> c;
        auto xy = [&](float &x, float &y) { in >> x >> y; if (x < 1 && y < 1) x *= W, y *= H; };
        if (c == "size") {
            float t = 0, l = 0, b = 0, r = 0;
            in >> W >> H >> t >> l >> b >> r;
            port_resize(W, H, 3, t, l, b, r);
            port_redraw();
        } else if (c == "wait") {
            double s; in >> s; nap(s);
        } else if (c == "tap" || c == "hold") {
            float x, y; xy(x, y);
            port_touch(0, x, y); nap(c == "tap" ? 0.06 : 0.7); port_touch(2, x, y); nap(0.05);
        } else if (c == "drag") {
            float x, y, x2, y2, ms; xy(x, y); xy(x2, y2); in >> ms;
            port_touch(0, x, y);
            const int n = std::max(2, (int)(ms / 8));
            for (int i = 1; i <= n; i++) nap(0.008), port_touch(1, x + (x2 - x) * i / n, y + (y2 - y) * i / n);
            port_touch(2, x2, y2);
        } else if (c == "text") {
            std::string t; std::getline(in, t); if (!t.empty()) t.erase(0, 1);
            for (int i = 0; i < 100 && !g_keys; i++) nap(0.05);
            g_keys = false;
            port_keyboard_text(t.c_str(), 1); port_redraw(); nap(0.1);
        } else if (c == "cancel") port_keyboard_text("", 2);
        else if (c == "bg") port_set_active(0);
        else if (c == "fg") port_set_active(1);
        else if (c == "pad") {
            std::string b; in >> b;
            static const struct { const char *n; uint32_t b; } k[] = {{"up", NUVIO_BTN_UP}, {"down", NUVIO_BTN_DOWN}, {"left", NUVIO_BTN_LEFT},
                {"right", NUVIO_BTN_RIGHT}, {"cross", NUVIO_BTN_CROSS}, {"circle", NUVIO_BTN_CIRCLE}, {"options", NUVIO_BTN_OPTIONS},
                {"triangle", NUVIO_BTN_TRIANGLE}, {"square", NUVIO_BTN_SQUARE}, {"l1", NUVIO_BTN_L1}, {"r1", NUVIO_BTN_R1}, {"l3", NUVIO_BTN_L3}};
            for (auto &e : k) if (b == e.n) port_button(e.b, 1), nap(0.05), port_button(e.b, 0);
            nap(0.05);
        } else if (c == "shot") {
            static std::string f; in >> f;
            g_shot = f.c_str();
            for (int i = 0; i < 400 && g_shot.load(); i++) port_redraw(), nap(0.02);
            std::printf("SHOT %s%s\n", f.c_str(), g_shot.load() ? " FAILED" : ""); std::fflush(stdout);
        } else if (c == "quit") break;
    }
    std::fflush(stdout);
    _exit(0);
}
