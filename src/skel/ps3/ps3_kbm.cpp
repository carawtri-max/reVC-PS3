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
#define HID_TAB        0x2B
#define HID_SPACE      0x2C
#define HID_F2         0x3B
#define HID_F3         0x3C
#define HID_RIGHT      0x4F
#define HID_LEFT       0x50
#define HID_DOWN       0x51
#define HID_UP         0x52

static bool g_inited = false;
static bool g_kb_connected = false;
static bool g_mouse_connected = false;

static bool g_keys[256];
static bool g_prev_keys[256];
static char g_cheat_buf[32];
static int  g_cheat_head = 0;
static int  g_cheat_tail = 0;

static bool g_mod_shift = false;
static bool g_mod_ctrl = false;
static bool g_mod_alt = false;

static u8  g_mouse_buttons = 0;
static int g_mouse_dx = 0;
static int g_mouse_dy = 0;
static int g_mouse_wheel = 0;

// F2 = Driving Mode toggle, F3 = PC 360-degree TPP Camera toggle (ON by default)
static bool g_car_mode = false;
static bool g_f2_prev = false;
static bool g_tpp_cam = true;
static bool g_f3_prev = false;

// Sensitivity defaults (overridden by kbm.ini if present)
static float g_tpp_sens = 2.5f;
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
	int scaled = g_deadzone_boost + (int)(mag * g_mouse_sens);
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
	memset(g_prev_keys, 0, sizeof(g_prev_keys));
	g_cheat_head = g_cheat_tail = 0;
	g_mod_shift = g_mod_ctrl = g_mod_alt = false;
	g_mouse_buttons = 0;
	g_mouse_dx = g_mouse_dy = g_mouse_wheel = 0;
	g_kb_connected = false;
	g_mouse_connected = false;
	g_car_mode = false;
	g_f2_prev = false;
	g_tpp_cam = true;
	g_f3_prev = false;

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

	// ---- Keyboard ----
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

			KbData kb_data;
			memset(&kb_data, 0, sizeof(kb_data));
			if (ioKbRead(0, &kb_data) == 0 && kb_data.nb_keycode > 0) {
				memset(g_keys, 0, sizeof(g_keys));
				g_mod_shift = (kb_data.mkey._KbMkeyU._KbMkeyS.l_shift != 0) ||
				              (kb_data.mkey._KbMkeyU._KbMkeyS.r_shift != 0);
				g_mod_ctrl  = (kb_data.mkey._KbMkeyU._KbMkeyS.l_ctrl != 0) ||
				              (kb_data.mkey._KbMkeyU._KbMkeyS.r_ctrl != 0);
				g_mod_alt   = (kb_data.mkey._KbMkeyU._KbMkeyS.l_alt != 0);

				for (int i = 0; i < kb_data.nb_keycode; i++) {
					u16 code = kb_data.keycode[i];
					if (code > 0 && code < 256)
						g_keys[code] = true;
				}
			}
		} else if (g_kb_connected) {
			g_kb_connected = false;
			memset(g_keys, 0, sizeof(g_keys));
			g_mod_shift = g_mod_ctrl = g_mod_alt = false;
		}
	}

	// Capture newly pressed A-Z keys for PC cheat codes
	for (int code = 0x04; code <= 0x1D; code++) {
		if (g_keys[code] && !g_prev_keys[code]) {
			int next = (g_cheat_head + 1) & 31;
			if (next != g_cheat_tail) {
				g_cheat_buf[g_cheat_head] = (char)('A' + (code - 0x04));
				g_cheat_head = next;
			}
		}
	}
	memcpy(g_prev_keys, g_keys, sizeof(g_prev_keys));

	// Edge-detect F2 (Vehicle Mode) and F3 (PC TPP Mouse Cam)
	bool f2_now = g_keys[HID_F2];
	if (f2_now && !g_f2_prev)
		g_car_mode = !g_car_mode;
	g_f2_prev = f2_now;

	bool f3_now = g_keys[HID_F3];
	if (f3_now && !g_f3_prev)
		g_tpp_cam = !g_tpp_cam;
	g_f3_prev = f3_now;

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
			}

			for (int p = 0; p < 8; p++) {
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
ps3_kbm_apply_to_pad(padData *pad, bool in_vehicle)
{
	if (!g_inited || !pad)
		return;

	bool driving = in_vehicle || g_car_mode;

	// ---- Left Stick: WASD ----
	int lx = 0;
	int ly = 0;
	if (g_keys[HID_A]) lx -= 127;
	if (g_keys[HID_D]) lx += 127;

	if (!driving) {
		if (g_keys[HID_W]) ly -= 127;
		if (g_keys[HID_S]) ly += 127;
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
	bool lmb = (g_mouse_buttons & 0x01) != 0;
	bool rmb = (g_mouse_buttons & 0x02) != 0;
	bool mmb = (g_mouse_buttons & 0x04) != 0;

	// Cross: Sprint on foot (Left/Right Shift) / Accelerate in car
	if (g_mod_shift || (driving && g_keys[HID_W])) {
		pad->BTN_CROSS = 1;
		pad->PRE_CROSS = 255;
	}

	// Square: Jump on foot / Brake-Reverse in car
	if ((!driving && g_keys[HID_SPACE]) || (driving && g_keys[HID_S])) {
		pad->BTN_SQUARE = 1;
		pad->PRE_SQUARE = 255;
	}

	// Circle: Fire / Attack
	if (lmb || g_mod_ctrl) {
		pad->BTN_CIRCLE = 1;
		pad->PRE_CIRCLE = 255;
	}

	// Triangle: Enter / Exit vehicle
	if (g_keys[HID_F] || g_keys[HID_ENTER]) {
		pad->BTN_TRIANGLE = 1;
		pad->PRE_TRIANGLE = 255;
	}

	// R1: Aim / Handbrake in car
	if (rmb || (driving && g_keys[HID_SPACE])) {
		pad->BTN_R1 = 1;
		pad->PRE_R1 = 255;
	}

	// L1: Action / Radio / Mission trigger
	if (g_keys[HID_TAB] || g_keys[HID_R]) {
		pad->BTN_L1 = 1;
		pad->PRE_L1 = 255;
	}

	// L2 / R2: Previous / Next weapon (Q/E or Mouse Wheel)
	if (g_keys[HID_Q] || g_mouse_wheel < 0) {
		pad->BTN_L2 = 1;
		pad->PRE_L2 = 255;
	}
	if (g_keys[HID_E] || g_mouse_wheel > 0) {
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

	// D-Pad: Arrow keys (for menus)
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
	g_cheat_tail = (g_cheat_tail + 1) & 31;
	return c;
}

bool
ps3_kbm_get_tpp_mouse(float *out_dx, float *out_dy)
{
	if (!g_inited || !g_tpp_cam)
		return false;

	if (out_dx) *out_dx = (float)g_mouse_dx * g_tpp_sens;
	if (out_dy) *out_dy = (float)(g_invert_y ? -g_mouse_dy : g_mouse_dy) * g_tpp_sens;
	return true;
}
