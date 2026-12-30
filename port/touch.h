/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Fingers on a TV interface. While a screen draws, it says what can be touched:
 *   zone(r, focus)   a tap on r focuses it and presses the button (Cross); a long
 *                    press focuses it and presses Options
 *   pan(...)         a drag along an axis inside r belongs to this key
 *   cover(r)         nothing drawn before is touched through r (a sheet)
 * Everything is in logical pixels, on the app's own thread. */
#pragma once
#include "gfx/gfx.h"
#include "nuvio_input.h"
#include <functional>

namespace touch {

enum class Axis { X, Y };
enum Pan { None, Dragging, Released };

/* The last thing the viewer used was a finger (not a controller): no focus is shown. */
bool on();
void set_on(bool v);
/* Where the finger last came down (logical px). */
float down_x();
/* A finger is down, or a drag has not been taken yet: keep drawing. */
bool busy();

/* long_button 0: a long press does nothing. */
void zone(const gfx::Rect &r, std::function<void()> focus, uint32_t button = NUVIO_BTN_CROSS,
          uint32_t long_button = NUVIO_BTN_OPTIONS);
void cover(const gfx::Rect &r);
void cover_all();
/* This frame's movement for key (delta: logical px the finger went; velocity px/s). */
Pan pan(const void *key, const gfx::Rect &r, Axis axis, float *delta, float *velocity);
/* A drag that sets a place, not a distance (the player's bar): where the finger is. */
Pan slide(const void *key, const gfx::Rect &r, float *x);

/* A list that follows the finger and glides on: pos in logical px, 0..max. */
struct Scroller {
    float pos = 0, vel = 0, goal = -1;
    bool held = false;
    /* Registers the drag over r and moves; true while it moves. */
    bool step(const gfx::Rect &r, Axis axis, float max, float dt);
    void to(float p) { goal = p; vel = 0; }
    void snap(float p) { pos = p; goal = -1; vel = 0; }
};
/* A list the TV moves by whole cards or rows (value eases to an index): the finger
 * drags value, and letting go picks the index it glides to. True when index changed. */
bool drag_index(const void *key, const gfx::Rect &r, Axis axis, float *value, float unit, int *index, int count);

/* The frame about to be drawn collects anew (gfx begins it). */
void begin_collect();
void end_collect();
/* Whatever was drawn no longer holds (its screen may be gone). */
void clear();
/* Takes the finger's events: runs a tapped zone's focus, and gives its button. */
uint32_t poll();
}
