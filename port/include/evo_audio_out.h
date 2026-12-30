#pragma once
/* The player's sound settings (player_port.cpp). */
#ifdef __cplusplus
extern "C" {
#endif
void evo_audio_set_gain(float g);
void evo_audio_set_night(int on);
void evo_audio_set_speed(float s);
float evo_audio_speed(void);
static inline int jelly5_bs_active(void) { return 0; }
static inline void jelly5_bs_set_allowed(int) {}
#ifdef __cplusplus
}
#endif
