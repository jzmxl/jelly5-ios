/* PS VR2 is the PS5's: never here. */
#pragma once
#include <stdint.h>
static inline int jelly5_vr_active(void) { return 0; }
static inline void jelly5_vr_set_stereo(int) {}
static inline int jelly5_vr_seen(void) { return 0; }
