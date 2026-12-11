#include "ps3_kbm.h"

#include <io/kb.h>
#include <io/mouse.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// USB HID raw scancodes (KB_CODETYPE_RAW)
#define HID_A          0x04
#define HID_C          0x06
#define HID_D          0x07
#define HID_E          0x08
#define HID_F          0x09
#define HID_G          0x0A
#define HID_H          0x0B
#define HID_Q          0x14
#define HID_R          0x15
#define HID_S          0x16
#define HID_V          0x19
#define HID_W          0x1A
#define HID_ENTER      0x28
#define HID_ESC        0x29
#define HID_BACKSPACE  0x2A
#define HID_TAB        0x2B
#define HID_SPACE      0x2C
#define HID_F2         0x3B
#define HID_F3         0x3C
#define HID_PAGEUP     0x4B
#define HID_PAGEDOWN   0x4E
#define HID_RIGHT      0x4F
#define HID_LEFT       0x50
#define HID_DOWN       0x51
#define HID_UP         0x52
#define HID_KP_ENTER   0x58
#define HID_KP_1       0x59
#define HID_KP_2       0x5A
#define HID_KP_3       0x5B
#define HID_KP_4       0x5C
#define HID_KP_5       0x5D
#define HID_KP_6       0x5E
#define HID_KP_7       0x5F
#define HID_KP_8       0x60
#define HID_KP_9       0x61
#define HID_KP_0       0x62

static bool g_inited = false;
static bool g_kb_connected = false;
static bool g_mouse_connected = false;

static bool g_keys[256];
static char g_cheat_buf[64];
static int  g_cheat_head = 0;
static int  g_cheat_tail = 0;

static bool g_mod_shift = false;
static bool g_mod_ctrl = false;
static bool g_mod_alt = false;

static u8    g_mouse_buttons = 0;
static int   g_mouse_dx = 0;
static int   g_mouse_dy = 0;
static int   g_mouse_wheel = 0;
static float g_smooth_dx = 0.0f;
static float g_smooth_dy = 0.0f;
static float g_aim_smooth_dx = 0.0f;
static float g_aim_smooth_dy = 0.0f;

// Smooth hold timers for mouse-wheel sniper zoom
static int  g_zoom_in_frames = 0;
static int  g_zoom_out_frames = 0;

// Prevent Enter/Space used in Pause Menu from triggering vehicle exit/jump on resume
static bool g_enter_menu_lock = false;
static bool g_space_menu_lock = false;

// F2 = Manual Vehicle Mode override, F3 = PC Standard (Free-Aim + 360 TPP Mouse) toggle
static bool g_car_mode = false;
static bool g_tpp_cam = true;

// Sensitivity defaults (scaled live by Pause Menu 3rd & 1st Person Sensitivity)
static float g_tpp_sens = 3.0f;
static float g_menu_sens_mult = 1.0f;
static float g_aim_sens_mult = 1.0f;
static float g_dz_l = 0.30f;
static float g_dz_r = 0.30f;
static float g_mouse_sens = 12.0f;
static int   g_deadzone_boost = 75;
static bool  g_invert_y = false;

static void
load_config(const char *config_dir)
{
	if (!config_dir || !config_dir[0])
		return;

	char path[256];
	snprintf(path, sizeof(path), "%s/kbm.ini", config_dir);

	FILE *fp = fopen(path, "r");
	if (!fp)
		return;

	char line[128];
	while (fgets(line, sizeof(line), fp)) {
		char *eq = strchr(line, '=');
		if (!eq)
			continue;
		*eq = '\0';
		char *key = line;
		char *val = eq + 1;
		while (*key && isspace((unsigned char)*key)) key++;
		while (*val && isspace((unsigned char)*val)) val++;

		if (strncmp(key, "tpp_sens", 8) == 0) {
			float s = (float)atof(val);
			if (s >= 0.2f && s <= 20.0f)
				g_tpp_sens = s;
		} else if (strncmp(key, "sensitivity", 11) == 0) {
			float s = (float)atof(val);
			if (s >= 0.2f && s <= 20.0f)
				g_mouse_sens = s;
		} else if (strncmp(key, "deadzone_boost", 14) == 0) {
			int d = atoi(val);
			if (d >= 0 && d <= 90)
				g_deadzone_boost = d;
		} else if (strncmp(key, "invert_y", 8) == 0) {
			g_invert_y = (atoi(val) != 0);
		}
	}
	fclose(fp);
}

static u8
clamp_axis(int v)
{
	if (v < 0) return 0;
	if (v > 255) return 255;
	return (u8)v;
}

static int
mouse_to_stick_offset(int delta)
{
	if (delta == 0)
		return 0;
	int sign = (delta > 0) ? 1 : -1;
	int mag = (delta > 0) ? delta : -delta;
	int scaled = g_deadzone_boost + (int)(mag * g_mouse_sens * g_menu_sens_mult);
	if (scaled > 127)
		scaled = 127;
	return sign * scaled;
}

// Smooth proportional stick output for Sniper / M4 / Ruger / RPG / Camera aim
static int
mouse_to_aim_stick(float delta, float dz)
{
	if (delta > -0.15f && delta < 0.15f)
		return 0;
	int sign = (delta > 0.0f) ? 1 : -1;
	float mag = (delta > 0.0f) ? delta : -delta;
	int dz_clear = (int)(dz * 127.0f) + 6;
	if (dz_clear < 12) dz_clear = 12;
	if (dz_clear > 95) dz_clear = 95;
	int scaled = dz_clear + (int)(mag * 5.0f * g_aim_sens_mult);
	if (scaled > 127)
		scaled = 127;
	return sign * scaled;
}

void
ps3_kbm_init(const char *config_dir)
{
	if (g_inited)
		return;

	memset(g_keys, 0, sizeof(g_keys));
	g_cheat_head = g_cheat_tail = 0;
	g_mod_shift = g_mod_ctrl = g_mod_alt = false;
	g_mouse_buttons = 0;
	g_mouse_dx = g_mouse_dy = g_mouse_wheel = 0;
	g_smooth_dx = g_smooth_dy = 0.0f;
	g_aim_smooth_dx = g_aim_smooth_dy = 0.0f;
	g_zoom_in_frames = g_zoom_out_frames = 0;
	g_enter_menu_lock = g_space_menu_lock = false;
	g_kb_connected = false;
	g_mouse_connected = false;
	g_car_mode = false;
	g_tpp_cam = true;
	g_menu_sens_mult = 1.0f;
	g_aim_sens_mult = 1.0f;
	g_dz_l = 0.30f;
	g_dz_r = 0.30f;

	load_config(config_dir);

	ioKbInit(1);
	ioMouseInit(1);
	g_inited = true;
}

void
ps3_kbm_shutdown(void)
{
	if (!g_inited)
		return;

	ioMouseEnd();
	ioKbEnd();
	g_inited = false;
	g_kb_connected = false;
	g_mouse_connected = false;
}

void
ps3_kbm_poll(void)
{
	if (!g_inited)
		return;

	// ---- Keyboard (drain all queued packets so cheat typing never drops keys) ----
	KbInfo kb_info;
	memset(&kb_info, 0, sizeof(kb_info));
	if (ioKbGetInfo(&kb_info) == 0) {
		if (kb_info.status[0] == 1) {
			if (!g_kb_connected) {
				g_kb_connected = true;
				ioKbClearBuf(0);
				ioKbSetCodeType(0, KB_CODETYPE_RAW);
				ioKbSetReadMode(0, KB_RMODE_PACKET);
				memset(g_keys, 0, sizeof(g_keys));
			}

			for (int p = 0; p < 8; p++) {
				KbData kb_data;
				memset(&kb_data, 0, sizeof(kb_data));
				if (ioKbRead(0, &kb_data) != 0 || kb_data.nb_keycode == 0)
					break;

				bool cur_keys[256];
				memset(cur_keys, 0, sizeof(cur_keys));

				g_mod_shift = (kb_data.mkey._KbMkeyU._KbMkeyS.l_shift != 0) ||
				              (kb_data.mkey._KbMkeyU._KbMkeyS.r_shift != 0);
				g_mod_ctrl  = (kb_data.mkey._KbMkeyU._KbMkeyS.l_ctrl != 0) ||
				              (kb_data.mkey._KbMkeyU._KbMkeyS.r_ctrl != 0);
				g_mod_alt   = (kb_data.mkey._KbMkeyU._KbMkeyS.l_alt != 0);

				for (int i = 0; i < kb_data.nb_keycode; i++) {
					u16 code = kb_data.keycode[i] & 0xFF;
					if (code > 0 && code < 256)
						cur_keys[code] = true;
				}

				// Capture newly pressed A-Z keys per packet for PC cheats
				for (int code = 0x04; code <= 0x1D; code++) {
					if (cur_keys[code] && !g_keys[code]) {
						int next = (g_cheat_head + 1) & 63;
						if (next != g_cheat_tail) {
							g_cheat_buf[g_cheat_head] = (char)('A' + (code - 0x04));
							g_cheat_head = next;
						}
					}
				}

				// Edge-detect F2 (Manual Vehicle Mode) and F3 (PC Standard + TPP Cam)
				if (cur_keys[HID_F2] && !g_keys[HID_F2])
					g_car_mode = !g_car_mode;
				if (cur_keys[HID_F3] && !g_keys[HID_F3])
					g_tpp_cam = !g_tpp_cam;

				memcpy(g_keys, cur_keys, sizeof(g_keys));
			}
		} else if (g_kb_connected) {
			g_kb_connected = false;
			memset(g_keys, 0, sizeof(g_keys));
			g_mod_shift = g_mod_ctrl = g_mod_alt = false;
		}
	}

	// ---- Mouse (drain buffered packets for responsive aim) ----
	g_mouse_dx = 0;
	g_mouse_dy = 0;
	g_mouse_wheel = 0;

	mouseInfo m_info;
	memset(&m_info, 0, sizeof(m_info));
	if (ioMouseGetInfo(&m_info) == 0) {
		if (m_info.status[0] == 1) {
			if (!g_mouse_connected) {
				g_mouse_connected = true;
				ioMouseClearBuf(0);
				g_mouse_buttons = 0;
				g_smooth_dx = g_smooth_dy = 0.0f;
				g_aim_smooth_dx = g_aim_smooth_dy = 0.0f;
			}

			for (int p = 0; p < 12; p++) {
				mouseData m_data;
				memset(&m_data, 0, sizeof(m_data));
				if (ioMouseGetData(0, &m_data) != 0 || m_data.update == 0)
					break;
				g_mouse_buttons = m_data.buttons;
				g_mouse_dx += (int)m_data.x_axis;
				g_mouse_dy += (int)m_data.y_axis;
				g_mouse_wheel += (int)m_data.wheel;
			}
		} else if (g_mouse_connected) {
			g_mouse_connected = false;
			g_mouse_buttons = 0;
			g_smooth_dx = g_smooth_dy = 0.0f;
			g_aim_smooth_dx = g_aim_smooth_dy = 0.0f;
		}
	}

	// Smooth mouse deltas for precision Sniper / 1st-Person aiming
	g_aim_smooth_dx = (float)g_mouse_dx * 0.75f + g_aim_smooth_dx * 0.25f;
	g_aim_smooth_dy = (float)g_mouse_dy * 0.75f + g_aim_smooth_dy * 0.25f;
	if (g_mouse_dx == 0 && g_aim_smooth_dx > -0.15f && g_aim_smooth_dx < 0.15f)
		g_aim_smooth_dx = 0.0f;
	if (g_mouse_dy == 0 && g_aim_smooth_dy > -0.15f && g_aim_smooth_dy < 0.15f)
		g_aim_smooth_dy = 0.0f;
}

void
ps3_kbm_apply_to_pad(padData *pad, bool in_vehicle, bool in_menu, bool in_1st_aim, bool allow_rmb_aim)
{
	if (!g_inited || !pad)
		return;

	bool lmb = (g_mouse_buttons & 0x01) != 0;
	bool rmb = (g_mouse_buttons & 0x02) != 0;
	bool mmb = (g_mouse_buttons & 0x04) != 0;
	bool enter_down = g_keys[HID_ENTER] || g_keys[HID_KP_ENTER];

	if (!enter_down)
		g_enter_menu_lock = false;
	if (!g_keys[HID_SPACE])
		g_space_menu_lock = false;

	// ---- Pause / Main Menu Controls ----
	if (in_menu) {
		g_zoom_in_frames = 0;
		g_zoom_out_frames = 0;

		if (g_keys[HID_UP] || g_keys[HID_W])    { pad->BTN_UP = 1;    pad->PRE_UP = 255; }
		if (g_keys[HID_DOWN] || g_keys[HID_S])  { pad->BTN_DOWN = 1;  pad->PRE_DOWN = 255; }
		if (g_keys[HID_LEFT] || g_keys[HID_A])  { pad->BTN_LEFT = 1;  pad->PRE_LEFT = 255; }
		if (g_keys[HID_RIGHT] || g_keys[HID_D]) { pad->BTN_RIGHT = 1; pad->PRE_RIGHT = 255; }

		// Confirm / Select: Enter, Numpad Enter, Space, or Left Click -> Cross
		if (enter_down || g_keys[HID_SPACE] || lmb) {
			pad->BTN_CROSS = 1;
			pad->PRE_CROSS = 255;
			if (enter_down) g_enter_menu_lock = true;
			if (g_keys[HID_SPACE]) g_space_menu_lock = true;
		}

		// Go Back: Backspace or Right Click -> Triangle
		if (g_keys[HID_BACKSPACE] || rmb) {
			pad->BTN_TRIANGLE = 1;
			pad->PRE_TRIANGLE = 255;
		}

		if (g_keys[HID_ESC]) {
			pad->BTN_START = 1;
		}
		return;
	}

	// ---- Sniper / M4 / Ruger / RPG / Camera 1st-Person Scope Controls ----
	if (in_1st_aim) {
		int sx = mouse_to_aim_stick(g_aim_smooth_dx, g_dz_l);
		float aim_dy = g_invert_y ? -g_aim_smooth_dy : g_aim_smooth_dy;
		int sy = mouse_to_aim_stick(aim_dy, g_dz_l);

		if (sx != 0) pad->ANA_L_H = clamp_axis(128 + sx);
		if (sy != 0) pad->ANA_L_V = clamp_axis(128 + sy);

		// Mouse Wheel Zoom In / Out with 10-frame smooth hold
		if (g_mouse_wheel > 0) {
			g_zoom_in_frames = 10;
			g_zoom_out_frames = 0;
		} else if (g_mouse_wheel < 0) {
			g_zoom_out_frames = 10;
			g_zoom_in_frames = 0;
		}

		bool zoom_in = g_keys[HID_E] || g_keys[HID_PAGEUP];
		bool zoom_out = g_keys[HID_Q] || g_keys[HID_PAGEDOWN];

		if (g_zoom_in_frames > 0) {
			g_zoom_in_frames--;
			zoom_in = true;
		}
		if (g_zoom_out_frames > 0) {
			g_zoom_out_frames--;
			zoom_out = true;
		}

		if (zoom_in) {
			pad->BTN_SQUARE = 1;
			pad->PRE_SQUARE = 255;
		}
		if (zoom_out) {
			pad->BTN_CROSS = 1;
			pad->PRE_CROSS = 255;
		}

		if (lmb || g_mod_ctrl) {
			pad->BTN_CIRCLE = 1;
			pad->PRE_CIRCLE = 255;
		}
		if (rmb) {
			pad->BTN_R1 = 1;
			pad->PRE_R1 = 255;
		}
		if (g_keys[HID_ESC]) {
			pad->BTN_START = 1;
		}

		if (g_keys[HID_UP])    { pad->BTN_UP = 1;    pad->PRE_UP = 255; }
		if (g_keys[HID_DOWN])  { pad->BTN_DOWN = 1;  pad->PRE_DOWN = 255; }
		if (g_keys[HID_LEFT])  { pad->BTN_LEFT = 1;  pad->PRE_LEFT = 255; }
		if (g_keys[HID_RIGHT]) { pad->BTN_RIGHT = 1; pad->PRE_RIGHT = 255; }
		return;
	}

	g_zoom_in_frames = 0;
	g_zoom_out_frames = 0;

	bool driving = in_vehicle || g_car_mode;

	// ---- Normal On-Foot / Vehicle / Helicopter Left Stick: WASD + Numpad Pitch ----
	int lx = 0;
	int ly = 0;
	if (g_keys[HID_A]) lx -= 127;
	if (g_keys[HID_D]) lx += 127;

	if (!driving) {
		if (g_keys[HID_W]) ly -= 127;
		if (g_keys[HID_S]) ly += 127;
	} else {
		// Helicopter / RC Heli / Plane / Bike lean: Num 9/8 = Forward, Num 6/2/5 = Back
		if (g_keys[HID_KP_9] || g_keys[HID_KP_8]) ly -= 127;
		if (g_keys[HID_KP_6] || g_keys[HID_KP_2] || g_keys[HID_KP_5]) ly += 127;
	}

	if (lx != 0) pad->ANA_L_H = clamp_axis(128 + lx);
	if (ly != 0) pad->ANA_L_V = clamp_axis(128 + ly);

	// ---- Right Stick fallback (only when PC TPP Cam is toggled OFF via F3) ----
	if (!g_tpp_cam) {
		if (g_mouse_dx != 0) {
			pad->ANA_R_H = clamp_axis(128 + mouse_to_stick_offset(g_mouse_dx));
		}
		if (g_mouse_dy != 0) {
			int dy = g_invert_y ? -g_mouse_dy : g_mouse_dy;
			pad->ANA_R_V = clamp_axis(128 + mouse_to_stick_offset(dy));
		}
	}

	// ---- Buttons (merge with DualShock 3 so controller stays active) ----

	// Cross: Sprint on foot (Left/Right Shift) / Accelerate or Ascend in vehicle
	if (g_mod_shift || (driving && g_keys[HID_W])) {
		pad->BTN_CROSS = 1;
		pad->PRE_CROSS = 255;
	}

	// Square: Jump on foot / Brake-Reverse or Descend in vehicle
	if ((!driving && g_keys[HID_SPACE] && !g_space_menu_lock) || (driving && g_keys[HID_S])) {
		pad->BTN_SQUARE = 1;
		pad->PRE_SQUARE = 255;
	}

	// Circle: Fire / Attack / Drop RC Heli Bomb
	if (lmb || g_mod_ctrl || (driving && g_keys[HID_KP_0])) {
		pad->BTN_CIRCLE = 1;
		pad->PRE_CIRCLE = 255;
	}

	// Triangle: Enter / Exit vehicle
	if (g_keys[HID_F] || (enter_down && !g_enter_menu_lock)) {
		pad->BTN_TRIANGLE = 1;
		pad->PRE_TRIANGLE = 255;
	}

	// R1: 1st-Person Scope Aim (Sniper/M4/Ruger/RPG/Camera) or Handbrake in car
	// (Not triggered on Pistol/Shotgun/SMG in PC mode so white circle stays pure free-aim)
	if ((rmb && (allow_rmb_aim || !g_tpp_cam)) || (driving && g_keys[HID_SPACE] && !g_space_menu_lock)) {
		pad->BTN_R1 = 1;
		pad->PRE_R1 = 255;
	}

	// L1: Action / Radio / Mission trigger
	if (g_keys[HID_TAB] || g_keys[HID_R]) {
		pad->BTN_L1 = 1;
		pad->PRE_L1 = 255;
	}

	// L2 / R2: Previous / Next weapon (Q/E or Mouse Wheel) + Heli Yaw (Num 1 / Num 3)
	if (g_keys[HID_Q] || g_mouse_wheel < 0 || (driving && g_keys[HID_KP_1])) {
		pad->BTN_L2 = 1;
		pad->PRE_L2 = 255;
	}
	if (g_keys[HID_E] || g_mouse_wheel > 0 || (driving && g_keys[HID_KP_3])) {
		pad->BTN_R2 = 1;
		pad->PRE_R2 = 255;
	}

	// L3: Crouch / Horn
	if (g_keys[HID_C] || g_keys[HID_H]) {
		pad->BTN_L3 = 1;
	}

	// R3: Look behind / Sub-mission
	if (mmb || g_keys[HID_G]) {
		pad->BTN_R3 = 1;
	}

	// Start / Select
	if (g_keys[HID_ESC]) {
		pad->BTN_START = 1;
	}
	if (g_keys[HID_V]) {
		pad->BTN_SELECT = 1;
	}

	// D-Pad: Arrow keys
	if (g_keys[HID_UP])    { pad->BTN_UP = 1;    pad->PRE_UP = 255; }
	if (g_keys[HID_DOWN])  { pad->BTN_DOWN = 1;  pad->PRE_DOWN = 255; }
	if (g_keys[HID_LEFT])  { pad->BTN_LEFT = 1;  pad->PRE_LEFT = 255; }
	if (g_keys[HID_RIGHT]) { pad->BTN_RIGHT = 1; pad->PRE_RIGHT = 255; }
}

char
ps3_kbm_pop_cheat_char(void)
{
	if (g_cheat_head == g_cheat_tail)
		return 0;
	char c = g_cheat_buf[g_cheat_tail];
	g_cheat_tail = (g_cheat_tail + 1) & 63;
	return c;
}

void
ps3_kbm_set_menu_sens(float mult)
{
	if (mult < 0.2f) mult = 0.2f;
	if (mult > 3.0f) mult = 3.0f;
	g_menu_sens_mult = mult;
}

void
ps3_kbm_set_aim_sens(float mult)
{
	if (mult < 0.2f) mult = 0.2f;
	if (mult > 3.0f) mult = 3.0f;
	g_aim_sens_mult = mult;
}

void
ps3_kbm_set_deadzone_l(float dz)
{
	if (dz < 0.05f) dz = 0.05f;
	if (dz > 0.70f) dz = 0.70f;
	g_dz_l = dz;
}

void
ps3_kbm_set_deadzone_r(float dz)
{
	if (dz < 0.05f) dz = 0.05f;
	if (dz > 0.70f) dz = 0.70f;
	g_dz_r = dz;
}

unsigned char
ps3_kbm_get_mouse_buttons(void)
{
	return g_mouse_buttons;
}

bool
ps3_kbm_get_tpp_mouse(float *out_dx, float *out_dy)
{
	if (!g_inited || !g_tpp_cam)
		return false;

	bool aiming = (g_mouse_buttons & 0x02) != 0;
	float scale = g_tpp_sens * (aiming ? g_aim_sens_mult : g_menu_sens_mult);
	float raw_x = (float)g_mouse_dx * scale;
	float raw_y = (float)(g_invert_y ? -g_mouse_dy : g_mouse_dy) * scale;

	// Light smoothing to remove 125Hz USB polling jitter
	g_smooth_dx = raw_x * 0.75f + g_smooth_dx * 0.25f;
	g_smooth_dy = raw_y * 0.75f + g_smooth_dy * 0.25f;
	if (g_mouse_dx == 0 && g_smooth_dx > -0.15f && g_smooth_dx < 0.15f) g_smooth_dx = 0.0f;
	if (g_mouse_dy == 0 && g_smooth_dy > -0.15f && g_smooth_dy < 0.15f) g_smooth_dy = 0.0f;

	if (out_dx) *out_dx = g_smooth_dx;
	if (out_dy) *out_dy = g_smooth_dy;
	return true;
}
