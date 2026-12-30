/* What Jelly5's screens still ask of the PS5's display, answered for a phone. */
#pragma once
static inline int evo_agc_runtime_supports_120hz(void) { return 0; }
static inline int evo_agc_runtime_is_120hz(void) { return 0; }
static inline int evo_agc_runtime_set_120hz(int) { return 0; }
static inline void evo_agc_upscale_set_mode(int) {}
static inline void evo_agc_vr_set_ambilight(int) {}
static inline void evo_agc_vr_set_softness(int) {}
static inline void evo_agc_vr_set_curved(int) {}
static inline void evo_agc_vr_set_film_size(float) {}
static inline void evo_agc_vr_set_projection(int) {}
static inline void evo_agc_vr_set_swap(int) {}
#ifdef __cplusplus
static inline void evo_agc_vr_get_format(int *p, int *s, int *w) { *p = *s = *w = 0; }
#endif
