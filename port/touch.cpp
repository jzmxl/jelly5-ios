/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later */
#include "touch.h"
#include "platform.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <vector>

namespace touch {
namespace {
struct Area {
    enum Kind { Zone, PanX, PanY, Slide, Cover } kind;
    gfx::Rect r;
    std::function<void()> focus;
    uint32_t button = 0, long_button = 0;
    const void *key = nullptr;
};
struct Event { int phase; float x, y; double t; };
std::mutex s_lock;
std::vector<Event> s_events;
std::vector<Area> s_live, s_next;
bool s_on = true, s_down = false, s_moved = false, s_long = false, s_edge = false;
gfx::Rect s_start{}, s_last{};
double s_down_at = 0;
float s_vx = 0, s_vy = 0;
double s_move_at = 0;
struct Owner { const void *key = nullptr; Area::Kind kind = Area::Zone; } s_owner;
struct Moved { float delta = 0, velocity = 0, x = 0; bool released = false; };
std::map<const void *, Moved> s_moves;

double now()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
bool in(const gfx::Rect &r, float x, float y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }
float pt() { return gfx::tall() ? gfx::W / 420.f : gfx::H / 430.f; }   /* about a point, in logical px */

void add(Area a)
{
    gfx::Rect c;
    if (gfx::scissor_now(&c)) {   /* only what can be seen is touched */
        const float x0 = std::max(a.r.x, c.x), y0 = std::max(a.r.y, c.y);
        const float x1 = std::min(a.r.x + a.r.w, c.x + c.w), y1 = std::min(a.r.y + a.r.h, c.y + c.h);
        a.r = {x0, y0, x1 - x0, y1 - y0};
    }
    if (a.r.w > 0 && a.r.h > 0)
        s_next.push_back(std::move(a));
}
const Area *hit(float x, float y, bool zone)
{
    for (size_t i = s_live.size(); i-- > 0;) {
        const Area &a = s_live[i];
        if (!in(a.r, x, y))
            continue;
        if (a.kind == Area::Cover)
            return nullptr;
        if (zone == (a.kind == Area::Zone))
            return &a;
    }
    return nullptr;
}
uint32_t press(float x, float y, bool is_long)
{
    const Area *a = hit(x, y, true);
    if (!a)
        return 0;
    const uint32_t b = is_long ? a->long_button : a->button;
    if (is_long && !b)
        return 0;
    const std::function<void()> f = a->focus;
    s_live.clear();
    if (f)
        f();
    return b;
}
} // namespace

bool on() { return s_on; }
void set_on(bool v) { s_on = v; }
float down_x() { return s_start.x; }
bool busy()
{
    std::lock_guard<std::mutex> g(s_lock);
    return s_down || !s_events.empty() || !s_moves.empty();
}
void zone(const gfx::Rect &r, std::function<void()> focus, uint32_t button, uint32_t long_button)
{
    add({Area::Zone, r, std::move(focus), button, long_button, nullptr});
}
void cover(const gfx::Rect &r) { add({Area::Cover, r, nullptr, 0, 0, nullptr}); }
void cover_all()
{
    s_next.clear();
}
Pan pan(const void *key, const gfx::Rect &r, Axis axis, float *delta, float *velocity)
{
    add({axis == Axis::X ? Area::PanX : Area::PanY, r, nullptr, 0, 0, key});
    *delta = *velocity = 0;
    auto it = s_moves.find(key);
    if (it != s_moves.end()) {
        *delta = it->second.delta, *velocity = it->second.velocity;
        const bool rel = it->second.released;
        s_moves.erase(it);
        return rel ? Released : Dragging;
    }
    return s_down && s_owner.key == key ? Dragging : None;
}
Pan slide(const void *key, const gfx::Rect &r, float *x)
{
    add({Area::Slide, r, nullptr, 0, 0, key});
    auto it = s_moves.find(key);
    if (it != s_moves.end()) {
        *x = it->second.x;
        const bool rel = it->second.released;
        s_moves.erase(it);
        return rel ? Released : Dragging;
    }
    if (s_down && s_owner.key == key) {
        *x = s_last.x;
        return Dragging;
    }
    return None;
}

bool Scroller::step(const gfx::Rect &r, Axis axis, float max, float dt)
{
    max = std::max(0.f, max);
    float d = 0, v = 0;
    const Pan p = pan(this, r, axis, &d, &v);
    held = p == Dragging;
    if (p != None) {
        goal = -1;
        const bool past = pos < 0 || pos > max;
        pos -= past ? d * 0.45f : d;
        vel = p == Released ? -v : 0;
        if (held)
            return true;
    }
    if (goal >= 0) {
        const float g = std::min(goal, max), e = g - pos;
        if (std::fabs(e) < 0.5f) {
            pos = g, goal = -1;
            return false;
        }
        pos += e * (1.f - std::exp(-12.f * dt));
        return true;
    }
    if (pos < 0 || pos > max) {   /* past the end: back */
        const float g = pos < 0 ? 0.f : max;
        vel *= std::exp(-14.f * dt);
        pos += vel * dt;
        pos += (g - pos) * (1.f - std::exp(-11.f * dt));
        if (std::fabs(pos - g) < 0.5f && std::fabs(vel) < 20.f) {
            pos = g, vel = 0;
            return false;
        }
        return true;
    }
    if (std::fabs(vel) > 8.f) {
        pos += vel * dt;
        vel *= std::exp(-2.1f * dt);   /* as a UIScrollView slows down */
        return true;
    }
    vel = 0;
    return false;
}

bool drag_index(const void *key, const gfx::Rect &r, Axis axis, float *value, float unit, int *index, int count)
{
    float d = 0, v = 0;
    const Pan p = pan(key, r, axis, &d, &v);
    if (p == None || count <= 0 || unit <= 0)
        return false;
    const float last = (float)(count - 1);
    const bool past = *value < 0 || *value > last;
    *value -= d / unit * (past ? 0.4f : 1.f);
    const float aim = p == Released ? *value - v * 0.28f / unit : *value;
    const int i = (int)std::lround(std::max(0.f, std::min(last, aim)));
    const bool changed = i != *index;
    *index = i;
    return changed;
}

void begin_collect() { s_next.clear(); }
void end_collect() { s_live = std::move(s_next); s_next.clear(); }
void clear() { s_live.clear(); s_next.clear(); }

uint32_t poll()
{
    std::vector<Event> ev;
    {
        std::lock_guard<std::mutex> g(s_lock);
        ev.swap(s_events);
    }
    if (!ev.empty())
        port_redraw();   /* whatever it does shows, also where it presses no button */
    uint32_t out = 0;
    for (size_t i = 0; i < ev.size(); i++) {
        const Event &e = ev[i];
        float x = e.x, y = e.y;
        gfx::to_canvas(&x, &y);
        if (e.phase == 0) {
            s_on = true;
            s_down = true, s_moved = s_long = false;
            s_start = s_last = {x, y, 0, 0};
            s_down_at = s_move_at = e.t;
            s_vx = s_vy = 0;
            s_owner = {};
            s_edge = x < -gfx::margin_x() + 26 * pt();
            /* a finger on a list that glides stops it */
            for (const Area &a : s_live)
                if ((a.kind == Area::PanX || a.kind == Area::PanY) && in(a.r, x, y))
                    s_moves[a.key];
            if (const Area *a = hit(x, y, false); a && a->kind == Area::Slide) {
                s_owner = {a->key, a->kind};
                s_moved = true;
                s_moves[a->key].x = x;
            }
        } else if (e.phase == 1 && s_down) {
            const float dx = x - s_start.x, dy = y - s_start.y;
            if (!s_moved && !s_long && std::hypot(dx, dy) > 9 * pt()) {
                s_moved = true;
                const bool horizontal = std::fabs(dx) > std::fabs(dy);
                if (!(s_edge && horizontal && dx > 0)) {
                    s_edge = false;
                    for (size_t k = s_live.size(); k-- > 0;) {
                        const Area &a = s_live[k];
                        if (!in(a.r, s_start.x, s_start.y))
                            continue;
                        if (a.kind == Area::Cover)
                            break;
                        if (a.kind == (horizontal ? Area::PanX : Area::PanY)) {
                            s_owner = {a.key, a.kind};
                            break;
                        }
                    }
                }
                s_last = {x, y, 0, 0};   /* from here on: no jump by what told it apart from a tap */
            }
            const double dt = std::max(0.001, e.t - s_move_at);
            const float k = (float)std::min(1.0, dt / 0.045);
            s_vx += ((x - s_last.x) / (float)dt - s_vx) * k;
            s_vy += ((y - s_last.y) / (float)dt - s_vy) * k;
            s_move_at = e.t;
            if (s_owner.key) {
                Moved &m = s_moves[s_owner.key];
                m.delta += s_owner.kind == Area::PanX ? x - s_last.x : y - s_last.y;
                m.x = x;
            }
            s_last = {x, y, 0, 0};
        } else if ((e.phase == 2 || e.phase == 3) && s_down) {
            s_down = false;
            if (e.t - s_move_at > 0.09)
                s_vx = s_vy = 0;   /* it rested before it let go */
            if (s_owner.key) {
                Moved &m = s_moves[s_owner.key];
                m.velocity = s_owner.kind == Area::PanX ? s_vx : s_vy;
                m.x = s_last.x;
                m.released = true;
                s_owner = {};
            } else if (s_edge && s_moved && e.phase == 2 && s_last.x - s_start.x > 55 * pt()) {
                out |= NUVIO_BTN_CIRCLE;
            } else if (!s_moved && !s_long && e.phase == 2) {
                out |= press(s_start.x, s_start.y, false);
            }
            if (out) {   /* one press at a time: the rest waits for the screen it opens */
                std::lock_guard<std::mutex> g(s_lock);
                s_events.insert(s_events.begin(), ev.begin() + i + 1, ev.end());
                return out;
            }
        }
    }
    if (s_down && !s_moved && !s_long && now() - s_down_at > 0.45) {
        s_long = true;
        out |= press(s_start.x, s_start.y, true);
    }
    return out;
}
} // namespace touch

extern "C" void port_touch(int phase, float x, float y)
{
    std::lock_guard<std::mutex> g(touch::s_lock);
    touch::s_events.push_back({phase, x, y, touch::now()});
}
