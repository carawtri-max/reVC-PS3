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
#define HID_P          0x13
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
#define HID_LBRACKET   0x2F
#define HID_RBRACKET   0x30
#define HID_KP_MINUS   0x56
#define HID_KP_PLUS    0x57
#define HID_1          0x1E
#define HID_2          0x1F
#define HID_3          0x20
#define HID_4          0x21
#define HID_5          0x22
#define HID_6          0x23
#define HID_7          0x24
#define HID_8          0x25
#define HID_9          0x26
#define HID_0          0x27
#define HID_F2         0x3B
#define HID_F3         0x3C
#define HID_F4         0x3D
#define HID_PAGEUP     0x4B
#define HID_PAGEDOWN   0x4E
#define HID_RIGHT      0x4F
#define HID_LEFT       0x50
#define HID_DOWN       0x51
#define HID_UP         0x52
#define HID_NUMLOCK    0x53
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
static bool g_mod_ralt = false;
static bool g_hybrid_numpad = false;

static u8   g_mouse_buttons = 0;
static int  g_mouse_dx = 0;
static int  g_mouse_dy = 0;
static int  g_mouse_wheel = 0;

// Smooth hold timers for mouse-wheel sniper zoom
static int  g_zoom_in_frames = 0;
static int  g_zoom_out_frames = 0;

// Prevent Enter/Space used in Pause Menu from triggering vehicle exit/jump on resume
static bool g_enter_menu_lock = false;
static bool g_space_menu_lock = false;

// F2 = Manual Vehicle Mode override, F3 = PC Standard Mouse-Look toggle
static bool g_car_mode = false;
static bool g_tpp_cam = true;

// Optional kbm.ini settings
static float g_menu_sens_mult = 0.28f;
static float g_aim_sens_mult = 0.55f;
static float g_dz_l = 0.30f;
static float g_dz_r = 0.30f;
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

		if (strncmp(key, "invert_y", 8) == 0) {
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
	g_zoom_in_frames = g_zoom_out_frames = 0;
	g_enter_menu_lock = g_space_menu_lock = false;
	g_kb_connected = false;
	g_mouse_connected = false;
	g_car_mode = false;
	g_tpp_cam = true;
	g_menu_sens_mult = 0.28f;
	g_aim_sens_mult = 0.55f;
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
				g_mod_ralt  = (kb_data.mkey._KbMkeyU._KbMkeyS.r_alt != 0);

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

				// Edge-detect F2 (Manual Vehicle Mode) and F3 (PC Mouse-Look toggle)
				if (cur_keys[HID_F2] && !g_keys[HID_F2])
					g_car_mode = !g_car_mode;
				if (cur_keys[HID_F3] && !g_keys[HID_F3])
					g_tpp_cam = !g_tpp_cam;
				if ((cur_keys[HID_KP_MINUS] && !g_keys[HID_KP_MINUS]) ||
				    (cur_keys[HID_LBRACKET] && !g_keys[HID_LBRACKET])) {
					g_menu_sens_mult -= 0.04f;
					if (g_menu_sens_mult < 0.06f) g_menu_sens_mult = 0.06f;
				}
				if ((cur_keys[HID_KP_PLUS] && !g_keys[HID_KP_PLUS]) ||
				    (cur_keys[HID_RBRACKET] && !g_keys[HID_RBRACKET])) {
					g_menu_sens_mult += 0.04f;
					if (g_menu_sens_mult > 1.50f) g_menu_sens_mult = 1.50f;
				}
				if ((cur_keys[HID_NUMLOCK] && !g_keys[HID_NUMLOCK]) ||
				    (cur_keys[HID_F4] && !g_keys[HID_F4]))
					g_hybrid_numpad = !g_hybrid_numpad;

				memcpy(g_keys, cur_keys, sizeof(g_keys));
			}
		} else if (g_kb_connected) {
			g_kb_connected = false;
			memset(g_keys, 0, sizeof(g_keys));
			g_mod_shift = g_mod_ctrl = g_mod_alt = g_mod_ralt = false;
		}
	}

	// ---- Raw 1:1 USB Mouse (drain all buffered packets, zero smoothing/filtering) ----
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
			}

			for (int p = 0; p < 16; p++) {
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
		}
	}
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
		if (enter_down || g_keys[HID_SPACE]) {
			pad->BTN_CROSS = 1;
			pad->PRE_CROSS = 255;
			if (enter_down) g_enter_menu_lock = true;
			if (g_keys[HID_SPACE]) g_space_menu_lock = true;
		}

		// Go Back: Backspace or Right Click -> Triangle
		if (g_keys[HID_BACKSPACE]) {
			pad->BTN_TRIANGLE = 1;
			pad->PRE_TRIANGLE = 255;
		}

		if (g_keys[HID_ESC]) {
			pad->BTN_START = 1;
		}
		return;
	}

	// ---- 1st-Person Scope Controls (Aim comes directly from raw NewMouseControllerState) ----
	if (in_1st_aim) {
		if (g_mouse_wheel > 0) {
			g_zoom_in_frames = 10;
			g_zoom_out_frames = 0;
		} else if (g_mouse_wheel < 0) {
			g_zoom_out_frames = 10;
			g_zoom_in_frames = 0;
		}

		bool use_top_num = g_hybrid_numpad || g_mod_ralt;
		bool np9 = g_keys[HID_KP_9] || (use_top_num && g_keys[HID_9]);
		bool np3 = g_keys[HID_KP_3] || (use_top_num && g_keys[HID_3]);
		bool zoom_in = g_keys[HID_E] || g_keys[HID_PAGEUP] || np9;
		bool zoom_out = g_keys[HID_Q] || g_keys[HID_PAGEDOWN] || np3;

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

	// ---- Unified Numpad 0-9 (Physical KP 0-9 always active + Top-Row 0-9 via NumLock/F4/RAlt) ----
	bool use_top_num = g_hybrid_numpad || g_mod_ralt;
	bool np[10];
	np[0] = g_keys[HID_KP_0] || (use_top_num && g_keys[HID_0]);
	np[1] = g_keys[HID_KP_1] || (use_top_num && g_keys[HID_1]);
	np[2] = g_keys[HID_KP_2] || (use_top_num && g_keys[HID_2]);
	np[3] = g_keys[HID_KP_3] || (use_top_num && g_keys[HID_3]);
	np[4] = g_keys[HID_KP_4] || (use_top_num && g_keys[HID_4]);
	np[5] = g_keys[HID_KP_5] || (use_top_num && g_keys[HID_5]);
	np[6] = g_keys[HID_KP_6] || (use_top_num && g_keys[HID_6]);
	np[7] = g_keys[HID_KP_7] || (use_top_num && g_keys[HID_7]);
	np[8] = g_keys[HID_KP_8] || (use_top_num && g_keys[HID_8]);
	np[9] = g_keys[HID_KP_9] || (use_top_num && g_keys[HID_9]);

	// ---- Left Stick: WASD + Helicopter/Plane/Bike Numpad Pitch ----
	int lx = 0;
	int ly = 0;
	if (g_keys[HID_A]) lx -= 127;
	if (g_keys[HID_D]) lx += 127;

	if (!driving) {
		if (g_keys[HID_W]) ly -= 127;
		if (g_keys[HID_S]) ly += 127;
	} else {
		// Helicopter / RC Heli / Plane / Bike lean: Num 9/8 = Forward, Num 6/2 = Back
		if (np[9] || np[8]) ly -= 127;
		if (np[6] || np[2]) ly += 127;
	}

	if (lx != 0) pad->ANA_L_H = clamp_axis(128 + lx);
	if (ly != 0) pad->ANA_L_V = clamp_axis(128 + ly);

	// Right Stick in vehicle: Rhino Tank Turret & Firetruck Cannon (Num 4/6/8/2)
	if (driving) {
		int rx = 0, ry = 0;
		if (np[4]) rx -= 127;
		if (np[6]) rx += 127;
		if (np[8] || np[9]) ry -= 127;
		if (np[2]) ry += 127;
		if (rx != 0) pad->ANA_R_H = clamp_axis(128 + rx);
		if (ry != 0) pad->ANA_R_V = clamp_axis(128 + ry);
	}

	// ---- Buttons (merge with DualShock 3 so controller stays active) ----

	// Cross: Sprint on foot (Shift) / Accelerate or Ascend in vehicle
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
	if (lmb || g_mod_ctrl || np[0]) {
		pad->BTN_CIRCLE = 1;
		pad->PRE_CIRCLE = 255;
	}

	// Triangle: Enter / Exit vehicle
	if (g_keys[HID_F] || (enter_down && !g_enter_menu_lock)) {
		pad->BTN_TRIANGLE = 1;
		pad->PRE_TRIANGLE = 255;
	}

	// R1: 1st-Person Scope Aim (Sniper/M4/Ruger/M60/RPG/Camera) or Handbrake in car
	if ((rmb && (allow_rmb_aim || !g_tpp_cam)) || (driving && g_keys[HID_SPACE] && !g_space_menu_lock)) {
		pad->BTN_R1 = 1;
		pad->PRE_R1 = 255;
	}

	// L1: Action / Radio / Mission trigger
	if (g_keys[HID_TAB] || g_keys[HID_R] || (driving && (np[7] || g_mouse_wheel != 0))) {
		pad->BTN_L1 = 1;
		pad->PRE_L1 = 255;
	}

	// L2 / R2: Previous / Next weapon (Q/E or Mouse Wheel) + Heli Yaw (Num 1 / Num 3)
	if (g_keys[HID_Q] || g_mouse_wheel < 0 || np[1] || (!driving && (np[4] || np[7]))) {
		pad->BTN_L2 = 1;
		pad->PRE_L2 = 255;
	}
	if (g_keys[HID_E] || g_mouse_wheel > 0 || np[3] || (!driving && np[9])) {
		pad->BTN_R2 = 1;
		pad->PRE_R2 = 255;
	}

	// L3: Crouch / Horn
	if (g_keys[HID_C] || g_keys[HID_H]) {
		pad->BTN_L3 = 1;
	}

	// R3: Look behind / Sub-mission
	if (mmb || g_keys[HID_G] || np[5]) {
		pad->BTN_R3 = 1;
	}

	// Start / Select
	if (g_keys[HID_ESC] || g_keys[HID_P]) {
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
ps3_kbm_is_hid_down(unsigned char hid_code)
{
	if (!g_inited || !g_kb_connected)
		return false;
	return g_keys[hid_code];
}

bool
ps3_kbm_is_mouse_connected(void)
{
	return g_inited && g_mouse_connected && g_tpp_cam;
}

void
ps3_kbm_get_raw_mouse(int *out_dx, int *out_dy, int *out_wheel, unsigned char *out_buttons)
{
	if (out_dx) *out_dx = g_mouse_dx;
	if (out_dy) *out_dy = g_invert_y ? -g_mouse_dy : g_mouse_dy;
	if (out_wheel) *out_wheel = g_mouse_wheel;
	if (out_buttons) *out_buttons = g_mouse_buttons;
}

float
ps3_kbm_get_mouse_sens(bool in_1st_aim)
{
	return in_1st_aim ? (g_menu_sens_mult * g_aim_sens_mult) : g_menu_sens_mult;
}
