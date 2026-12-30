#pragma once
#include "evo_boot_log.h"
#ifdef JELLY5_LOG
#define evo_bt(...) evo_boot_log(__VA_ARGS__)
#else
#define evo_bt(...) ((void)0)
#endif
