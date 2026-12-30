#pragma once
#ifdef __cplusplus
extern "C" {
#endif
void evo_boot_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static inline void evo_boot_log_flush(void) {}
#ifdef __cplusplus
}
#endif
