/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "ui_canvas.h"
#ifdef __cplusplus
extern "C"
#endif
/* A picture as the phone decodes it: premultiplied, fitted into max_w x max_h. 0: done. */
int port_image_decode(const uint8_t *data, size_t size, int max_w, int max_h, ui_image *out);
