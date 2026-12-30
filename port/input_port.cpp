/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later
 * nuvio_input.h and ime.h on a phone: fingers and a paired controller as one stream
 * of presses, and the phone's keyboard. */
#include "nuvio_input.h"
#include "platform.h"
#include "platform/ime.h"
#include "touch.h"
#include <chrono>
#include <cstring>
#include <mutex>

static double now_s() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

static std::mutex s_lock;
static uint32_t s_held, s_pressed, s_released, s_inject;
static double s_dir_at, s_dir_next;

extern "C" {
void port_button(uint32_t b, int down)
{
    std::lock_guard<std::mutex> g(s_lock);
    if (down) {
        if (!(s_held & b))
            s_pressed |= b;
        s_held |= b;
        if (b & NUVIO_BTN_DPAD)
            s_dir_at = now_s(), s_dir_next = s_dir_at + 0.38;
    } else {
        s_released |= s_held & b;
        s_held &= ~b;
    }
}
void nuvio_input_open(int) {}
void nuvio_input_close(void) {}
void nuvio_input_trigger_resistance(int) {}
void nuvio_input_set_lightbar(uint32_t) {}
void nuvio_input_reset_lightbar(void) {}
void nuvio_input_pulse(int, int) {}
void nuvio_input_inject(uint32_t b, int) { std::lock_guard<std::mutex> g(s_lock); s_inject |= b; }
uint32_t nuvio_input_button_named(const char *) { return 0; }

void nuvio_input_poll(nuvio_input_state *out)
{
    std::memset(out, 0, sizeof *out);
    const uint32_t finger = touch::poll();
    std::lock_guard<std::mutex> g(s_lock);
    const double t = now_s();
    if (s_pressed)
        touch::set_on(false);
    out->pressed = s_pressed | s_inject | finger;
    out->released = s_released;
    out->held = s_held;
    if (const uint32_t d = s_held & NUVIO_BTN_DPAD) {
        out->held_for = t - s_dir_at;
        if (t >= s_dir_next) {
            out->pressed |= d, out->repeats = d;
            s_dir_next = t + (out->held_for > 1.4 ? 0.06 : 0.11);
        }
    }
    out->l2 = s_held & NUVIO_BTN_L2 ? 1.f : 0.f;
    out->r2 = s_held & NUVIO_BTN_R2 ? 1.f : 0.f;
    s_pressed = s_released = s_inject = 0;
}
}

namespace ime {
static std::mutex s_ime;
static bool s_up;
static Kind s_kind;
static std::function<void(const std::string &)> s_done;
static std::string s_text;
static int s_state;   /* 0 nothing new, 1 typing, 2 accepted, 3 cancelled */

bool init() { return true; }
bool active() { return s_up && s_kind != Kind::Search; }
void request(Kind kind, const std::string &title, const std::string &initial, std::function<void(const std::string &)> done)
{
    {
        std::lock_guard<std::mutex> g(s_ime);
        s_kind = kind, s_done = std::move(done), s_state = 0, s_up = true;
    }
    port_keyboard_show((int)kind, title.c_str(), initial.c_str());
}
void poll()
{
    std::function<void(const std::string &)> f;
    std::string text;
    {
        std::lock_guard<std::mutex> g(s_ime);
        if (!s_state)
            return;
        if (s_state == 2 || (s_state == 1 && s_kind == Kind::Search))
            f = s_done, text = s_text;
        if (s_state >= 2)
            s_up = false, s_done = nullptr;
        s_state = 0;
    }
    if (f)
        f(text);
}
void cancel()
{
    {
        std::lock_guard<std::mutex> g(s_ime);
        if (!s_up)
            return;
        s_up = false, s_done = nullptr, s_state = 0;
    }
    port_keyboard_hide();
}
bool showing() { return s_up; }
} // namespace ime

extern "C" void port_keyboard_text(const char *text, int done)
{
    std::lock_guard<std::mutex> g(ime::s_ime);
    if (!ime::s_up)
        return;
    ime::s_text = text ? text : "";
    ime::s_state = done == 1 ? 2 : done == 2 ? 3 : 1;
}
