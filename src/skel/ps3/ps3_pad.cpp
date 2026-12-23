// ps3_pad.cpp -- the glfw* calls of the game's input code (see ps3_glfw.h),
// on the DualShock 3 + True 1:1 Raw USB Keyboard & Mouse (ps3_kbm).

#include "common.h"
#include "crossplatform.h"

#include "World.h"
#include "PlayerPed.h"
#include "WeaponType.h"
#include "Camera.h"
#include "Frontend.h"
#include "Pad.h"

#include <io/pad.h>
#include <sys/systime.h>

#include "ps3_platform.h"
#include "ps3_kbm.h"
#include "skeleton.h"
#include "Clock.h"
#include "Weather.h"
#include "Hud.h"
#include "Vehicle.h"
#include "Timer.h"
#include "Weapon.h"
#include <stdio.h>
#include <math.h>


#define STICK_CENTER 128
#define PLAY_PORT 0	// pad number 1

static padInfo2 info;
static padData data;
static int initialized;
static int connected;
static int port = -1;
static int nopad;

static unsigned char buttons[15];
static float axes[6];
static unsigned char pressure[17];

static double s_cursor_x = 0.0;
static double s_cursor_y = 0.0;

int8 gPS3DeadzoneL = 6, gPS3DeadzoneR = 6;

float
PS3_PadDeadzone(bool right)
{
	int v = right ? gPS3DeadzoneR : gPS3DeadzoneL;
	if (v < 1 || v > 14)
		v = 6;
	return v * 0.05f;
}

static void
ReleaseAll(void)
{
	memset(&data, 0, sizeof(data));
	data.ANA_R_H = data.ANA_R_V = STICK_CENTER;
	data.ANA_L_H = data.ANA_L_V = STICK_CENTER;
}

void
PS3_PadInit(void)
{
	if (initialized)
		return;
	s32 ret = ioPadInit(7);
	PS3_Logf("[pad] ioPadInit ret=%d", (int)ret);
	PS3_Logf("[pad] dead zones: left %d%%, right %d%%", (int)(PS3_PadDeadzone(false) * 100.0f + 0.5f),
	         (int)(PS3_PadDeadzone(true) * 100.0f + 0.5f));
	if (ret < 0)
		return;
	initialized = 1;
	for (int i = 0; i < MAX_PORT_NUM; i++)
		ioPadSetPressMode(i, PAD_PRESS_MODE_ON);
	memset(&info, 0, sizeof(info));
	ReleaseAll();
	port = -1;
	connected = 0;

#ifdef PS3_APPID
	ps3_kbm_init("/dev_hdd0/game/" PS3_APPID "/USRDIR");
#else
	ps3_kbm_init("/dev_hdd0/game/REVCPS300/USRDIR");
#endif
}

void
PS3_PadShutdown(void)
{
	if (!initialized)
		return;
	ps3_kbm_shutdown();
	PS3_PadRumble(0);
	ioPadEnd();
	initialized = 0;
	connected = 0;
	port = -1;
}

static padData portData[MAX_PORT_NUM];
static bool portOn[MAX_PORT_NUM];
static bool portWaitInput[MAX_PORT_NUM];
static int portFailures[MAX_PORT_NUM];

static void
CenterData(padData *d)
{
	memset(d, 0, sizeof(*d));
	d->ANA_R_H = d->ANA_R_V = STICK_CENTER;
	d->ANA_L_H = d->ANA_L_V = STICK_CENTER;
}

static void
PadReinit(const char *why)
{
	s32 a = ioPadEnd();
	s32 b = ioPadInit(7);
	for (int i = 0; i < MAX_PORT_NUM; i++) {
		ioPadSetPressMode(i, PAD_PRESS_MODE_ON);
		portOn[i] = false;
		portFailures[i] = 0;
		CenterData(&portData[i]);
	}
	PS3_Logf("[pad] ioPad restarted (%s): end=%d init=%d", why, (int)a, (int)b);
	port = -1;
	nopad = 0;
	connected = 0;
	ReleaseAll();
}

static int
StickOff(unsigned v)
{
	int d = (int)v - STICK_CENTER;
	return d < 0 ? -d : d;
}

static bool
HasInput(const padData &d)
{
	return d.BTN_CROSS || d.BTN_CIRCLE || d.BTN_SQUARE || d.BTN_TRIANGLE ||
	       d.BTN_L1 || d.BTN_R1 || d.BTN_L2 || d.BTN_R2 || d.BTN_L3 || d.BTN_R3 ||
	       d.BTN_START || d.BTN_SELECT || d.BTN_UP || d.BTN_DOWN || d.BTN_LEFT || d.BTN_RIGHT ||
	       StickOff(d.ANA_L_H) > 48 || StickOff(d.ANA_L_V) > 48 ||
	       StickOff(d.ANA_R_H) > 48 || StickOff(d.ANA_R_V) > 48;
}

static void
ReadPad(void)
{
	static u32 last_status[MAX_PORT_NUM];
	int i, pads = 0;
	s32 r;

	if (!initialized) {
		ReleaseAll();
		return;
	}

	r = ioPadGetInfo2(&info);
	if (r < 0) {
		if (connected)
			PS3_Logf("[pad] ioPadGetInfo2 failed (%d): pad lost", (int)r);
		connected = 0;
		ReleaseAll();
		if (++nopad == 300)
			PadReinit("GetInfo2 failing");
		return;
	}

	for (i = 0; i < MAX_PORT_NUM; i++) {
		if (info.port_status[i] != last_status[i]) {
			PS3_Logf("[pad] port %d: status 0x%x -> 0x%x", i,
			         (unsigned)last_status[i], (unsigned)info.port_status[i]);
			last_status[i] = info.port_status[i];
		}
		if (info.port_status[i] & 2)
			ioPadClearBuf(i);

		if (i != PLAY_PORT)
			continue;

		bool on = (info.port_status[i] & 1) != 0;
		if (on && !portOn[i]) {
			portOn[i] = true;
			portWaitInput[i] = true;
			portFailures[i] = 0;
			CenterData(&portData[i]);
			ioPadClearBuf(i);
			PS3_Logf("[pad] pad 1 connected: it plays");
		} else if (!on && portOn[i]) {
			portOn[i] = false;
			CenterData(&portData[i]);
			PS3_Log("[pad] pad 1 gone: no control until a pad is number 1 again");
		}
		if (!on)
			continue;
		pads++;

		r = ioPadGetData(i, &portData[i]);
		if (r != 0) {
			if (portFailures[i] < 5)
				PS3_Logf("[pad] ioPadGetData(%d) = %d", i, (int)r);
			if (++portFailures[i] == 180) {
				PadReinit("GetData failing");
				return;
			}
			continue;
		}
		portFailures[i] = 0;
		if (HasInput(portData[i])) {
			if (portWaitInput[i]) {
				portWaitInput[i] = false;
				PS3_Log("[pad] pad 1: first input");
			}
		}
	}

	if (pads == 0) {
		connected = 0;
		port = -1;
		ReleaseAll();
		nopad++;
		return;
	}
	port = PLAY_PORT;
	connected = 1;
	nopad = 0;
	data = portData[PLAY_PORT];
}

static float
Stick(unsigned v)
{
	float f = ((float)v - 128.0f) / 127.0f;
	if (f < -1.0f) f = -1.0f;
	if (f > 1.0f) f = 1.0f;
	return f;
}

static float
Trigger(unsigned digital, unsigned pressure)
{
	float p = pressure / 255.0f;
	if (digital && p < 0.5f)
		p = 1.0f;
	return p * 2.0f - 1.0f;
}


// Forward full USB Keyboard (A-Z, 0-9, Numpad 0-9, Arrows, Space/Enter/Tab/BS/Esc/Nav)
// directly to reVC's real PC RsKeyboardEventHandler so Redefine Controls & Pause Menu work 100% like PC!
static void
PS3_ForwardNumpadEvents(void)
{
	static const struct { unsigned char hid; RwInt32 rs_code; } kKeyMap[] = {
		// Numpad 0-9 & operators
		{ 0x62, rsPADINS   }, { 0x59, rsPADEND   }, { 0x5A, rsPADDOWN  }, { 0x5B, rsPADPGDN  },
		{ 0x5C, rsPADLEFT  }, { 0x5D, rsPAD5     }, { 0x5E, rsPADRIGHT }, { 0x5F, rsPADHOME  },
		{ 0x60, rsPADUP    }, { 0x61, rsPADPGUP  }, { 0x58, rsPADENTER }, { 0x63, rsPADDEL   },
		{ 0x54, rsDIVIDE   }, { 0x55, rsTIMES    }, { 0x56, rsMINUS    }, { 0x57, rsPLUS     },
		// Letters A-Z (ASCII uppercase for RsKeyStatus)
		{ 0x04, 'A' }, { 0x05, 'B' }, { 0x06, 'C' }, { 0x07, 'D' }, { 0x08, 'E' }, { 0x09, 'F' },
		{ 0x0A, 'G' }, { 0x0B, 'H' }, { 0x0C, 'I' }, { 0x0D, 'J' }, { 0x0E, 'K' }, { 0x0F, 'L' },
		{ 0x10, 'M' }, { 0x11, 'N' }, { 0x12, 'O' }, { 0x13, 'P' }, { 0x14, 'Q' }, { 0x15, 'R' },
		{ 0x16, 'S' }, { 0x17, 'T' }, { 0x18, 'U' }, { 0x19, 'V' }, { 0x1A, 'W' }, { 0x1B, 'X' },
		{ 0x1C, 'Y' }, { 0x1D, 'Z' },
		// Top row 1-9, 0
		{ 0x1E, '1' }, { 0x1F, '2' }, { 0x20, '3' }, { 0x21, '4' }, { 0x22, '5' },
		{ 0x23, '6' }, { 0x24, '7' }, { 0x25, '8' }, { 0x26, '9' }, { 0x27, '0' },
		// Core PC keys & arrows
		{ 0x28, rsENTER }, { 0x29, rsESC }, { 0x2A, rsBACKSP }, { 0x2B, rsTAB }, { 0x2C, ' ' },
		{ 0x49, rsINS }, { 0x4A, rsHOME }, { 0x4B, rsPGUP }, { 0x4C, rsDEL }, { 0x4D, rsEND }, { 0x4E, rsPGDN },
		{ 0x4F, rsRIGHT }, { 0x50, rsLEFT }, { 0x51, rsDOWN }, { 0x52, rsUP },
	};
	static const int kNumKeys = (int)(sizeof(kKeyMap) / sizeof(kKeyMap[0]));
	static bool prev_down[80] = { false };
	for (int i = 0; i < kNumKeys; i++) {
		bool now = ps3_kbm_is_hid_down(kKeyMap[i].hid);
		if (now != prev_down[i]) {
			prev_down[i] = now;
			RsKeyStatus ks;
			ks.keyCharCode = kKeyMap[i].rs_code;
			RsKeyboardEventHandler(now ? rsKEYDOWN : rsKEYUP, &ks);
		}
	}
}


// On-screen PC Toast notification via GTA's native Help Box
static void
PS3_ShowToast(const char *msg)
{
	wchar wbuf[96];
	int i = 0;
	for (; msg[i] && i < 95; i++)
		wbuf[i] = (wchar)(unsigned char)msg[i];
	wbuf[i] = 0;
	CHud::SetHelpMessage(wbuf, true);
}

// Live PC Master + Built-in PC Trainer Hotkeys (F5-F12) with On-Screen Popups
static void
PS3_ProcessPCHotkeys(void)
{
	static bool pf5 = false, pf6 = false, pf7 = false, pf8 = false;
	static bool pf9 = false, pf10 = false, pf11 = false, pf12 = false;
	static int s_weather = 0;
	static int s_time_mode = 0;

	bool f5  = ps3_kbm_is_hid_down(0x3E);
	bool f6  = ps3_kbm_is_hid_down(0x3F);
	bool f7  = ps3_kbm_is_hid_down(0x40);
	bool f8  = ps3_kbm_is_hid_down(0x41);
	bool f9  = ps3_kbm_is_hid_down(0x42);
	bool f10 = ps3_kbm_is_hid_down(0x43);
	bool f11 = ps3_kbm_is_hid_down(0x44);
	bool f12 = ps3_kbm_is_hid_down(0x45);

	if (f5 && !pf5) {
		s_time_mode = (s_time_mode + 1) % 3;
		if (s_time_mode == 0) { CTimer::SetTimeScale(1.0f); PS3_ShowToast("PC SPEED: NORMAL (1.0x)"); }
		else if (s_time_mode == 1) { CTimer::SetTimeScale(0.5f); PS3_ShowToast("PC BULLET-TIME: SLOW-MO (0.5x)"); }
		else { CTimer::SetTimeScale(1.5f); PS3_ShowToast("PC TURBO: FAST (1.5x)"); }
	}
	if (f6 && !pf6) {
		FrontEndMenuManager.m_PrefsShowHud = !FrontEndMenuManager.m_PrefsShowHud;
		PS3_ShowToast(FrontEndMenuManager.m_PrefsShowHud ? "PC HUD: ON" : "PC CINEMATIC MODE: HUD OFF");
	}
	if (f7 && !pf7) {
		FrontEndMenuManager.m_PrefsRadarMode = (FrontEndMenuManager.m_PrefsRadarMode + 1) % 3;
		PS3_ShowToast("PC RADAR MODE CHANGED");
	}
	if (f8 && !pf8) {
		FrontEndMenuManager.m_PrefsFrameLimiter = !FrontEndMenuManager.m_PrefsFrameLimiter;
		PS3_ShowToast(FrontEndMenuManager.m_PrefsFrameLimiter ? "PC FPS: 30 FPS LIMITER ON" : "PC FPS: 60 FPS UNLOCKED");
	}
#ifdef FREE_CAM
	if (f9 && !pf9) {
		TheCamera.bFreeCam = !TheCamera.bFreeCam;
		PS3_ShowToast(TheCamera.bFreeCam ? "PC 360 FREE-CAM: ON" : "PC 360 FREE-CAM: OFF");
	}
#endif
	if (f10 && !pf10) {
		CPlayerPed *p = FindPlayerPed();
		if (p) {
			p->m_fHealth = 100.0f;
			p->m_fArmour = 100.0f;
			p->SetWantedLevel(0);
		}
		CVehicle *v = FindPlayerVehicle();
		if (v) v->m_fHealth = 1000.0f;
		PS3_ShowToast("PC TRAINER: FULL HP + ARMOR + CAR FIXED + 0 STARS");
	}
	if (f11 && !pf11) {
		static const char *kWNames[6] = { "SUNNY", "CLOUDY", "RAINY", "FOGGY", "EXTRA SUNNY", "HURRICANE" };
		s_weather = (s_weather + 1) % 6;
		CWeather::ForceWeatherNow(s_weather);
		char msg[64];
		snprintf(msg, sizeof(msg), "PC WEATHER: %s", kWNames[s_weather]);
		PS3_ShowToast(msg);
	}
	if (f12 && !pf12) {
		uint8 nh = (CClock::GetHours() + 2) % 24;
		CClock::SetGameClock(nh, 0);
		char msg[64];
		snprintf(msg, sizeof(msg), "PC CLOCK: %02d:00", (int)nh);
		PS3_ShowToast(msg);
	}


	// --- PC Modder God-Mode Suite (Ins / Home / PgUp / PgDn / End / Del) ---
	static bool s_god_mode = false;
	static bool s_never_wanted = false;
	static bool p_ins = false, p_home = false, p_pgdn = false, p_end = false, p_del = false;

	bool k_ins  = ps3_kbm_is_hid_down(0x49); // Insert
	bool k_home = ps3_kbm_is_hid_down(0x4A); // Home
	bool k_pgup = ps3_kbm_is_hid_down(0x4B); // Page Up (Hold = Nitro)
	bool k_del  = ps3_kbm_is_hid_down(0x4C); // Delete
	bool k_end  = ps3_kbm_is_hid_down(0x4D); // End
	bool k_pgdn = ps3_kbm_is_hid_down(0x4E); // Page Down

	if (k_ins && !p_ins) {
		s_god_mode = !s_god_mode;
		PS3_ShowToast(s_god_mode ? "PC GOD MODE: ON (INVINCIBLE)" : "PC GOD MODE: OFF");
	}
	if (k_home && !p_home) {
		s_never_wanted = !s_never_wanted;
		PS3_ShowToast(s_never_wanted ? "PC NEVER WANTED: ON (COPS OFF)" : "PC NEVER WANTED: OFF");
	}

	CPlayerPed *gp = FindPlayerPed();
	CVehicle *gv = FindPlayerVehicle();

	if (s_god_mode) {
		if (gp) { gp->m_fHealth = 100.0f; gp->m_fArmour = 100.0f; }
		if (gv) gv->m_fHealth = 1000.0f;
	}
	if (s_never_wanted && gp) {
		gp->SetWantedLevel(0);
	}

	// Page Up (Hold): Supercar Nitro Boost in vehicle
	if (k_pgup && gv) {
		CVector fwd = gv->GetForward();
		gv->m_vecMoveSpeed += fwd * 0.045f;
		float spd = gv->m_vecMoveSpeed.Magnitude();
		if (spd > 1.85f) {
			gv->m_vecMoveSpeed *= (1.85f / spd);
		}
	}

	// Page Down (Tap): Super Jump on foot / Car Bunny Hop
	if (k_pgdn && !p_pgdn) {
		if (gv) {
			gv->m_vecMoveSpeed.z += 0.35f;
			PS3_ShowToast("PC CAR HYDRAULIC JUMP!");
		} else if (gp) {
			gp->m_vecMoveSpeed.z += 0.42f;
			PS3_ShowToast("PC SUPER JUMP!");
		}
	}

	// End (Tap): Max Ammo Refill for current weapon
	if (k_end && !p_end && gp) {
		CWeapon *w = gp->GetWeapon();
		if (w && w->m_eWeaponType != WEAPONTYPE_UNARMED) {
			w->m_nAmmoTotal = 9999;
			PS3_ShowToast("PC AMMO REFILLED (9999)");
		}
	}

	// Delete (Tap): Instant Car Repair + Emergency Stop + Upright Flip
	if (k_del && !p_del && gv) {
		gv->m_fHealth = 1000.0f;
		gv->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.15f);
		CVector fdir = gv->GetForward();
		gv->SetHeading(atan2f(-fdir.x, fdir.y));
		PS3_ShowToast("PC CAR REPAIRED & FLIPPED UPRIGHT");
	}

	p_ins = k_ins; p_home = k_home; p_pgdn = k_pgdn; p_end = k_end; p_del = k_del;

	pf5 = f5; pf6 = f6; pf7 = f7; pf8 = f8;
	pf9 = f9; pf10 = f10; pf11 = f11; pf12 = f12;
}

void
PS3_PadPoll(void)
{
	ReadPad();

	// Poll USB Keyboard & Mouse
	ps3_kbm_set_deadzone_l(PS3_PadDeadzone(false));
	ps3_kbm_set_deadzone_r(PS3_PadDeadzone(true));
	ps3_kbm_poll();
	PS3_ForwardNumpadEvents();
	PS3_ProcessPCHotkeys();

	bool in_menu = FrontEndMenuManager.m_bMenuActive;
	bool in_vehicle = (FindPlayerVehicle() != nil);

	int cam_mode = TheCamera.Cams[TheCamera.ActiveCam].Mode;
	bool in_1st_aim = (cam_mode == CCam::MODE_SNIPER ||
	                   cam_mode == CCam::MODE_ROCKETLAUNCHER ||
	                   cam_mode == CCam::MODE_M16_1STPERSON ||
	                   cam_mode == CCam::MODE_CAMERA);

	bool allow_rmb_aim = false;
	CPlayerPed *ped = FindPlayerPed();
	if (ped) {
		eWeaponType w = ped->m_weapons[ped->m_currentWeapon].m_eWeaponType;
		if (w == WEAPONTYPE_SNIPERRIFLE ||
		    w == WEAPONTYPE_LASERSCOPE ||
		    w == WEAPONTYPE_ROCKETLAUNCHER ||
		    w == WEAPONTYPE_M4 ||
		    w == WEAPONTYPE_RUGER ||
		    w == WEAPONTYPE_M60 ||
		    w == WEAPONTYPE_CAMERA) {
			allow_rmb_aim = true;
		}
	}

	// Merge Keyboard + Mouse buttons into padData (zero Right-Stick mouse emulation)
	ps3_kbm_apply_to_pad(&data, in_vehicle, in_menu, in_1st_aim, allow_rmb_aim);

	// ---- True 1:1 Raw PC Mouse Injection (No Spring-Back / No Right-Stick Emulation) ----
	if (ps3_kbm_is_mouse_connected()) {
		// 1. Force Standard PC Controls (0 = Standard, 1 = Classic)
		FrontEndMenuManager.m_ControlMethod = CONTROL_STANDARD;

		// 2. Keep 3rd-person PC mouse-look path active
		TheCamera.m_bUseMouse3rdPerson = true;

		int mdx = 0, mdy = 0, mwheel = 0;
		unsigned char mbtn = 0;
		ps3_kbm_get_raw_mouse(&mdx, &mdy, &mwheel, &mbtn);

		if (!in_menu) {
			// Scale high-DPI USB mouse deltas for buttery 1:1 PC feel (live-adjustable via Num -/+ or [ / ])
			float sens = ps3_kbm_get_mouse_sens(in_1st_aim);
			float smdx = (float)mdx * sens;
			float smdy = (float)mdy * sens;

			// Feed scaled deltas to GLFW cursor (used by CMousePointerStateHelper::GetMouseSetUp)
			s_cursor_x += (double)smdx;
			s_cursor_y += (double)smdy;

			// Feed scaled deltas & buttons directly into CPad::NewMouseControllerState
			CPad::NewMouseControllerState.x = smdx;
			CPad::NewMouseControllerState.y = smdy;
			CPad::NewMouseControllerState.LMB = (mbtn & 0x01) != 0;
			CPad::NewMouseControllerState.RMB = (mbtn & 0x02) != 0;
			CPad::NewMouseControllerState.MMB = (mbtn & 0x04) != 0;
			CPad::NewMouseControllerState.WHEELUP = (mwheel > 0);
			CPad::NewMouseControllerState.WHEELDN = (mwheel < 0);

			// Keep Right Stick strictly centered while USB mouse is moving so gamepad never snaps camera back
			if (mdx != 0 || mdy != 0) {
				data.ANA_R_H = STICK_CENTER;
				data.ANA_R_V = STICK_CENTER;
			}
		} else {
			// Real PC Vice City Pause Menu cursor + Clickable Options + Interactive Map (Drag/Zoom/Waypoint)
			int32 mx = FrontEndMenuManager.m_nMouseTempPosX + (int32)((float)mdx * 0.70f);
			int32 my = FrontEndMenuManager.m_nMouseTempPosY + (int32)((float)mdy * 0.70f);
			if (mx < 0) mx = 0;
			if (my < 0) my = 0;
			if (mx > SCREEN_WIDTH) mx = SCREEN_WIDTH;
			if (my > SCREEN_HEIGHT) my = SCREEN_HEIGHT;
			FrontEndMenuManager.m_nMouseTempPosX = mx;
			FrontEndMenuManager.m_nMouseTempPosY = my;

			CPad::NewMouseControllerState.x = (float)mdx;
			CPad::NewMouseControllerState.y = (float)mdy;
			CPad::NewMouseControllerState.LMB = (mbtn & 0x01) != 0;
			CPad::NewMouseControllerState.RMB = (mbtn & 0x02) != 0;
			CPad::NewMouseControllerState.MMB = (mbtn & 0x04) != 0;
			CPad::NewMouseControllerState.WHEELUP = (mwheel > 0);
			CPad::NewMouseControllerState.WHEELDN = (mwheel < 0);
		}
	}

	// Feed typed A-Z keys into Vice City PC cheat buffer
	if (!in_menu) {
		char c;
		while ((c = ps3_kbm_pop_cheat_char()) != 0) {
			CPad::GetPad(0)->AddToPCCheatString(c);
		}
	}

	buttons[GLFW_GAMEPAD_BUTTON_A] = data.BTN_CROSS;
	buttons[GLFW_GAMEPAD_BUTTON_B] = data.BTN_CIRCLE;
	buttons[GLFW_GAMEPAD_BUTTON_X] = data.BTN_SQUARE;
	buttons[GLFW_GAMEPAD_BUTTON_Y] = data.BTN_TRIANGLE;
	buttons[GLFW_GAMEPAD_BUTTON_LEFT_BUMPER] = data.BTN_L1;
	buttons[GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER] = data.BTN_R1;
	buttons[GLFW_GAMEPAD_BUTTON_BACK] = data.BTN_SELECT;
	buttons[GLFW_GAMEPAD_BUTTON_START] = data.BTN_START;
	buttons[GLFW_GAMEPAD_BUTTON_GUIDE] = 0;
	buttons[GLFW_GAMEPAD_BUTTON_LEFT_THUMB] = data.BTN_L3;
	buttons[GLFW_GAMEPAD_BUTTON_RIGHT_THUMB] = data.BTN_R3;
	buttons[GLFW_GAMEPAD_BUTTON_DPAD_UP] = data.BTN_UP;
	buttons[GLFW_GAMEPAD_BUTTON_DPAD_RIGHT] = data.BTN_RIGHT;
	buttons[GLFW_GAMEPAD_BUTTON_DPAD_DOWN] = data.BTN_DOWN;
	buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT] = data.BTN_LEFT;

	axes[GLFW_GAMEPAD_AXIS_LEFT_X] = Stick(data.ANA_L_H);
	axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = Stick(data.ANA_L_V);
	axes[GLFW_GAMEPAD_AXIS_RIGHT_X] = Stick(data.ANA_R_H);
	axes[GLFW_GAMEPAD_AXIS_RIGHT_Y] = Stick(data.ANA_R_V);
	axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = Trigger(data.BTN_L2, data.PRE_L2);
	axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = Trigger(data.BTN_R2, data.PRE_R2);

	pressure[1] = data.PRE_CIRCLE;
	pressure[2] = data.PRE_CROSS;
	pressure[3] = data.PRE_SQUARE;
	pressure[4] = data.PRE_TRIANGLE;
	pressure[5] = data.PRE_L2;
	pressure[6] = data.PRE_R2;
	pressure[7] = data.PRE_L1;
	pressure[8] = data.PRE_R1;
	pressure[13] = data.PRE_UP;
	pressure[14] = data.PRE_RIGHT;
	pressure[15] = data.PRE_DOWN;
	pressure[16] = data.PRE_LEFT;
}

int
PS3_PadPressure(int button)
{
	if (button < 1 || button > 16 || pressure[button] == 0)
		return 255;
	int p = pressure[button] * 255 / 224;
	return p > 255 ? 255 : p;
}

unsigned
PS3_PadButtons(void)
{
	unsigned m = 0;
	for (int i = 0; i < (int)(sizeof(buttons) / sizeof(buttons[0])); i++)
		if (buttons[i])
			m |= 1u << i;
	return m;
}

// ---- GLFW ---------------------------------------------------------------------

void
glfwGetCursorPos(GLFWwindow *window, double *xpos, double *ypos)
{
	(void)window;
	if (xpos) *xpos = s_cursor_x;
	if (ypos) *ypos = s_cursor_y;
}

void
glfwSetCursorPos(GLFWwindow *window, double xpos, double ypos)
{
	(void)window;
	s_cursor_x = xpos;
	s_cursor_y = ypos;
}

int
glfwGetMouseButton(GLFWwindow *window, int button)
{
	(void)window;
	unsigned char mb = ps3_kbm_get_mouse_buttons();
	if (button == GLFW_MOUSE_BUTTON_LEFT)   return (mb & 0x01) ? GLFW_PRESS : GLFW_RELEASE;
	if (button == GLFW_MOUSE_BUTTON_RIGHT)  return (mb & 0x02) ? GLFW_PRESS : GLFW_RELEASE;
	if (button == GLFW_MOUSE_BUTTON_MIDDLE) return (mb & 0x04) ? GLFW_PRESS : GLFW_RELEASE;
	return GLFW_RELEASE;
}

int
glfwGetKey(GLFWwindow *window, int key)
{
	(void)window;
	switch (key) {
#ifdef GLFW_KEY_KP_0
	case GLFW_KEY_KP_0:        return ps3_kbm_is_hid_down(0x62) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_1:        return ps3_kbm_is_hid_down(0x59) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_2:        return ps3_kbm_is_hid_down(0x5A) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_3:        return ps3_kbm_is_hid_down(0x5B) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_4:        return ps3_kbm_is_hid_down(0x5C) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_5:        return ps3_kbm_is_hid_down(0x5D) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_6:        return ps3_kbm_is_hid_down(0x5E) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_7:        return ps3_kbm_is_hid_down(0x5F) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_8:        return ps3_kbm_is_hid_down(0x60) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_9:        return ps3_kbm_is_hid_down(0x61) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_ENTER:    return ps3_kbm_is_hid_down(0x58) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_SUBTRACT: return ps3_kbm_is_hid_down(0x56) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_ADD:      return ps3_kbm_is_hid_down(0x57) ? GLFW_PRESS : GLFW_RELEASE;
	case GLFW_KEY_KP_DECIMAL:  return ps3_kbm_is_hid_down(0x63) ? GLFW_PRESS : GLFW_RELEASE;
#endif
	default:                   return GLFW_RELEASE;
	}
}

void
glfwSetInputMode(GLFWwindow *window, int mode, int value)
{
	(void)window; (void)mode; (void)value;
}

int
glfwJoystickPresent(int jid)
{
	return jid == GLFW_JOYSTICK_1 && initialized;
}

int
glfwJoystickIsGamepad(int jid)
{
	return glfwJoystickPresent(jid);
}

const char*
glfwGetJoystickName(int jid)
{
	return glfwJoystickPresent(jid) ? "DUALSHOCK 3" : nil;
}

const unsigned char*
glfwGetJoystickButtons(int jid, int *count)
{
	if (count)
		*count = glfwJoystickPresent(jid) ? 15 : 0;
	return buttons;
}

const float*
glfwGetJoystickAxes(int jid, int *count)
{
	if (count)
		*count = glfwJoystickPresent(jid) ? 6 : 0;
	return axes;
}

int
glfwGetGamepadState(int jid, GLFWgamepadstate *state)
{
	if (!glfwJoystickPresent(jid))
		return 0;
	memcpy(state->buttons, buttons, sizeof(state->buttons));
	memcpy(state->axes, axes, sizeof(state->axes));
	return 1;
}

// ---- vibration ----------------------------------------------------------------

void
PS3_PadRumble(int large)
{
	static int last = -1, lastPort = -1;
	static u64 lastSend;
	if (large < 0) large = 0;
	if (large > 255) large = 255;
	if (!initialized || !connected || port < 0) {
		last = -1;
		return;
	}
	u64 now = sysGetSystemTime() / 1000;
	if (large == last && port == lastPort && (large == 0 || now - lastSend < 500))
		return;
	padActParam act;
	memset(&act, 0, sizeof(act));
	act.small_motor = 0;
	act.large_motor = (u8)large;
	s32 r = (s32)ioPadSetActDirect(port, &act);
	static int logged;
	if (((large != 0) != (last > 0) && logged < 40) || (r != 0 && logged < 40)) {
		logged++;
		PS3_Logf("[pad] vibration %s (%d) on port %d: ioPadSetActDirect = 0x%x, pad capability 0x%x (vibration %s)",
		         large ? "on" : "off", large, port, (unsigned)r, (unsigned)info.device_capability[port],
		         info.device_capability[port] & 0x10 ? "yes" : "no");
	}
	last = large;
	lastPort = port;
	lastSend = now;
}
