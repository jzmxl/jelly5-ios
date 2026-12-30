/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later
 * What the screens share for fingers and for the phone held upright. */
#pragma once
#include "gfx/gfx.h"
#include "touch.h"
#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace ui {
/* The page's side margin: the TV's 120, or a phone's upright. */
inline float pad() { return gfx::tall() ? 36.f : 120.f; }
/* Upright: where a page's content may begin and must end (the clock, the tab bar). */
inline float top_y() { return gfx::safe_top() + 8; }
constexpr float kTabBarH = 92;
inline float bar_top() { return gfx::H - std::max(26.f, gfx::safe_bottom() * 0.72f) - kTabBarH; }

enum class Icon { Home, Film, Tv, Music, Live, Discover, Search, Back, Play, Pause, Close, More, Info, Shuffle, Heart, HeartOn,
                  Check, Subtitles, Episodes, Next, Prev, Back10, Fwd10, Gauge, Fill, Plus, User, Chevron, Lock };
/* A line icon, whole in a square of `size` centred on (cx, cy), white at opacity. */
void draw_icon(Icon i, float cx, float cy, float size, float opacity);

/* A round glass button with an icon; pressing it gives `button`. */
void icon_button(Icon i, float cx, float cy, float d, uint32_t button, float opacity = 1.f, std::function<void()> focus = nullptr);
/* Buttons with words, side by side; align as draw_pad_hints. */
void touch_buttons(float x, float cy, const std::vector<std::pair<std::string, uint32_t>> &buttons, int align);
/* The way back from a page opened over another, shown to fingers only. */
void back_button(float opacity = 1.f);
}
