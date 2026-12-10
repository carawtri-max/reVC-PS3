// ps3_kbm.cpp
// Drop-in USB Keyboard & Mouse driver (PSL1GHT) for stingziz0u's PS3 GTA ports:
//   - reVC-PS3  (GTA Vice City)
//   - re3-PS3   (GTA III)
//   - reLCS-PS3 (GTA Liberty City Stories)
//
// Uses PSL1GHT's <io/kb.h> and <io/mouse.h> (linked via -lio, already in ps3/Makefile).

#include "ps3_kbm.h"

#include <io/kb.h>
#include <io/mouse.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#if PS3_KBM_ENABLE_NATIVE
#include "common.h"
#include "Pad.h"
#include "skeleton.h"
#endif

// =============================================================================
// USB HID Usage IDs (Keyboard/Keypad Page 0x07) returned by KB_CODETYPE_RAW
// =============================================================================
enum HidKey : uint8_t {
    HID_A          = 0x04,
    HID_B          = 0x05,
    HID_C          = 0x06,
    HID_D          = 0x07,
    HID_E          = 0x08,
    HID_F          = 0x09,
    HID_G          = 0x0A,
    HID_H          = 0x0B,
    HID_I          = 0x0C,
    HID_J          = 0x0D,
    HID_K          = 0x0E,
    HID_L          = 0x0F,
    HID_M          = 0x10,
    HID_N          = 0x11,
    HID_O          = 0x12,
    HID_P          = 0x13,
    HID_Q          = 0x14,
    HID_R          = 0x15,
    HID_S          = 0x16,
    HID_T          = 0x17,
    HID_U          = 0x18,
    HID_V          = 0x19,
    HID_W          = 0x1A,
    HID_X          = 0x1B,
    HID_Y          = 0x1C,
    HID_Z          = 0x1D,

    HID_1          = 0x1E,
    HID_2          = 0x1F,
    HID_3          = 0x20,
    HID_4          = 0x21,
    HID_5          = 0x22,
    HID_6          = 0x23,
    HID_7          = 0x24,
    HID_8          = 0x25,
    HID_9          = 0x26,
    HID_0          = 0x27,

    HID_ENTER      = 0x28,
    HID_ESC        = 0x29,
    HID_BACKSPACE  = 0x2A,
    HID_TAB        = 0x2B,
    HID_SPACE      = 0x2C,
    HID_MINUS      = 0x2D,
    HID_EQUAL      = 0x2E,

    HID_F1         = 0x3A,
    HID_F2         = 0x3B,
    HID_F3         = 0x3C,
    HID_F4         = 0x3D,
    HID_F5         = 0x3E,
    HID_F6         = 0x3F,
    HID_F7         = 0x40,
    HID_F8         = 0x41,
    HID_F9         = 0x42,
    HID_F10        = 0x43,
    HID_F11        = 0x44,
    HID_F12        = 0x45,

    HID_RIGHT      = 0x4F,
    HID_LEFT       = 0x50,
    HID_DOWN       = 0x51,
    HID_UP         = 0x52,

    // Synthetic slots for modifier keys (from KbMkey bitfield)
    HID_LCTRL      = 0xE0,
    HID_LSHIFT     = 0xE1,
    HID_LALT       = 0xE2,
    HID_LGUI       = 0xE3,
    HID_RCTRL      = 0xE4,
    HID_RSHIFT     = 0xE5,
    HID_RALT       = 0xE6,
    HID_RGUI       = 0xE7
};

// =============================================================================
// Internal State
// =============================================================================
static bool g_initialized = false;
static bool g_kb_connected = false;
static bool g_mouse_connected = false;

static uint8_t g_keys_curr[256];
static uint8_t g_keys_prev[256];

static uint8_t g_mouse_buttons = 0;      // Bit 0: LMB, Bit 1: RMB, Bit 2: MMB
static int     g_mouse_dx = 0;           // Accumulated relative X for this frame
static int     g_mouse_dy = 0;           // Accumulated relative Y for this frame
static int     g_mouse_wheel = 0;        // Accumulated scroll wheel for this frame
static float   g_smooth_dx = 0.0f;
static float   g_smooth_dy = 0.0f;

static Ps3KbmConfig g_cfg = {
    true,   // enabled
    4.5f,   // mouse_sens_x
    4.5f,   // mouse_sens_y
    false,  // invert_y
    true,   // mouse_smooth
    0.35f   // smooth_factor
};

// =============================================================================
// Helpers
// =============================================================================
static int clamp_int(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void load_kbm_ini(const char *usrdir_path) {
    if (!usrdir_path || !usrdir_path[0]) return;

    char path[512];
    snprintf(path, sizeof(path), "%s/kbm.ini", usrdir_path);

    FILE *f = fopen(path, "r");
    if (!f) return;

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        // Strip comments & whitespace
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == '\0' || *p == '#' || *p == ';' || *p == '[') continue;

        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';

        char *key = p;
        char *val = eq + 1;

        // Trim trailing whitespace on key
        char *kend = eq - 1;
        while (kend > key && isspace((unsigned char)*kend)) *kend-- = '\0';
        // Trim leading whitespace on val
        while (*val && isspace((unsigned char)*val)) val++;

        if (strcmp(key, "enabled") == 0) {
            g_cfg.enabled = (atoi(val) != 0);
        } else if (strcmp(key, "mouse_sens_x") == 0) {
            float v = (float)atof(val);
            if (v >= 0.2f && v <= 30.0f) g_cfg.mouse_sens_x = v;
        } else if (strcmp(key, "mouse_sens_y") == 0) {
            float v = (float)atof(val);
            if (v >= 0.2f && v <= 30.0f) g_cfg.mouse_sens_y = v;
        } else if (strcmp(key, "invert_y") == 0) {
            g_cfg.invert_y = (atoi(val) != 0);
        } else if (strcmp(key, "mouse_smooth") == 0) {
            g_cfg.mouse_smooth = (atoi(val) != 0);
        } else if (strcmp(key, "smooth_factor") == 0) {
            float v = (float)atof(val);
            if (v >= 0.0f && v <= 0.85f) g_cfg.smooth_factor = v;
        }
    }

    fclose(f);
}

// =============================================================================
// Lifecycle
// =============================================================================
void ps3_kbm_init(const char *usrdir_path) {
    if (g_initialized) return;

    memset(g_keys_curr, 0, sizeof(g_keys_curr));
    memset(g_keys_prev, 0, sizeof(g_keys_prev));
    g_mouse_buttons = 0;
    g_mouse_dx = 0;
    g_mouse_dy = 0;
    g_mouse_wheel = 0;
    g_smooth_dx = 0.0f;
    g_smooth_dy = 0.0f;

    load_kbm_ini(usrdir_path);

    ioKbInit(1);
    ioMouseInit(1);

    g_kb_connected = false;
    g_mouse_connected = false;
    g_initialized = true;
}

void ps3_kbm_shutdown(void) {
    if (!g_initialized) return;

    ioMouseEnd();
    ioKbEnd();

    g_kb_connected = false;
    g_mouse_connected = false;
    g_initialized = false;
}

// =============================================================================
// Hardware Polling (PSL1GHT libio)
// =============================================================================
static void poll_keyboard(void) {
    KbInfo kbinfo;
    memset(&kbinfo, 0, sizeof(kbinfo));
    if (ioKbGetInfo(&kbinfo) != 0) return;

    bool connected = (kbinfo.status[0] == 1);
    if (connected && !g_kb_connected) {
        g_kb_connected = true;
        ioKbClearBuf(0);
        ioKbSetCodeType(0, KB_CODETYPE_RAW);
        ioKbSetReadMode(0, KB_RMODE_INPUTCHAR);
        memset(g_keys_curr, 0, sizeof(g_keys_curr));
    } else if (!connected && g_kb_connected) {
        g_kb_connected = false;
        memset(g_keys_curr, 0, sizeof(g_keys_curr));
        return;
    }

    if (!g_kb_connected) return;

    // Drain queued keyboard packets; the latest packet reflects currently held keys.
    KbData kbdata;
    for (int iter = 0; iter < 16; iter++) {
        memset(&kbdata, 0, sizeof(kbdata));
        if (ioKbRead(0, &kbdata) != 0 || kbdata.nb_keycode == 0) {
            break;
        }

        memset(g_keys_curr, 0, sizeof(g_keys_curr));

        // Modifiers
        g_keys_curr[HID_LCTRL]  = kbdata.mkey._KbMkeyU._KbMkeyS.l_ctrl  ? 1 : 0;
        g_keys_curr[HID_LSHIFT] = kbdata.mkey._KbMkeyU._KbMkeyS.l_shift ? 1 : 0;
        g_keys_curr[HID_LALT]   = kbdata.mkey._KbMkeyU._KbMkeyS.l_alt   ? 1 : 0;
        g_keys_curr[HID_LGUI]   = kbdata.mkey._KbMkeyU._KbMkeyS.l_win   ? 1 : 0;
        g_keys_curr[HID_RCTRL]  = kbdata.mkey._KbMkeyU._KbMkeyS.r_ctrl  ? 1 : 0;
        g_keys_curr[HID_RSHIFT] = kbdata.mkey._KbMkeyU._KbMkeyS.r_shift ? 1 : 0;
        g_keys_curr[HID_RALT]   = kbdata.mkey._KbMkeyU._KbMkeyS.r_alt   ? 1 : 0;
        g_keys_curr[HID_RGUI]   = kbdata.mkey._KbMkeyU._KbMkeyS.r_win   ? 1 : 0;

        // Standard keys (keycode[0] == 0 means all non-modifier keys released)
        if (kbdata.keycode[0] != 0) {
            int count = kbdata.nb_keycode;
            if (count > MAX_KEYCODES) count = MAX_KEYCODES;
            for (int i = 0; i < count; i++) {
                uint16_t raw = kbdata.keycode[i];
                uint8_t sc = (uint8_t)(raw & 0xFF);
                if (sc != 0) {
                    g_keys_curr[sc] = 1;
                }
            }
        }
    }
}

static void poll_mouse(void) {
    g_mouse_dx = 0;
    g_mouse_dy = 0;
    g_mouse_wheel = 0;

    mouseInfo minfo;
    memset(&minfo, 0, sizeof(minfo));
    if (ioMouseGetInfo(&minfo) != 0) return;

    bool connected = (minfo.status[0] == 1);
    if (connected && !g_mouse_connected) {
        g_mouse_connected = true;
        g_mouse_buttons = 0;
        g_smooth_dx = 0.0f;
        g_smooth_dy = 0.0f;
        ioMouseClearBuf(0);
    } else if (!connected && g_mouse_connected) {
        g_mouse_connected = false;
        g_mouse_buttons = 0;
        g_smooth_dx = 0.0f;
        g_smooth_dy = 0.0f;
        return;
    }

    if (!g_mouse_connected) return;

    // Accumulate all pending mouse packets for this frame so fast flicks aren't lost.
    mouseData mdata;
    for (int iter = 0; iter < 16; iter++) {
        memset(&mdata, 0, sizeof(mdata));
        if (ioMouseGetData(0, &mdata) != 0 || mdata.update == 0) {
            break;
        }
        g_mouse_buttons = mdata.buttons;
        g_mouse_dx    += (int)(int8_t)mdata.x_axis;
        g_mouse_dy    += (int)(int8_t)mdata.y_axis;
        g_mouse_wheel += (int)(int8_t)mdata.wheel;
    }
}

void ps3_kbm_poll(void) {
    if (!g_initialized || !g_cfg.enabled) return;

    memcpy(g_keys_prev, g_keys_curr, sizeof(g_keys_curr));
    poll_keyboard();
    poll_mouse();
}

// =============================================================================
// Mode 1: DualShock 3 Pad-Emulation Mode (reVC-PS3 / re3-PS3 / reLCS-PS3)
// =============================================================================
// PS2-style GTA controls mapped to familiar PC Keyboard + Mouse bindings:
//
//   ON FOOT:
//     W / A / S / D         -> Left Stick (Move)
//     Mouse Move            -> Right Stick (Free Camera / Aim)
//     Left Click            -> Circle / R2 (Fire / Attack)
//     Right Click           -> R1 (Target Lock-On / Sniper Zoom)
//     Space                 -> Square (Jump)
//     Left Shift            -> Cross (Sprint)
//     F or Enter            -> Triangle (Enter / Exit Vehicle)
//     C or Left Ctrl        -> L3 (Crouch / Look Behind)
//     Q / Wheel Down        -> L2 (Previous Weapon)
//     E / Wheel Up          -> R2 (Next Weapon)
//     V                     -> Select (Change Camera)
//     Esc or P              -> Start (Pause Menu)
//     Arrow Keys            -> D-Pad (Menu Navigation / Cheats)
//
//   IN VEHICLE (when in_vehicle == true, or always via W/S + Space):
//     W                     -> Cross (Accelerate, full pressure)
//     S                     -> Square (Brake / Reverse, full pressure)
//     A / D                 -> Left Stick Left / Right (Steer)
//     Space                 -> R1 (Handbrake)
//     Left Click / Ctrl     -> Circle (Drive-by Fire / Turret Fire)
//     Q / E                 -> L2 / R2 (Look Left / Look Right)
//     R                     -> L1 (Change Radio Station)
//     H or Shift            -> L3 (Horn / Siren)
//     Caps/Tab or 2         -> R3 (Sub-mission: Taxi/Vigilante/Paramedic)
//
void ps3_kbm_apply_to_pad(padData *pad, bool in_vehicle) {
    if (!pad || !g_initialized || !g_cfg.enabled) return;
    if (!g_kb_connected && !g_mouse_connected) return;

    // Ensure pad reports valid data even if no DualShock 3 is connected!
    if (pad->len == 0) {
        memset(pad, 0, sizeof(*pad));
        pad->len = 8;
        pad->ANA_L_H = 128;
        pad->ANA_L_V = 128;
        pad->ANA_R_H = 128;
        pad->ANA_R_V = 128;
    }

    const bool lmb = (g_mouse_buttons & 0x01) != 0;
    const bool rmb = (g_mouse_buttons & 0x02) != 0;
    const bool mmb = (g_mouse_buttons & 0x04) != 0;

    // --- Left Stick (WASD) ---
    int lx = 0;
    int ly = 0;
    if (g_keys_curr[HID_A]) lx -= 127;
    if (g_keys_curr[HID_D]) lx += 127;
    if (!in_vehicle) {
        if (g_keys_curr[HID_W]) ly -= 127;
        if (g_keys_curr[HID_S]) ly += 127;
    }
    if (lx != 0) pad->ANA_L_H = (uint16_t)clamp_int(128 + lx, 0, 255);
    if (ly != 0) pad->ANA_L_V = (uint16_t)clamp_int(128 + ly, 0, 255);

    // --- Right Stick (Mouse Look / Camera) ---
    float fdx = (float)g_mouse_dx * g_cfg.mouse_sens_x;
    float fdy = (float)g_mouse_dy * g_cfg.mouse_sens_y * (g_cfg.invert_y ? -1.0f : 1.0f);

    if (g_cfg.mouse_smooth) {
        float a = g_cfg.smooth_factor;
        g_smooth_dx = g_smooth_dx * a + fdx * (1.0f - a);
        g_smooth_dy = g_smooth_dy * a + fdy * (1.0f - a);
        fdx = g_smooth_dx;
        fdy = g_smooth_dy;
    }

    int rx = clamp_int((int)fdx, -127, 127);
    int ry = clamp_int((int)fdy, -127, 127);

    // Only override Right Stick when mouse is actively moving
    if (rx != 0) pad->ANA_R_H = (uint16_t)clamp_int(128 + rx, 0, 255);
    if (ry != 0) pad->ANA_R_V = (uint16_t)clamp_int(128 + ry, 0, 255);

    // --- D-Pad (Arrow Keys: great for menus & map) ---
    if (g_keys_curr[HID_UP])    pad->BTN_UP    = 1;
    if (g_keys_curr[HID_DOWN])  pad->BTN_DOWN  = 1;
    if (g_keys_curr[HID_LEFT])  pad->BTN_LEFT  = 1;
    if (g_keys_curr[HID_RIGHT]) pad->BTN_RIGHT = 1;

    // --- Start / Select ---
    if (g_keys_curr[HID_ESC] || g_keys_curr[HID_P]) {
        pad->BTN_START = 1;
    }
    if (g_keys_curr[HID_V]) {
        pad->BTN_SELECT = 1;
    }

    // --- Enter / Exit Vehicle (F or Enter -> Triangle; Enter also accepts in menus) ---
    if (g_keys_curr[HID_F]) {
        pad->BTN_TRIANGLE = 1;
    }
    if (g_keys_curr[HID_ENTER]) {
        // Cross in menus, or Triangle if you prefer; here mapped to Cross for menu confirm
        pad->BTN_CROSS = 1;
        pad->PRE_CROSS = 255;
    }
    if (g_keys_curr[HID_BACKSPACE]) {
        pad->BTN_CIRCLE = 1;
        pad->PRE_CIRCLE = 255;
    }

    // --- Context-Aware On-Foot vs In-Vehicle Face & Shoulder Buttons ---
    if (in_vehicle) {
        if (g_keys_curr[HID_W]) {
            pad->BTN_CROSS = 1;
            pad->PRE_CROSS = 255;
        }
        if (g_keys_curr[HID_S]) {
            pad->BTN_SQUARE = 1;
            pad->PRE_SQUARE = 255;
        }
        if (g_keys_curr[HID_SPACE]) {
            pad->BTN_R1 = 1;
            pad->PRE_R1 = 255;
        }
        if (lmb || g_keys_curr[HID_LCTRL]) {
            pad->BTN_CIRCLE = 1;
            pad->PRE_CIRCLE = 255;
        }
        if (g_keys_curr[HID_Q]) {
            pad->BTN_L2 = 1;
            pad->PRE_L2 = 255;
        }
        if (g_keys_curr[HID_E]) {
            pad->BTN_R2 = 1;
            pad->PRE_R2 = 255;
        }
        if (g_keys_curr[HID_R]) {
            pad->BTN_L1 = 1;
            pad->PRE_L1 = 255;
        }
        if (g_keys_curr[HID_H] || g_keys_curr[HID_LSHIFT]) {
            pad->BTN_L3 = 1;
        }
        if (g_keys_curr[HID_TAB] || g_keys_curr[HID_2]) {
            pad->BTN_R3 = 1;
        }
    } else {
        // On-foot
        if (lmb) {
            pad->BTN_CIRCLE = 1;
            pad->PRE_CIRCLE = 255;
        }
        if (rmb) {
            pad->BTN_R1 = 1;
            pad->PRE_R1 = 255;
        }
        if (g_keys_curr[HID_SPACE]) {
            pad->BTN_SQUARE = 1;
            pad->PRE_SQUARE = 255;
        }
        if (g_keys_curr[HID_LSHIFT] || g_keys_curr[HID_RSHIFT]) {
            pad->BTN_CROSS = 1;
            pad->PRE_CROSS = 255;
        }
        if (g_keys_curr[HID_C] || g_keys_curr[HID_LCTRL]) {
            pad->BTN_L3 = 1;
        }
        if (g_keys_curr[HID_Q] || g_mouse_wheel < 0) {
            pad->BTN_L2 = 1;
            pad->PRE_L2 = 255;
        }
        if (g_keys_curr[HID_E] || g_mouse_wheel > 0) {
            pad->BTN_R2 = 1;
            pad->PRE_R2 = 255;
        }
        if (g_keys_curr[HID_TAB]) {
            pad->BTN_L1 = 1;
            pad->PRE_L1 = 255;
        }
        if (mmb || g_keys_curr[HID_B]) {
            pad->BTN_R3 = 1;
        }
    }
}

// =============================================================================
// Mode 2 (Optional): Native re3 / reVC / reLCS PC Keyboard & Mouse Injection
// =============================================================================
#if PS3_KBM_ENABLE_NATIVE
static int hid_to_rs_keycode(uint8_t sc) {
    if (sc >= HID_A && sc <= HID_Z) return 'A' + (sc - HID_A);
    if (sc >= HID_1 && sc <= HID_9) return '1' + (sc - HID_1);
    if (sc == HID_0) return '0';
    if (sc >= HID_F1 && sc <= HID_F12) return rsF1 + (sc - HID_F1);

    switch (sc) {
        case HID_ESC:       return rsESC;
        case HID_ENTER:     return rsENTER;
        case HID_BACKSPACE: return rsBACKSP;
        case HID_TAB:       return rsTAB;
        case HID_SPACE:     return ' ';
        case HID_UP:        return rsUP;
        case HID_DOWN:      return rsDOWN;
        case HID_LEFT:      return rsLEFT;
        case HID_RIGHT:     return rsRIGHT;
        case HID_LSHIFT:    return rsLSHIFT;
        case HID_RSHIFT:    return rsRSHIFT;
        case HID_LCTRL:     return rsLCTRL;
        case HID_RCTRL:     return rsRCTRL;
        case HID_LALT:      return rsLALT;
        case HID_RALT:      return rsRALT;
        default:            return rsNULL;
    }
}

void ps3_kbm_apply_native(void) {
    if (!g_initialized || !g_cfg.enabled) return;

    // Dispatch key-down / key-up transitions to RenderWare skeleton
    for (int sc = 0; sc < 256; sc++) {
        if (g_keys_curr[sc] != g_keys_prev[sc]) {
            int rs = hid_to_rs_keycode((uint8_t)sc);
            if (rs != rsNULL) {
                RsKeyStatus ks;
                ks.keyScanCode = rs;
                ks.keyCharCode = (rs < 256) ? rs : 0;
                RsKeyboardEventHandler(g_keys_curr[sc] ? rsKEYDOWN : rsKEYUP, &ks);
            }
        }
    }

    // Feed PC mouse state directly into CPad::PCTempMouseControllerState
    if (g_mouse_connected) {
        CPad::PCTempMouseControllerState.x      += (float)g_mouse_dx;
        CPad::PCTempMouseControllerState.y      += (float)g_mouse_dy * (g_cfg.invert_y ? -1.0f : 1.0f);
        CPad::PCTempMouseControllerState.LMB     = (g_mouse_buttons & 0x01) ? 255 : 0;
        CPad::PCTempMouseControllerState.RMB     = (g_mouse_buttons & 0x02) ? 255 : 0;
        CPad::PCTempMouseControllerState.MMB     = (g_mouse_buttons & 0x04) ? 255 : 0;
        CPad::PCTempMouseControllerState.WHEELUP = (g_mouse_wheel > 0) ? 255 : 0;
        CPad::PCTempMouseControllerState.WHEELDN = (g_mouse_wheel < 0) ? 255 : 0;
    }
}
#endif

// =============================================================================
// Query Helpers
// =============================================================================
bool ps3_kbm_keyboard_connected(void) { return g_kb_connected; }
bool ps3_kbm_mouse_connected(void)    { return g_mouse_connected; }

bool ps3_kbm_key_down(uint8_t hid_scancode) {
    return g_keys_curr[hid_scancode] != 0;
}

bool ps3_kbm_key_just_pressed(uint8_t hid_scancode) {
    return (g_keys_curr[hid_scancode] != 0) && (g_keys_prev[hid_scancode] == 0);
}

const Ps3KbmConfig *ps3_kbm_get_config(void) {
    return &g_cfg;
}
