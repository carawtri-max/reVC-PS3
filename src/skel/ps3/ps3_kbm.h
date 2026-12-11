#pragma once

#include <stdbool.h>
#include <io/pad.h>

#ifdef __cplusplus
extern "C" {
#endif

void ps3_kbm_init(const char *config_dir);
void ps3_kbm_shutdown(void);
void ps3_kbm_poll(void);
void ps3_kbm_apply_to_pad(padData *pad, bool in_vehicle, bool in_menu, bool in_1st_aim, bool allow_rmb_aim);
char ps3_kbm_pop_cheat_char(void);
bool ps3_kbm_get_tpp_mouse(float *out_dx, float *out_dy);
void ps3_kbm_set_menu_sens(float mult);
void ps3_kbm_set_aim_sens(float mult);
void ps3_kbm_set_deadzone_l(float dz);
void ps3_kbm_set_deadzone_r(float dz);
unsigned char ps3_kbm_get_mouse_buttons(void);

#ifdef __cplusplus
}
#endif
