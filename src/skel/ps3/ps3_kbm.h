// ps3_kbm.h
// Drop-in USB Keyboard & Mouse driver (PSL1GHT) for stingziz0u's PS3 GTA ports:
//   - reVC-PS3  (Grand Theft Auto: Vice City)
//   - re3-PS3   (Grand Theft Auto III)
//   - reLCS-PS3 (Grand Theft Auto: Liberty City Stories)
//
// Place ps3_kbm.h and ps3_kbm.cpp in src/skel/ps3/ and add ps3_kbm.cpp to ps3/Makefile.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <io/pad.h>

// -----------------------------------------------------------------------------
// Build-time Mode Selection
// -----------------------------------------------------------------------------
// 1 = Pad-Emulation Mode (DEFAULT — works out of the box on reVC-PS3, re3-PS3,
//     and reLCS-PS3 without modifying config.h or PS2-style menu code).
//     Merges USB keyboard + mouse into the DualShock 3 padData struct each frame.
//
// 2 = Native PC Input Mode (optional — enable only if your build defines
//     RsKeyboardEventHandler + CPad::PCTempMouseControllerState in config.h).
#ifndef PS3_KBM_ENABLE_NATIVE
#define PS3_KBM_ENABLE_NATIVE 0
#endif

struct Ps3KbmConfig {
    bool  enabled;            // Master enable (default: true)
    float mouse_sens_x;       // Horizontal mouse look speed (default: 4.5f)
    float mouse_sens_y;       // Vertical mouse look speed (default: 4.5f)
    bool  invert_y;           // Invert vertical mouse look (default: false)
    bool  mouse_smooth;       // Light 1-frame smoothing for stick emulation (default: true)
    float smooth_factor;      // 0.0 (off) .. 0.8 (heavy) (default: 0.35f)
};

// Initialize PSL1GHT USB keyboard & mouse subsystems and load USRDIR/kbm.ini.
// Call once during platform startup (right after ioPadInit).
// usrdir_path: e.g. "/dev_hdd0/game/REVCPS300/USRDIR" (may be NULL to use defaults).
void ps3_kbm_init(const char *usrdir_path);

// Shut down USB keyboard & mouse subsystems.
// Call once during platform teardown (right before ioPadEnd).
void ps3_kbm_shutdown(void);

// Poll USB keyboard & mouse hardware (handles hot-plugging automatically).
// Call once per frame before reading input.
void ps3_kbm_poll(void);

// Merge USB keyboard & mouse state into a PSL1GHT padData struct.
// Works seamlessly alongside a connected DualShock 3 (either device can be used).
// Call right after ioPadGetData(0, &paddata) in your PS3 pad update function.
// in_vehicle: pass true if player is currently driving/riding a vehicle (optional;
//             pass false if you don't want to include FindPlayerVehicle() in skel).
void ps3_kbm_apply_to_pad(padData *pad, bool in_vehicle);

#if PS3_KBM_ENABLE_NATIVE
// Optional: Feed native re3/reVC/reLCS RsKeyboardEventHandler + CPad::PCTempMouseControllerState.
// Call once per frame inside your main loop instead of (or alongside) ps3_kbm_apply_to_pad.
void ps3_kbm_apply_native(void);
#endif

// Query helpers
bool ps3_kbm_keyboard_connected(void);
bool ps3_kbm_mouse_connected(void);
bool ps3_kbm_key_down(uint8_t hid_scancode);
bool ps3_kbm_key_just_pressed(uint8_t hid_scancode);
const Ps3KbmConfig *ps3_kbm_get_config(void);
