/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later
 * What the app asks of the phone, and what the phone tells the app. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* ---- the phone's side (ios/ or port/host), called by the app ---- */
const char *port_assets_dir(void);                 /* holds fonts/ and brand/ */
void port_notify(const char *text);                /* a short note over the app */
void port_keyboard_show(int kind, const char *title, const char *initial);   /* ime::Kind */
void port_keyboard_hide(void);
void port_open_url(const char *url);               /* a trailer, in the browser or YouTube */
const char *port_language(void);                   /* "en-GB" */
const char *port_device_id(void);                  /* stays the same between starts */
const char *port_device_name(void);
void port_player_active(int on, int video);        /* keep the screen on, the picture's layer up */
void *port_video_layer(void);                      /* for libmpv's wid; NULL: no picture */
/* A font file for a script Inter lacks: "ja" "ko" "zh" "th"; malloc'd or NULL. */
uint8_t *port_system_font(const char *script, int bold, size_t *size);
/* GET into a malloc'd buffer (NULL: failed). */
uint8_t *port_fetch(const char *url, size_t *len, int timeout_s, size_t max);
/* What plays, for the lock screen: position < 0: nothing. */
void port_now_playing(const char *title, const char *artist, const char *cover_url, double position,
                      double duration, int paused);

/* ---- the app's side, called by the phone (any thread) ---- */
void port_resize(int w, int h, float px_per_pt, float top, float left, float bottom, float right);   /* px */
void port_set_active(int on);                      /* 0: in the background, no drawing */
int port_is_active(void);
void port_redraw(void);                            /* something outside changed: draw once */
int port_take_redraw(void);
void port_video_resized(void);                    /* the picture's layer has a new size */
void port_touch(int phase, float x, float y);      /* 0 down 1 move 2 up 3 cancel; px */
void port_button(uint32_t button, int down);       /* a paired controller, NUVIO_BTN_* */
void port_keyboard_text(const char *text, int done);   /* done: 1 accepted, 2 cancelled */
void jelly5_app_main(void);                        /* never returns */
#ifdef __cplusplus
}
#endif
