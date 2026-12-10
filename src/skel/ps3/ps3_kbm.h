#pragma once

#include <stdbool.h>
#include <io/pad.h>

#ifdef __cplusplus
extern "C" {
#endif

void ps3_kbm_init(const char *config_dir);
void ps3_kbm_shutdown(void);
void ps3_kbm_poll(void);
void ps3_kbm_apply_to_pad(padData *pad, bool in_vehicle);

#ifdef __cplusplus
}
#endif
