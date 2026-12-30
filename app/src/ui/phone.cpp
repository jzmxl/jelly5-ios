/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ui/phone.h"
#include "ui/screen.h"
#include "ui_image.h"
#include <cmath>
#include <map>

namespace ui {
namespace {
/* 24x24, drawn as 2-unit lines ("L") or filled ("F"). */
const char *path_of(Icon i)
{
    switch (i) {
    case Icon::Home: return "L<path d='M4 11 L12 4 L20 11 V20 H14.5 V14.5 H9.5 V20 H4 Z'/>";
    case Icon::Film: return "L<rect x='3.5' y='5' width='17' height='14' rx='2.5'/><path d='M8 5 V19 M16 5 V19 M3.5 12 H8 M16 12 H20.5'/>";
    case Icon::Tv: return "L<rect x='3' y='7' width='18' height='12.5' rx='2.5'/><path d='M8.5 3 L12 7 L15.5 3'/>";
    case Icon::Music: return "L<circle cx='7' cy='17.5' r='2.7'/><circle cx='17' cy='15.5' r='2.7'/><path d='M9.7 17.5 V6.5 L19.7 4.5 V15.5'/>";
    case Icon::Live: return "L<circle cx='12' cy='12' r='2'/><path d='M7.8 16.2 A6 6 0 0 1 7.8 7.8 M16.2 7.8 A6 6 0 0 1 16.2 16.2 M5 19 A10 10 0 0 1 5 5 M19 5 A10 10 0 0 1 19 19'/>";
    case Icon::Discover: return "L<circle cx='12' cy='12' r='8.5'/><path d='M15.5 8.5 L13.4 13.4 L8.5 15.5 L10.6 10.6 Z'/>";
    case Icon::Search: return "L<circle cx='10.5' cy='10.5' r='6'/><path d='M15 15 L20 20'/>";
    case Icon::Back: return "L<path d='M14.5 5 L7.5 12 L14.5 19'/>";
    case Icon::Chevron: return "L<path d='M9.5 5 L16.5 12 L9.5 19'/>";
    case Icon::Play: return "F<path d='M8 5.2 C8 4.4 8.9 3.9 9.6 4.4 L19 11 C19.7 11.5 19.7 12.5 19 13 L9.6 19.6 C8.9 20.1 8 19.6 8 18.8 Z'/>";
    case Icon::Pause: return "F<rect x='6.5' y='4.5' width='4' height='15' rx='1.4'/><rect x='13.5' y='4.5' width='4' height='15' rx='1.4'/>";
    case Icon::Close: return "L<path d='M6 6 L18 18 M18 6 L6 18'/>";
    case Icon::Plus: return "L<path d='M12 5 V19 M5 12 H19'/>";
    case Icon::More: return "F<circle cx='5.5' cy='12' r='1.9'/><circle cx='12' cy='12' r='1.9'/><circle cx='18.5' cy='12' r='1.9'/>";
    case Icon::Info: return "L<circle cx='12' cy='12' r='8.5'/><path d='M12 11 V16.2 M12 7.6 V7.8'/>";
    case Icon::Shuffle: return "L<path d='M4 7 H7 C11 7 12 17 16.5 17 H20 M4 17 H7 C8.6 17 9.8 15.4 10.7 13.6 M13.2 9.8 C14 8.2 15 7 16.5 7 H20 M17.5 4.5 L20 7 L17.5 9.5 M17.5 14.5 L20 17 L17.5 19.5'/>";
    case Icon::Heart: return "L<path d='M12 19.5 C5 14.8 3.5 11.8 3.5 9 C3.5 6.4 5.5 4.7 7.7 4.7 C9.5 4.7 11.1 5.7 12 7.4 C12.9 5.7 14.5 4.7 16.3 4.7 C18.5 4.7 20.5 6.4 20.5 9 C20.5 11.8 19 14.8 12 19.5 Z'/>";
    case Icon::HeartOn: return "F<path d='M12 20.5 C4.6 15.4 2.6 12.2 2.6 9 C2.6 5.9 5 3.8 7.7 3.8 C9.4 3.8 11 4.6 12 6 C13 4.6 14.6 3.8 16.3 3.8 C19 3.8 21.4 5.9 21.4 9 C21.4 12.2 19.4 15.4 12 20.5 Z'/>";
    case Icon::Check: return "L<path d='M5 12.5 L10 17.5 L19.5 7'/>";
    case Icon::Subtitles: return "L<rect x='3' y='5' width='18' height='14' rx='3'/><path d='M6.8 11 H9.5 M12.5 11 H17.2 M6.8 15 H12 M15 15 H17.2'/>";
    case Icon::Episodes: return "L<rect x='3.5' y='9' width='17' height='11' rx='2.5'/><path d='M6 5.8 H18 M8.5 2.9 H15.5'/>";
    case Icon::Next: return "F<path d='M5 5.6 C5 4.8 5.9 4.4 6.5 4.8 L15 11.2 C15.5 11.6 15.5 12.4 15 12.8 L6.5 19.2 C5.9 19.6 5 19.2 5 18.4 Z'/><rect x='16.6' y='4.7' width='2.7' height='14.6' rx='1.2'/>";
    case Icon::Prev: return "F<path d='M19 5.6 C19 4.8 18.1 4.4 17.5 4.8 L9 11.2 C8.5 11.6 8.5 12.4 9 12.8 L17.5 19.2 C18.1 19.6 19 19.2 19 18.4 Z'/><rect x='4.7' y='4.7' width='2.7' height='14.6' rx='1.2'/>";
    case Icon::Back10: return "L<path d='M12 4.5 A8 8 0 1 1 4.6 9.5 M12 1.6 L8.6 4.5 L12 7.4'/>";
    case Icon::Fwd10: return "L<path d='M12 4.5 A8 8 0 1 0 19.4 9.5 M12 1.6 L15.4 4.5 L12 7.4'/>";
    case Icon::Gauge: return "L<path d='M4.5 17.5 A9 9 0 1 1 19.5 17.5 M12 13 L15.6 8.6'/><circle cx='12' cy='13.2' r='1'/>";
    case Icon::Fill: return "L<path d='M4 9.5 V4.5 H9 M15 4.5 H20 V9.5 M20 14.5 V19.5 H15 M9 19.5 H4 V14.5'/>";
    case Icon::User: return "L<circle cx='12' cy='8.2' r='3.9'/><path d='M4.5 20 C5.4 15.8 8.4 14.2 12 14.2 C15.6 14.2 18.6 15.8 19.5 20'/>";
    case Icon::Lock: return "L<rect x='5' y='10.5' width='14' height='9.5' rx='2.5'/><path d='M8 10.5 V8 A4 4 0 0 1 16 8 V10.5'/>";
    }
    return "L";
}
}

void draw_icon(Icon i, float cx, float cy, float size, float a)
{
    static std::map<std::pair<int, int>, const gfx::Texture *> cache;
    const int px = (int)std::ceil(size * gfx::scale());
    if (px <= 0 || px > 1024)
        return;
    const gfx::Texture *&t = cache[{(int)i, px}];
    if (!t) {
        const char *p = path_of(i);
        const std::string svg =
            std::string("<svg xmlns='http://www.w3.org/2000/svg' width='24' height='24' viewBox='0 0 24 24'><g ") +
            (*p == 'F' ? "fill='#fff'>" : "fill='none' stroke='#fff' stroke-width='1.9' stroke-linecap='round' stroke-linejoin='round'>") +
            (p + 1) + "</g></svg>";
        ui_image img;
        if (ui_image_decode((const uint8_t *)svg.c_str(), svg.size(), px, px, &img) != 0)
            return;
        t = gfx::texture_from_image(&img);
        ui_image_free(&img);
        if (!t)
            return;
    }
    gfx::image({cx - size / 2, cy - size / 2, size, size}, t, a, 0, false);
}

void icon_button(Icon i, float cx, float cy, float d, uint32_t button, float a, std::function<void()> focus)
{
    if (a <= 0.01f)
        return;
    const gfx::Rect r{cx - d / 2, cy - d / 2, d, d};
    glass_panel(r, d / 2, a, false);
    draw_icon(i, cx, cy, d * 0.5f, a);
    if (a > 0.5f)
        touch::zone({r.x - 10, r.y - 10, d + 20, d + 20}, std::move(focus), button, 0);
}

void touch_buttons(float x, float cy, const std::vector<std::pair<std::string, uint32_t>> &buttons, int align)
{
    const gfx::TextStyle ts{gfx::SemiBold, 24};
    float all = -16;
    for (const auto &b : buttons)
        all += gfx::text_width(b.first, ts) + 60 + 16;
    float bx = align == 1 ? x - all / 2 : align == 2 ? x - all : x;
    for (const auto &b : buttons) {
        const float w = gfx::text_width(b.first, ts) + 60;
        const gfx::Rect r{bx, cy - 33, w, 66};
        draw_glass_placeholder(r, 33, 1.f);
        gfx::text(bx + w / 2, cy + 9, b.first, ts, kText, 1);
        touch::zone(r, nullptr, b.second, 0);
        bx += w + 16;
    }
}

void back_button(float a)
{
    if (!touch::on())
        return;
    if (gfx::tall())
        icon_button(Icon::Back, 36 + 34, top_y() + 34, 68, NUVIO_BTN_CIRCLE, a);
    else
        icon_button(Icon::Back, 66, 66, 76, NUVIO_BTN_CIRCLE, a);
}
} // namespace ui
