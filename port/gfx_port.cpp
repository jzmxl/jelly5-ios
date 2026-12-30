/*
 * Jelly5 - Jellyfin for PS5; this file: Jelly5 for iPhone
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * gfx.h over device.h. The drawing itself (rounded quads, fade masks, shadows,
 * rims, text) is Jelly5's src/gfx/gfx_agc.cpp; the PS5's command buffers, memory
 * pool and PS VR2 room are gone, and the canvas follows the phone.
 */
#include "gfx/gfx.h"
#include "device.h"
#include "platform.h"
#include "touch.h"
#include "ui_canvas.h"
#include "ui_image.h"
#include "ui_text.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace gfx {

float W = 1920.f, H = 1080.f;

struct Texture { dev::Tex *mem = nullptr; int w = 0, h = 0; };

namespace {
using Vertex = dev::Vertex;
bool s_ready = false, s_drawing = false, s_tall = false;
float s_scale = 1.f, s_ox = 0.f, s_oy = 0.f;
int s_pw = 1920, s_ph = 1080;
uint64_t s_frame = 0;
Texture *s_white = nullptr, *s_shadow = nullptr, *s_rim = nullptr;
std::vector<Rect> s_scissors;
std::vector<float> s_opacity_stack;
float s_opacity = 1.f;
struct Pending { Texture *t; uint64_t frame; };
std::vector<Pending> s_graveyard;

/* The phone's size, as last told (any thread); taken when a frame begins. */
struct Size { int w = 1920, h = 1080; float pt = 1, top = 0, left = 0, bottom = 0, right = 0; bool fresh = true; };
std::mutex s_size_lock;
Size s_size, s_now;

constexpr float kTallW = 780.f;   /* upright: the canvas is this wide */

void place_canvas()
{
    {
        std::lock_guard<std::mutex> g(s_size_lock);
        if (!s_size.fresh)
            return;
        s_size.fresh = false;
        s_now = s_size;
    }
    s_pw = std::max(1, s_now.w), s_ph = std::max(1, s_now.h);
    s_tall = s_ph > s_pw;
    if (s_tall) {
        W = kTallW;
        s_scale = s_pw / W;
        H = s_ph / s_scale;
        s_ox = s_oy = 0;
    } else {   /* the TV's canvas, whole, in the middle; what is past its edges is margin */
        W = 1920.f, H = 1080.f;
        s_scale = std::min(s_pw / W, s_ph / H);
        s_ox = (s_pw - W * s_scale) / 2;
        s_oy = (s_ph - H * s_scale) / 2;
    }
}

/* A screen's background covers the canvas: on a wider phone, the whole phone. */
Rect full_bleed(const Rect &r)
{
    if (r.x > 0.5f || r.x + r.w < W - 0.5f || (s_ox <= 0 && s_oy <= 0))
        return r;
    const float mx = s_ox / s_scale, my = s_oy / s_scale;
    Rect o = r;
    const float x0 = std::min(r.x, -mx), x1 = std::max(r.x + r.w, W + mx);
    o.x = x0, o.w = x1 - x0;
    if (r.y <= 0.5f && r.y > -my) { o.h += o.y + my; o.y = -my; }
    if (r.y + r.h >= H - 0.5f && r.y + r.h < H + my) o.h = H + my - o.y;
    return o;
}

uint32_t premul(uint32_t argb, float opacity = 1.f)
{
    const float a = ((argb >> 24) & 0xff) / 255.f * std::max(0.f, std::min(1.f, opacity)) * s_opacity;
    const uint32_t r = (uint32_t)(((argb >> 16) & 0xff) * a + 0.5f);
    const uint32_t g = (uint32_t)(((argb >> 8) & 0xff) * a + 0.5f);
    const uint32_t b = (uint32_t)((argb & 0xff) * a + 0.5f);
    const uint32_t A = (uint32_t)(a * 255.f + 0.5f);
    return r | (g << 8) | (b << 16) | (A << 24);
}

void free_texture_now(Texture *t)
{
    if (!t)
        return;
    dev::tex_free(t->mem);
    delete t;
}

void draw_mesh(const Vertex *v, int nv, const uint16_t *idx, int ni, const Texture *t, const Rect *clip, float radius)
{
    if (!s_ready || !s_drawing || nv <= 0 || ni <= 0 || nv > 64)
        return;
    if (!t)
        t = s_white;
    Vertex out[64];
    for (int i = 0; i < nv; i++) {
        out[i] = v[i];
        out[i].x = out[i].x * s_scale + s_ox;
        out[i].y = out[i].y * s_scale + s_oy;
    }
    float c[4] = {0, 0, 0, 0};
    if (clip && radius > 0) {
        c[0] = clip->x * s_scale + s_ox, c[1] = clip->y * s_scale + s_oy;
        c[2] = (clip->x + clip->w) * s_scale + s_ox, c[3] = (clip->y + clip->h) * s_scale + s_oy;
        radius = std::min(radius, std::min(clip->w, clip->h) / 2);
    }
    dev::draw(out, nv, idx, ni, t->mem, c, clip && radius > 0 ? radius * s_scale : 0.f);
}

const uint16_t kQuad[6] = {0, 1, 2, 2, 1, 3};

static bool s_mask_on;
static Rect s_mask_r;
static float s_mask_t, s_mask_b, s_mask_l, s_mask_rt;

static float ramp(float d, float len) { return len <= 0.f ? 1.f : d <= 0.f ? 0.f : d >= len ? 1.f : d / len; }

static float mask_at(float x, float y)
{
    return ramp(x - s_mask_r.x, s_mask_l) * ramp(s_mask_r.x + s_mask_r.w - x, s_mask_rt) *
           ramp(y - s_mask_r.y, s_mask_t) * ramp(s_mask_r.y + s_mask_r.h - y, s_mask_b);
}

static uint32_t scale_color(uint32_t c, float a)
{
    uint32_t out = 0;
    for (int sh = 0; sh < 32; sh += 8)
        out |= (uint32_t)std::lround(((c >> sh) & 0xff) * a) << sh;
    return out;
}

static uint32_t lerp_color(uint32_t a, uint32_t b, float t)
{
    uint32_t out = 0;
    for (int sh = 0; sh < 32; sh += 8) {
        const float x = (float)((a >> sh) & 0xff), y = (float)((b >> sh) & 0xff);
        out |= (uint32_t)std::lround(x + (y - x) * t) << sh;
    }
    return out;
}

void quad(const Rect &r, const Texture *t, float u0, float v0, float u1, float v1, uint32_t c_tl,
          uint32_t c_tr, uint32_t c_bl, uint32_t c_br, float radius)
{
    if (r.w <= 0 || r.h <= 0)
        return;
    if (s_mask_on) {
        /* Cut at the mask's ramps that cross r; the rounding keeps r as its shape. */
        float xs[6], ys[6];
        int nx = 0, ny = 0;
        const float bx[4] = {s_mask_r.x, s_mask_r.x + s_mask_l, s_mask_r.x + s_mask_r.w - s_mask_rt, s_mask_r.x + s_mask_r.w};
        const float by[4] = {s_mask_r.y, s_mask_r.y + s_mask_t, s_mask_r.y + s_mask_r.h - s_mask_b, s_mask_r.y + s_mask_r.h};
        xs[nx++] = r.x;
        for (float b : bx)
            if (b > r.x && b < r.x + r.w && b > xs[nx - 1])
                xs[nx++] = b;
        xs[nx++] = r.x + r.w;
        ys[ny++] = r.y;
        for (float b : by)
            if (b > r.y && b < r.y + r.h && b > ys[ny - 1])
                ys[ny++] = b;
        ys[ny++] = r.y + r.h;
        for (int j = 0; j + 1 < ny; j++)
            for (int i = 0; i + 1 < nx; i++) {
                Vertex v[4];
                for (int k = 0; k < 4; k++) {
                    const float x = xs[i + (k & 1)], y = ys[j + (k >> 1)];
                    const float fx = (x - r.x) / r.w, fy = (y - r.y) / r.h;
                    const uint32_t c = lerp_color(lerp_color(c_tl, c_tr, fx), lerp_color(c_bl, c_br, fx), fy);
                    v[k] = {x, y, scale_color(c, mask_at(x, y)), u0 + (u1 - u0) * fx, v0 + (v1 - v0) * fy};
                }
                draw_mesh(v, 4, kQuad, 6, t, &r, radius);
            }
        return;
    }
    const Vertex v[4] = {
        {r.x, r.y, c_tl, u0, v0},
        {r.x + r.w, r.y, c_tr, u1, v0},
        {r.x, r.y + r.h, c_bl, u0, v1},
        {r.x + r.w, r.y + r.h, c_br, u1, v1},
    };
    draw_mesh(v, 4, kQuad, 6, t, &r, radius);
}

Texture *make_shadow_texture()
{
    /* A 128x128 rounded box inset by 32 px, blurred: drawn as nine slices,
     * so one texture serves every card size. */
    ui_canvas c;
    if (ui_canvas_init(&c, 128, 128) != 0)
        return nullptr;
    ui_canvas_clear(&c);
    ui_fill_rrect(&c, 32, 32, 64, 64, 16, UI_BLACK);
    ui_image img;
    img.px = c.px;
    img.w = c.w;
    img.h = c.h;
    ui_image_blur(&img, 12);
    Texture *t = texture_from_pixels(img.px, img.w, img.h, img.w);
    ui_canvas_free(&c);
    return t;
}

Texture *make_rim_texture()
{
    const int n = 256;
    const float cx = n / 2.f, half = n / 2.f - 2.f, rad = 64.f;
    std::vector<uint32_t> px((size_t)n * n, 0);
    const float lx = -0.6f, ly = -0.8f;   /* toward the light */
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            /* Signed distance to the rounded box, and the outward normal there. */
            const float qx = std::fabs(x + 0.5f - cx) - (half - rad), qy = std::fabs(y + 0.5f - cx) - (half - rad);
            const float ox = std::max(qx, 0.f), oy = std::max(qy, 0.f);
            const float d = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - rad;
            const float line = std::max(0.f, 1.f - std::fabs(d + 0.8f) / 1.6f);
            if (line <= 0.f)
                continue;
            float nx = 0, ny = 0;
            if (ox > 0 || oy > 0) {
                const float l = std::sqrt(ox * ox + oy * oy);
                nx = ox / l;
                ny = oy / l;
            } else if (qx > qy) {
                nx = 1;
            } else {
                ny = 1;
            }
            nx *= (x + 0.5f < cx) ? -1.f : 1.f;
            ny *= (y + 0.5f < cx) ? -1.f : 1.f;
            const float lit = nx * lx + ny * ly;
            const float k = std::min(1.f, 0.28f + 0.72f * std::max(lit, 0.f) + 0.35f * std::max(-lit, 0.f));
            const uint32_t a = (uint32_t)(line * k * 255.f + 0.5f);
            px[(size_t)y * n + x] = (a << 24) | (a << 16) | (a << 8) | a;   /* premultiplied white */
        }
    return texture_from_pixels(px.data(), n, n, n);
}

} // namespace

bool init()
{
    if (s_ready)
        return true;
    if (!dev::init())
        return false;
    place_canvas();
    s_ready = true;
    const uint32_t white[4] = {0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu};
    s_white = texture_from_pixels(white, 2, 2, 2);
    s_shadow = make_shadow_texture();
    s_rim = make_rim_texture();
    return s_white != nullptr;
}

float scale() { return s_scale; }
bool tall() { return s_tall; }
float margin_x() { return s_ox / s_scale; }
float margin_y() { return s_oy / s_scale; }
float safe_top() { return s_now.top / s_scale; }
float safe_bottom() { return s_now.bottom / s_scale; }
Rect canvas() { return {-margin_x(), -margin_y(), W + 2 * margin_x(), H + 2 * margin_y()}; }
void to_canvas(float *x, float *y) { *x = (*x - s_ox) / s_scale; *y = (*y - s_oy) / s_scale; }
void sync_size() { place_canvas(); }

static void begin()
{
    s_frame++;
    place_canvas();
    s_drawing = dev::frame_begin(s_pw, s_ph);
    touch::begin_collect();
    s_scissors.clear();
    s_opacity_stack.clear();
    s_opacity = 1.f;
    if (s_drawing)
        dev::scissor(0, 0, s_pw, s_ph);
}
void begin_frame()
{
    begin();
    fill({0, 0, W, H}, 0xff000000u);
}
void begin_overlay() { begin(); }

void end_frame()
{
    if (s_drawing)
        dev::frame_end();
    s_drawing = false;
    touch::end_collect();
    auto it = std::remove_if(s_graveyard.begin(), s_graveyard.end(), [](const Pending &p) {
        if (s_frame - p.frame < 4)
            return false;
        free_texture_now(p.t);
        return true;
    });
    s_graveyard.erase(it, s_graveyard.end());
}
void end_overlay() { end_frame(); }

Texture *texture_from_pixels(const uint32_t *rgba, int w, int h, int stride_px)
{
    if (!rgba || w <= 0 || h <= 0 || w > 8192 || h > 8192)
        return nullptr;
    dev::Tex *m = dev::tex_create(rgba, w, h, stride_px);
    if (!m)
        return nullptr;
    Texture *t = new Texture;
    t->mem = m, t->w = w, t->h = h;
    return t;
}

Texture *texture_from_image(const ui_image *img)
{
    return img ? texture_from_pixels(img->px, img->w, img->h, img->w) : nullptr;
}

void texture_release(Texture *t)
{
    if (t)
        s_graveyard.push_back({t, s_frame});
}

void push_opacity(float a)
{
    s_opacity_stack.push_back(s_opacity);
    s_opacity *= std::max(0.f, std::min(1.f, a));
}

void pop_opacity()
{
    if (!s_opacity_stack.empty()) {
        s_opacity = s_opacity_stack.back();
        s_opacity_stack.pop_back();
    }
}

int texture_width(const Texture *t) { return t ? t->w : 0; }
int texture_height(const Texture *t) { return t ? t->h : 0; }

static void restore_scissor()
{
    if (!s_drawing)
        return;
    if (s_scissors.empty()) {
        dev::scissor(0, 0, s_pw, s_ph);
        return;
    }
    const Rect &c = s_scissors.back();
    const int x0 = std::max(0, (int)std::floor(c.x * s_scale + s_ox)), y0 = std::max(0, (int)std::floor(c.y * s_scale + s_oy));
    const int x1 = std::min(s_pw, (int)std::ceil((c.x + c.w) * s_scale + s_ox));
    const int y1 = std::min(s_ph, (int)std::ceil((c.y + c.h) * s_scale + s_oy));
    dev::scissor(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
}

void push_scissor(const Rect &r_in)
{
    /* A clip that stops only at the canvas's edges runs on to the phone's. */
    Rect c = r_in;
    if (c.x <= 0.5f && c.x > -margin_x()) c.w += c.x + margin_x(), c.x = -margin_x();
    if (c.x + c.w >= W - 0.5f && c.x + c.w < W + margin_x()) c.w = W + margin_x() - c.x;
    if (!s_scissors.empty()) {
        const Rect &p = s_scissors.back();
        const float x0 = std::max(c.x, p.x), y0 = std::max(c.y, p.y);
        const float x1 = std::min(c.x + c.w, p.x + p.w), y1 = std::min(c.y + c.h, p.y + p.h);
        c = {x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0)};
    }
    s_scissors.push_back(c);
    restore_scissor();
}

void pop_scissor()
{
    if (!s_scissors.empty())
        s_scissors.pop_back();
    restore_scissor();
}

bool scissor_now(Rect *r)
{
    if (s_scissors.empty())
        return false;
    *r = s_scissors.back();
    return true;
}

void fill(const Rect &r_in, uint32_t color, float radius)
{
    const Rect r = full_bleed(r_in);
    const uint32_t c = premul(color);
    quad(r, s_white, 0, 0, 1, 1, c, c, c, c, radius);
}

void fill_vgradient(const Rect &r_in, uint32_t top, uint32_t bottom, float radius)
{
    const Rect r = full_bleed(r_in);
    const uint32_t t = premul(top), b = premul(bottom);
    quad(r, s_white, 0, 0, 1, 1, t, t, b, b, radius);
}

void fill_hgradient(const Rect &r_in, uint32_t left, uint32_t right, float radius)
{
    const Rect r = full_bleed(r_in);
    const uint32_t l = premul(left), rr = premul(right);
    if (s_ox > 0 && r_in.w < W - 1) {   /* a scrim from the canvas's edge: on to the phone's */
        const float mx = s_ox / s_scale;
        if (std::fabs(r_in.x) < 0.5f)
            quad({-mx, r_in.y, mx, r_in.h}, s_white, 0, 0, 1, 1, l, l, l, l, 0);
        if (std::fabs(r_in.x + r_in.w - W) < 0.5f)
            quad({W, r_in.y, mx, r_in.h}, s_white, 0, 0, 1, 1, rr, rr, rr, rr, 0);
    }
    quad(r, s_white, 0, 0, 1, 1, l, rr, l, rr, radius);
}

void image(const Rect &r_in, const Texture *t, float opacity, float radius, bool cover)
{
    if (!t || opacity <= 0.f)
        return;
    const Rect r = full_bleed(r_in);
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    if (cover && t->w > 0 && t->h > 0) {
        const float ia = (float)t->w / (float)t->h, ra = r.w / r.h;
        if (ia > ra) {          /* wider: crop the sides */
            const float k = ra / ia;
            u0 = (1.f - k) * 0.5f;
            u1 = 1.f - u0;
        } else {                /* taller: crop top and bottom */
            const float k = ia / ra;
            v0 = (1.f - k) * 0.5f;
            v1 = 1.f - v0;
        }
    }
    const uint32_t c = premul(0xffffffffu, opacity);
    quad(r, t, u0, v0, u1, v1, c, c, c, c, radius);
}

void image_uv(const Rect &r, const Texture *t, float u0, float v0, float u1, float v1, float opacity, float radius)
{
    if (!t || opacity <= 0.f)
        return;
    const uint32_t c = premul(0xffffffffu, opacity);
    quad(r, t, u0, v0, u1, v1, c, c, c, c, radius);
}

static float s_light_x = -0.55f, s_light_y = -0.83f;

bool set_glass_light(float x, float y)
{
    const float l = std::sqrt(x * x + y * y);
    if (l < 1e-3f)
        return false;
    x /= l, y /= l;
    const bool moved = std::fabs(x - s_light_x) + std::fabs(y - s_light_y) > 0.02f;
    if (moved)
        s_light_x = x, s_light_y = y;
    return moved;
}

int backdrop_blur(const Rect &r, float radius, float sigma, float opacity, float lift)
{
    const float shown = opacity * s_opacity;
    if (shown <= 0.f || !s_drawing)
        return 0;
    const float s = s_scale;
    const int x0 = std::max(0, (int)std::floor(r.x * s + s_ox)), y0 = std::max(0, (int)std::floor(r.y * s + s_oy));
    const int x1 = std::min(s_pw, (int)std::ceil((r.x + r.w) * s + s_ox));
    const int y1 = std::min(s_ph, (int)std::ceil((r.y + r.h) * s + s_oy));
    int cx0 = x0, cy0 = y0, cx1 = x1, cy1 = y1;
    if (!s_scissors.empty()) {
        const Rect &c = s_scissors.back();
        const int sx = (int)std::floor(c.x * s + s_ox), sy = (int)std::floor(c.y * s + s_oy);
        cx0 = std::max(cx0, sx), cy0 = std::max(cy0, sy);
        cx1 = std::min(cx1, sx + (int)std::ceil(c.w * s)), cy1 = std::min(cy1, sy + (int)std::ceil(c.h * s));
    }
    if (cx1 <= cx0 || cy1 <= cy0)
        return 0;
    const int m = (int)std::ceil(30.f * s);
    const float half = std::max(1.f, std::min(r.w, r.h) / 2);
    const float bend = std::min(1.f, 32.f / half);
    const dev::Glass g = {
        {r.x * s + s_ox, r.y * s + s_oy, (r.x + r.w) * s + s_ox, (r.y + r.h) * s + s_oy},
        {radius * s, std::min(30.f, std::min(r.w, r.h) * 0.3f) * s, 1.f / s_pw, 1.f / s_ph},
        {s_light_x, s_light_y, 1.f, (1.f - 0.55f * lift) * bend},
        {1.3f, 1.05f, 0.07f, shown},
        {0.92f, 0.94f, 1.f, 0.05f},
        {lift, 0.28f * (1.f - lift), 0.f, 0.10f * (1.f - lift)},
    };
    const bool ok = dev::glass(std::max(0, x0 - m), std::max(0, y0 - m), std::min(s_pw, x1 + m), std::min(s_ph, y1 + m),
                               sigma * 0.3f * s, cx0, cy0, cx1 - cx0, cy1 - cy0, g);
    restore_scissor();
    return ok ? 2 : 0;
}

void push_fade_mask(const Rect &r, float top, float bottom, float left, float right)
{
    s_mask_on = top > 0 || bottom > 0 || left > 0 || right > 0;
    s_mask_r = r;
    s_mask_t = std::min(top, r.h / 2), s_mask_b = std::min(bottom, r.h / 2);
    s_mask_l = std::min(left, r.w / 2), s_mask_rt = std::min(right, r.w / 2);
}

void pop_fade_mask() { s_mask_on = false; }
bool fade_mask_active() { return s_mask_on; }
uint64_t frame_index() { return s_frame; }

void rim(const Rect &r, float radius, float opacity)
{
    if (!s_rim || opacity <= 0.f || r.w < 2 * radius || r.h < 2 * radius)
        return;
    /* Nine slices: the texture's 64-pixel corners drawn at the panel's radius. */
    const float xs[4] = {r.x, r.x + radius, r.x + r.w - radius, r.x + r.w};
    const float ys[4] = {r.y, r.y + radius, r.y + r.h - radius, r.y + r.h};
    const float us[4] = {0.f, 0.25f, 0.75f, 1.f};
    const uint32_t c = premul(0xffffffffu, opacity);
    Vertex v[16];
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++)
            v[j * 4 + i] = {xs[i], ys[j], c, us[i], us[j]};
    uint16_t idx[54];
    int n = 0;
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++) {
            if (i == 1 && j == 1)
                continue;   /* the middle is empty */
            const uint16_t a = (uint16_t)(j * 4 + i);
            const uint16_t q[6] = {a, (uint16_t)(a + 1), (uint16_t)(a + 4), (uint16_t)(a + 4),
                                   (uint16_t)(a + 1), (uint16_t)(a + 5)};
            std::memcpy(idx + n, q, sizeof q);
            n += 6;
        }
    draw_mesh(v, 16, idx, n, s_rim, nullptr, 0);
}

void shadow(const Rect &r, float radius, float blur, float opacity, float dy)
{
    if (!s_shadow || opacity <= 0.f)
        return;
    /* Nine slices of the shadow texture: corners fixed at `blur` px, edges stretched. */
    const float e = blur * 1.6f;
    const Rect o{r.x - e, r.y - e + dy, r.w + 2 * e, r.h + 2 * e};
    /* A side shorter than both corners (a 60 px note under a 40 px blur): the
     * corners meet in the middle, each cut short, instead of folding over each
     * other (that drew a dark band with a hard edge). */
    auto slices = [e](float from, float size, float *at, float *uv) {
        const float c = std::min(2 * e, size / 2);
        at[0] = from, at[1] = from + c, at[2] = from + size - c, at[3] = from + size;
        uv[0] = 0.f, uv[1] = 0.5f * c / (2 * e), uv[2] = 1.f - uv[1], uv[3] = 1.f;
    };
    float xs[4], ys[4], us[4], vs[4];
    slices(o.x, o.w, xs, us);
    slices(o.y, o.h, ys, vs);
    const uint32_t c = premul(0xff000000u, opacity);
    Vertex v[16];
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++)
            v[j * 4 + i] = {xs[i], ys[j], c, us[i], vs[j]};
    uint16_t idx[54];
    int n = 0;
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++) {
            const uint16_t a = (uint16_t)(j * 4 + i);
            const uint16_t q[6] = {a, (uint16_t)(a + 1), (uint16_t)(a + 4), (uint16_t)(a + 4),
                                   (uint16_t)(a + 1), (uint16_t)(a + 5)};
            std::memcpy(idx + n, q, sizeof q);
            n += 6;
        }
    (void)radius;
    draw_mesh(v, 16, idx, n, s_shadow, nullptr, 0);
}

/* ---- text ------------------------------------------------------------------------ */

namespace {

struct TextKey {
    std::string s;
    int weight, size10, maxw, lines, line_h10, scale100;
    bool operator==(const TextKey &o) const
    {
        return scale100 == o.scale100 && weight == o.weight && size10 == o.size10 && maxw == o.maxw && lines == o.lines &&
               line_h10 == o.line_h10 && s == o.s;
    }
};
struct TextKeyHash {
    size_t operator()(const TextKey &k) const
    {
        return std::hash<std::string>()(k.s) ^ ((size_t)k.weight << 1) ^ ((size_t)k.size10 << 4) ^
               ((size_t)k.maxw << 12) ^ ((size_t)k.lines << 24) ^ ((size_t)k.line_h10 << 32);
    }
};
struct TextEntry {
    Texture *tex = nullptr;
    float w = 0, h = 0;        /* logical size of the texture */
    float ascent = 0;          /* logical px from top to the first baseline */
    float advance = 0;         /* logical width of the text */
    uint64_t used = 0;
    uint64_t made = 0;         /* the frame it was rasterised */
};
std::unordered_map<TextKey, TextEntry, TextKeyHash> s_text;

ui_weight to_ui(Weight w)
{
    switch (w) {
    case Regular: return UI_REGULAR;
    case Medium: return UI_MEDIUM;
    case SemiBold: return UI_SEMIBOLD;
    default: return UI_BOLD;
    }
}

/* Text's raster scale: the panel's; in the PS VR2 room ~1.4 texels per eye
 * pixel (66 degrees over 1920 px at ~22 px a degree is 0.77 eye px a UI px),
 * where 2x the eye's pixels, filtered without mips, shimmered. */
static float text_k() { return s_scale; }   /* (the room's: whatever the TV's resolution) */

TextEntry &text_entry(const std::string &s, const TextStyle &st)
{
    const float tk = text_k();
    TextKey key{s, (int)st.weight, (int)(st.size * 10), (int)st.max_w, st.max_lines, (int)(st.line_h * 10),
                (int)(tk * 100)};
    auto it = s_text.find(key);
    if (it != s_text.end()) {
        /* No texture (the pool was full): rasterised again now and then, not every frame. */
        if (it->second.tex || s_frame - it->second.made < 30) {
            it->second.used = s_frame;
            return it->second;
        }
        s_text.erase(it);
    }
    TextEntry e;
    e.used = e.made = s_frame;
    /* Rasterised at panel resolution: 2x on a 4K panel (less in the room). */
    const float k = tk;
    const ui_weight w = to_ui(st.weight);
    const float size = st.size * k;
    float asc = 0, desc = 0;
    ui_text_metrics(w, size, &asc, &desc);
    const float pad = 2 * k;
    int cw, ch, lines = 1;
    float clip = 0;   /* one line: the width it is shortened to (0: as it is) */
    const float line_h = (st.line_h > 0 ? st.line_h : st.size * 1.4f) * k;
    /* A texture is at most 8192 px wide (texture_from_pixels): a longer line ends
     * in an ellipsis there, as at max_w, rather than vanishing. */
    const float cap = 8192 - 2 * pad - 1;
    const float max_w = st.max_w > 0 ? std::min(st.max_w * k, cap) : 0;
    if (st.max_lines > 1 && st.max_w > 0) {
        lines = ui_text_draw_wrapped(nullptr, w, size, 0, asc, max_w, line_h, st.max_lines, 0, s.c_str());
        cw = (int)std::ceil(max_w + 2 * pad);
        ch = (int)std::ceil(asc + desc + (lines - 1) * line_h + 2 * pad);
        e.advance = max_w / k;
    } else {
        float tw = ui_text_width(w, size, s.c_str());
        clip = max_w > 0 ? max_w : tw > cap ? cap : 0;
        if (clip > 0)
            tw = std::min(tw, clip);
        cw = (int)std::ceil(tw + 2 * pad);
        ch = (int)std::ceil(asc + desc + 2 * pad);
        e.advance = tw / k;
    }
    ui_canvas c;
    if (cw > 0 && ch > 0 && ui_canvas_init(&c, cw, ch) == 0) {
        ui_canvas_clear(&c);
        if (st.max_lines > 1 && st.max_w > 0)
            ui_text_draw_wrapped(&c, w, size, pad, pad + asc, max_w, line_h, st.max_lines, UI_WHITE, s.c_str());
        else
            ui_text_draw(&c, w, size, pad, pad + asc, UI_WHITE, s.c_str(), clip);
        e.tex = texture_from_pixels(c.px, cw, ch, cw);
        ui_canvas_free(&c);
    }
    e.w = cw / k;
    e.h = ch / k;
    e.ascent = (pad + asc) / k;
    return s_text.emplace(std::move(key), e).first->second;
}

} // namespace

float text_width(const std::string &s, const TextStyle &st_in)
{
    const TextStyle st = st_in;
    return s.empty() ? 0.f : text_entry(s, st).advance;
}

float text(float x, float baseline, const std::string &s, const TextStyle &st_in, uint32_t color, int align)
{
    const TextStyle st = st_in;
    if (s.empty())
        return 0;
    TextEntry &e = text_entry(s, st);
    if (!e.tex)
        return e.advance;
    /* The raster carries 2 logical px of padding on every side. */
    const float left = (align == 1 ? x - e.advance * 0.5f : align == 2 ? x - e.advance : x) - 2.f;
    const Rect r{left, baseline - e.ascent, e.w, e.h};
    const uint32_t c = premul(color);
    quad(r, e.tex, 0, 0, 1, 1, c, c, c, c, 0);
    return e.advance;
}

size_t text_cache_size() { return s_text.size(); }

void collect()
{
    /* Text not drawn for ~10 s goes; past 1500 the least recently drawn go too,
     * never what this frame drew. */
    for (auto it = s_text.begin(); it != s_text.end();) {
        if (s_frame - it->second.used > 600) {
            texture_release(it->second.tex);
            it = s_text.erase(it);
        } else {
            ++it;
        }
    }
    if (s_text.size() <= 1500)
        return;
    std::vector<std::pair<uint64_t, decltype(s_text)::iterator>> old;
    for (auto it = s_text.begin(); it != s_text.end(); ++it)
        if (it->second.used != s_frame)
            old.emplace_back(it->second.used, it);
    std::sort(old.begin(), old.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    for (auto &o : old) {
        if (s_text.size() <= 1500)
            break;
        texture_release(o.second->second.tex);
        s_text.erase(o.second);
    }
}

} // namespace gfx

extern "C" void port_resize(int w, int h, float pt, float top, float left, float bottom, float right)
{
    std::lock_guard<std::mutex> g(gfx::s_size_lock);
    gfx::s_size = {w, h, pt, top, left, bottom, right, true};
}
