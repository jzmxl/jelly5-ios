/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The GPU under gfx.h: textured triangles with a rounded clip, and the liquid
 * glass pane. device_metal.mm on the iPhone, device_gl.cpp in the test harness.
 * Coordinates are target pixels, y down; colours premultiplied. */
#pragma once
#include <cstdint>

namespace dev {
struct Tex;
struct Vertex { float x, y; uint32_t rgba; float u, v; };
/* The same 24 floats as the glass shader's constants (app/shaders/liquid_glass.pipe). */
struct Glass { float rect[4], shape[4], light[4], tone[4], tint[4], more[4]; };

bool init();
Tex *tex_create(const uint32_t *rgba, int w, int h, int stride_px);
void tex_free(Tex *t);
/* False when there is nothing to draw into (the app is in the background). */
bool frame_begin(int w, int h);
void frame_end();
void scissor(int x, int y, int w, int h);
/* clip: x0 y0 x1 y1 of the rounded box; radius 0: none. */
void draw(const Vertex *v, int nv, const uint16_t *idx, int ni, const Tex *t, const float *clip, float radius);
/* What is drawn so far under (x0,y0)-(x1,y1), blurred, then the pane over it
 * inside the scissor (sx, sy, sw, sh). */
bool glass(int x0, int y0, int x1, int y1, float sigma, int sx, int sy, int sw, int sh, const Glass &g);
}
