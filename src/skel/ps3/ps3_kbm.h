#ifndef PS3_KBM_H
#define PS3_KBM_H

#include <io/pad.h>

#ifdef __cplusplus
extern "C" {
void ps3_kbm_init(const char *config_dir = 0);
void ps3_kbm_shutdown(void);
void ps3_kbm_poll(void);
void ps3_kbm_apply_to_pad(padData *pad, bool in_vehicle = false);
}
#else
#include <stdbool.h>
void ps3_kbm_init(const char *config_dir);
void ps3_kbm_shutdown(void);
void ps3_kbm_poll(void);
void ps3_kbm_apply_to_pad(padData *pad, bool in_vehicle);
#endif

#endif
