// DualSenseFX core: SDL runtime loader, PS5 pad management, effect compositor,
// DS5 packet builder. No game headers on purpose.

#include "DualSenseFX.h"
#include "DualSenseAudio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <chrono>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace DualSenseFX
{

// =====================================================================
// Small helpers
// =====================================================================

static uint32_t
NowMs()
{
	using namespace std::chrono;
	static const steady_clock::time_point start = steady_clock::now();
	return (uint32_t)duration_cast<milliseconds>(steady_clock::now() - start).count();
}

static float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
static float Lerp(float a, float b, float t) { return a + (b - a) * t; }

struct Rgb
{
	float r, g, b;
};

static Rgb MakeRgb(float r, float g, float b) { Rgb c = { r, g, b }; return c; }
static Rgb Scale(Rgb c, float k) { return MakeRgb(c.r * k, c.g * k, c.b * k); }
static Rgb Mix(Rgb a, Rgb b, float t) { return MakeRgb(Lerp(a.r, b.r, t), Lerp(a.g, b.g, t), Lerp(a.b, b.b, t)); }

static const Rgb COL_BLACK  = { 0.0f, 0.0f, 0.0f };
static const Rgb COL_RED    = { 1.0f, 0.0f, 0.0f };
static const Rgb COL_BLUE   = { 0.0f, 0.1f, 1.0f };
static const Rgb COL_WHITE  = { 1.0f, 1.0f, 1.0f };
static const Rgb COL_GREEN  = { 0.0f, 1.0f, 0.1f };
static const Rgb COL_AMBER  = { 1.0f, 0.45f, 0.0f };
static const Rgb COL_YELLOW = { 1.0f, 0.75f, 0.0f };
static const Rgb COL_GOLD   = { 1.0f, 0.62f, 0.12f };
static const Rgb COL_MENU   = { 0.0f, 0.12f, 0.55f };
static const Rgb COL_ARMOUR = { 0.0f, 0.85f, 1.0f };   // cyan

static bool gVerbose = false;

#define DSLOG(...) do { printf("[DualSenseFX] " __VA_ARGS__); printf("\n"); fflush(stdout); } while(0)
#define DSVERBOSE(...) do { if(gVerbose) DSLOG(__VA_ARGS__); } while(0)

// =====================================================================
// SDL runtime loader (SDL3 preferred, SDL2 >= 2.0.16 fallback)
// =====================================================================

namespace sdl
{

// Shared
typedef const char *(*PFN_GetError)(void);
typedef void (*PFN_QuitSubSystem)(uint32_t);
typedef void (*PFN_free)(void *);

// SDL3 signatures (bool is a C99 bool == 1 byte, same as C++ bool)
typedef bool (*PFN3_InitSubSystem)(uint32_t);
typedef bool (*PFN3_SetHint)(const char *, const char *);
typedef int (*PFN3_GetVersion)(void);
typedef uint32_t *(*PFN3_GetGamepads)(int *);
typedef int (*PFN3_GetGamepadTypeForID)(uint32_t);
typedef void *(*PFN3_OpenGamepad)(uint32_t);
typedef void (*PFN3_CloseGamepad)(void *);
typedef bool (*PFN3_GamepadConnected)(void *);
typedef bool (*PFN3_SendGamepadEffect)(void *, const void *, int);
typedef void (*PFN3_UpdateGamepads)(void);
typedef const char *(*PFN3_GetGamepadName)(void *);
typedef int (*PFN3_GetGamepadConnectionState)(void *);
typedef void (*PFN3_SetEventsEnabled)(bool);
// motion + touchpad (input that GLFW doesn't see)
typedef bool (*PFN3_SetGamepadSensorEnabled)(void *, int, bool);
typedef bool (*PFN3_GetGamepadSensorData)(void *, int, float *, int);
typedef bool (*PFN3_GetGamepadButton)(void *, int);
typedef bool (*PFN3_GetGamepadTouchpadFinger)(void *, int, int, bool *, float *, float *, float *);
typedef int16_t (*PFN3_GetGamepadAxis)(void *, int);
typedef const char *(*PFN3_GetGamepadSerial)(void *);

// SDL2 signatures (SDL_bool is an int-sized enum)
typedef int (*PFN2_InitSubSystem)(uint32_t);
typedef int (*PFN2_SetHint)(const char *, const char *);
struct Version2 { uint8_t major, minor, patch; };
typedef void (*PFN2_GetVersion)(Version2 *);
typedef int (*PFN2_NumJoysticks)(void);
typedef int (*PFN2_IsGameController)(int);
typedef int (*PFN2_GameControllerTypeForIndex)(int);
typedef void *(*PFN2_GameControllerOpen)(int);
typedef void (*PFN2_GameControllerClose)(void *);
typedef int (*PFN2_GameControllerGetAttached)(void *);
typedef int (*PFN2_GameControllerSendEffect)(void *, const void *, int);
typedef void (*PFN2_GameControllerUpdate)(void);
typedef const char *(*PFN2_GameControllerName)(void *);
typedef int (*PFN2_EventState)(int);
typedef int (*PFN2_GameControllerSetSensorEnabled)(void *, int, int);
typedef int (*PFN2_GameControllerGetSensorData)(void *, int, float *, int);
typedef uint8_t (*PFN2_GameControllerGetButton)(void *, int);
typedef int (*PFN2_GameControllerGetTouchpadFinger)(void *, int, int, uint8_t *, float *, float *, float *);
typedef int16_t (*PFN2_GameControllerGetAxis)(void *, int);

static const uint32_t INIT_GAMEPAD = 0x00002000u;   // SDL_INIT_GAMEPAD / SDL_INIT_GAMECONTROLLER
static const int SDL3_GAMEPAD_TYPE_PS5 = 6;
static const int SDL2_CONTROLLER_TYPE_PS5 = 7;
static const int SENSOR_GYRO = 2;           // SDL_SENSOR_GYRO (SDL2 and SDL3)
static const int BUTTON_TOUCHPAD = 20;      // SDL_GAMEPAD_BUTTON_TOUCHPAD / SDL_CONTROLLER_BUTTON_TOUCHPAD

static void *lib = nullptr;
static int major = 0;         // 3 or 2 once loaded, 0 = none
static char versionStr[32] = "none";

static PFN_GetError GetError;
static PFN_QuitSubSystem QuitSubSystem;
static PFN_free Free;

static PFN3_InitSubSystem Init3;
static PFN3_SetHint SetHint3;
static PFN3_GetVersion GetVersion3;
static PFN3_GetGamepads GetGamepads3;
static PFN3_GetGamepadTypeForID GetGamepadTypeForID3;
static PFN3_OpenGamepad OpenGamepad3;
static PFN3_CloseGamepad CloseGamepad3;
static PFN3_GamepadConnected GamepadConnected3;
static PFN3_SendGamepadEffect SendGamepadEffect3;
static PFN3_UpdateGamepads UpdateGamepads3;
static PFN3_GetGamepadName GetGamepadName3;
static PFN3_GetGamepadConnectionState GetGamepadConnectionState3;
static PFN3_SetEventsEnabled SetGamepadEventsEnabled3;
static PFN3_SetEventsEnabled SetJoystickEventsEnabled3;
static PFN3_SetGamepadSensorEnabled SetGamepadSensorEnabled3;
static PFN3_GetGamepadSensorData GetGamepadSensorData3;
static PFN3_GetGamepadButton GetGamepadButton3;
static PFN3_GetGamepadTouchpadFinger GetGamepadTouchpadFinger3;
static PFN3_GetGamepadAxis GetGamepadAxis3;
static PFN3_GetGamepadSerial GetGamepadSerial3;

static PFN2_InitSubSystem Init2;
static PFN2_SetHint SetHint2;
static PFN2_GetVersion GetVersion2;
static PFN2_NumJoysticks NumJoysticks2;
static PFN2_IsGameController IsGameController2;
static PFN2_GameControllerTypeForIndex TypeForIndex2;
static PFN2_GameControllerOpen Open2;
static PFN2_GameControllerClose Close2;
static PFN2_GameControllerGetAttached GetAttached2;
static PFN2_GameControllerSendEffect SendEffect2;
static PFN2_GameControllerUpdate Update2;
static PFN2_GameControllerName Name2;
static PFN2_EventState ControllerEventState2;
static PFN2_EventState JoystickEventState2;
static PFN2_GameControllerSetSensorEnabled SetSensorEnabled2;
static PFN2_GameControllerGetSensorData GetSensorData2;
static PFN2_GameControllerGetButton GetButton2;
static PFN2_GameControllerGetTouchpadFinger GetTouchpadFinger2;
static PFN2_GameControllerGetAxis GetAxis2;

static void *
OpenLib(const char *name)
{
#ifdef _WIN32
	return (void *)LoadLibraryA(name);
#else
	return dlopen(name, RTLD_NOW | RTLD_LOCAL);
#endif
}

static void
CloseLib(void *h)
{
#ifdef _WIN32
	FreeLibrary((HMODULE)h);
#else
	dlclose(h);
#endif
}

static void *
Sym(const char *name)
{
#ifdef _WIN32
	return (void *)GetProcAddress((HMODULE)lib, name);
#else
	return dlsym(lib, name);
#endif
}

#define LOADSYM(var, name) var = (decltype(var))Sym(name)

static bool
BindSDL3()
{
	LOADSYM(GetError, "SDL_GetError");
	LOADSYM(QuitSubSystem, "SDL_QuitSubSystem");
	LOADSYM(Free, "SDL_free");
	LOADSYM(Init3, "SDL_InitSubSystem");
	LOADSYM(SetHint3, "SDL_SetHint");
	LOADSYM(GetVersion3, "SDL_GetVersion");
	LOADSYM(GetGamepads3, "SDL_GetGamepads");
	LOADSYM(GetGamepadTypeForID3, "SDL_GetGamepadTypeForID");
	LOADSYM(OpenGamepad3, "SDL_OpenGamepad");
	LOADSYM(CloseGamepad3, "SDL_CloseGamepad");
	LOADSYM(GamepadConnected3, "SDL_GamepadConnected");
	LOADSYM(SendGamepadEffect3, "SDL_SendGamepadEffect");
	LOADSYM(UpdateGamepads3, "SDL_UpdateGamepads");
	LOADSYM(GetGamepadName3, "SDL_GetGamepadName");
	LOADSYM(GetGamepadConnectionState3, "SDL_GetGamepadConnectionState"); // optional
	LOADSYM(SetGamepadEventsEnabled3, "SDL_SetGamepadEventsEnabled");     // optional
	LOADSYM(SetJoystickEventsEnabled3, "SDL_SetJoystickEventsEnabled");   // optional
	LOADSYM(SetGamepadSensorEnabled3, "SDL_SetGamepadSensorEnabled");     // optional: gyro
	LOADSYM(GetGamepadSensorData3, "SDL_GetGamepadSensorData");
	LOADSYM(GetGamepadButton3, "SDL_GetGamepadButton");                   // optional: touchpad
	LOADSYM(GetGamepadTouchpadFinger3, "SDL_GetGamepadTouchpadFinger");
	LOADSYM(GetGamepadAxis3, "SDL_GetGamepadAxis");                       // optional: input over Bluetooth
	LOADSYM(GetGamepadSerial3, "SDL_GetGamepadSerial");                   // optional: Bluetooth haptics
	if(!GetError || !QuitSubSystem || !Free || !Init3 || !SetHint3 || !GetVersion3 || !GetGamepads3 ||
	   !GetGamepadTypeForID3 || !OpenGamepad3 || !CloseGamepad3 || !GamepadConnected3 ||
	   !SendGamepadEffect3 || !UpdateGamepads3 || !GetGamepadName3)
		return false;
	int v = GetVersion3();
	snprintf(versionStr, sizeof(versionStr), "%d.%d.%d", v / 1000000, (v / 1000) % 1000, v % 1000);
	major = 3;
	return true;
}

static bool
BindSDL2()
{
	LOADSYM(GetError, "SDL_GetError");
	LOADSYM(QuitSubSystem, "SDL_QuitSubSystem");
	LOADSYM(Free, "SDL_free");
	LOADSYM(Init2, "SDL_InitSubSystem");
	LOADSYM(SetHint2, "SDL_SetHint");
	LOADSYM(GetVersion2, "SDL_GetVersion");
	LOADSYM(NumJoysticks2, "SDL_NumJoysticks");
	LOADSYM(IsGameController2, "SDL_IsGameController");
	LOADSYM(TypeForIndex2, "SDL_GameControllerTypeForIndex");
	LOADSYM(Open2, "SDL_GameControllerOpen");
	LOADSYM(Close2, "SDL_GameControllerClose");
	LOADSYM(GetAttached2, "SDL_GameControllerGetAttached");
	LOADSYM(SendEffect2, "SDL_GameControllerSendEffect"); // 2.0.16+
	LOADSYM(Update2, "SDL_GameControllerUpdate");
	LOADSYM(Name2, "SDL_GameControllerName");
	LOADSYM(ControllerEventState2, "SDL_GameControllerEventState");
	LOADSYM(JoystickEventState2, "SDL_JoystickEventState");
	LOADSYM(SetSensorEnabled2, "SDL_GameControllerSetSensorEnabled");    // optional (2.0.14+)
	LOADSYM(GetSensorData2, "SDL_GameControllerGetSensorData");
	LOADSYM(GetButton2, "SDL_GameControllerGetButton");
	LOADSYM(GetTouchpadFinger2, "SDL_GameControllerGetTouchpadFinger");
	LOADSYM(GetAxis2, "SDL_GameControllerGetAxis");
	if(!GetError || !QuitSubSystem || !Init2 || !SetHint2 || !GetVersion2 || !NumJoysticks2 ||
	   !IsGameController2 || !TypeForIndex2 || !Open2 || !Close2 || !GetAttached2 || !Update2 || !Name2)
		return false;
	Version2 v;
	GetVersion2(&v);
	snprintf(versionStr, sizeof(versionStr), "%d.%d.%d", v.major, v.minor, v.patch);
	if(!SendEffect2) {
		DSLOG("SDL %s is too old (need SDL3, or SDL2 >= 2.0.16 for SDL_GameControllerSendEffect)", versionStr);
		return false;
	}
	major = 2;
	return true;
}

static bool
Load()
{
	if(major) return true;

	struct Candidate { const char *name; int major; };
	static const Candidate candidates[] = {
#if defined(_WIN32)
		{ "SDL3.dll", 3 },
		{ "SDL2.dll", 2 },
#elif defined(__APPLE__)
		{ "@executable_path/../Frameworks/libSDL3.0.dylib", 3 },   // bundled in reVC.app
		{ "libSDL3.0.dylib", 3 },
		{ "libSDL3.dylib", 3 },
		{ "/opt/homebrew/lib/libSDL3.0.dylib", 3 },
		{ "/usr/local/lib/libSDL3.0.dylib", 3 },
		{ "SDL3.framework/SDL3", 3 },
		{ "libSDL2-2.0.0.dylib", 2 },
		{ "libSDL2.dylib", 2 },
		{ "/opt/homebrew/lib/libSDL2-2.0.0.dylib", 2 },
		{ "/usr/local/lib/libSDL2-2.0.0.dylib", 2 },
		{ "SDL2.framework/SDL2", 2 },
#else
		{ "libSDL3.so.0", 3 },
		{ "libSDL3.so", 3 },
		{ "libSDL2-2.0.so.0", 2 },
		{ "libSDL2.so", 2 },
#endif
	};

	// Optional override: REVC_SDL_LIB=/path/to/libSDL3.so (major guessed from name)
	const char *env = getenv("REVC_SDL_LIB");
	if(env && *env) {
		lib = OpenLib(env);
		if(lib) {
			bool ok = strstr(env, "SDL2") ? BindSDL2() : (BindSDL3() || BindSDL2());
			if(ok) return true;
			CloseLib(lib);
			lib = nullptr;
		}
		DSLOG("REVC_SDL_LIB=%s could not be used, trying defaults", env);
	}

	for(const Candidate &c : candidates) {
		lib = OpenLib(c.name);
		if(!lib) continue;
		if(c.major == 3 ? BindSDL3() : BindSDL2()) {
			DSVERBOSE("loaded %s", c.name);
			return true;
		}
		CloseLib(lib);
		lib = nullptr;
	}
	return false;
}

static void
SetHint(const char *k, const char *v)
{
	if(major == 3) SetHint3(k, v);
	else if(major == 2) SetHint2(k, v);
}

} // namespace sdl

// Bridge for DualSenseAudio.cpp (same SDL library, same loader)
namespace detail
{
void *SdlSym(const char *name) { return sdl::lib ? sdl::Sym(name) : nullptr; }
void *LibOpen(const char *name) { return sdl::OpenLib(name); }
void LibClose(void *lib) { if(lib) sdl::CloseLib(lib); }
void *
LibSym(void *lib, const char *name)
{
#ifdef _WIN32
	return (void *)GetProcAddress((HMODULE)lib, name);
#else
	return dlsym(lib, name);
#endif
}
int SdlMajor() { return sdl::major; }
void SdlSetHint(const char *k, const char *v) { sdl::SetHint(k, v); }
const char *SdlError() { return sdl::GetError ? sdl::GetError() : "?"; }
}

// =====================================================================
// Controller state (what we send) + DS5 packet
// =====================================================================

// Layout of the DS5 "effects" block SDL expects in SDL_SendGamepadEffect
// (matches DS5EffectsState_t in SDL's hidapi PS5 driver; SDL adds report id
// and Bluetooth CRC itself).
#pragma pack(push, 1)
struct DS5Effects
{
	uint8_t enableBits1;          // 0  0x01 rumble, 0x02 no audio haptics, 0x04 R2, 0x08 L2
	uint8_t enableBits2;          // 1  0x04 lightbar colour, 0x08 LED reset, 0x10 player LEDs
	uint8_t rumbleRight;          // 2
	uint8_t rumbleLeft;           // 3
	uint8_t headphoneVolume;      // 4
	uint8_t speakerVolume;        // 5
	uint8_t micVolume;            // 6
	uint8_t audioEnableBits;      // 7
	uint8_t micLightMode;         // 8
	uint8_t audioMuteBits;        // 9
	uint8_t rightTrigger[11];     // 10
	uint8_t leftTrigger[11];      // 21
	uint8_t unknown1[6];          // 32
	uint8_t enableBits3;          // 38
	uint8_t unknown2[2];          // 39
	uint8_t ledAnim;              // 41
	uint8_t ledBrightness;        // 42
	uint8_t padLights;            // 43 bits 0-4 = the 5 LEDs, 0x20 = instant (no fade)
	uint8_t ledRed;               // 44
	uint8_t ledGreen;             // 45
	uint8_t ledBlue;              // 46
};
#pragma pack(pop)
static_assert(sizeof(DS5Effects) == 47, "DS5Effects must be 47 bytes");

struct PadState
{
	uint8_t r, g, b;
	uint8_t playerLeds;           // 5-bit mask
	TriggerEffect left, right;
	uint8_t rumbleLow, rumbleHigh;
};

static bool
SameTrigger(const TriggerEffect &a, const TriggerEffect &b)
{
	return memcmp(a.data, b.data, sizeof(a.data)) == 0;
}

// =====================================================================
// Trigger encoders
// =====================================================================

TriggerEffect
TriggerOff()
{
	TriggerEffect e;
	memset(&e, 0, sizeof(e));
	e.data[0] = 0x05;
	return e;
}

static int ClampI(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void
EncodeZones(TriggerEffect &e, int position, int level)
{
	uint32_t force = (uint32_t)(ClampI(level, 1, 8) - 1) & 7;
	uint32_t forceZones = 0;
	uint16_t activeZones = 0;
	for(int i = ClampI(position, 0, 9); i < 10; i++) {
		forceZones |= force << (3 * i);
		activeZones |= (uint16_t)(1 << i);
	}
	e.data[1] = (uint8_t)(activeZones & 0xff);
	e.data[2] = (uint8_t)(activeZones >> 8);
	e.data[3] = (uint8_t)(forceZones & 0xff);
	e.data[4] = (uint8_t)((forceZones >> 8) & 0xff);
	e.data[5] = (uint8_t)((forceZones >> 16) & 0xff);
	e.data[6] = (uint8_t)((forceZones >> 24) & 0xff);
}

TriggerEffect
TriggerFeedback(int position, int strength)
{
	TriggerEffect e;
	memset(&e, 0, sizeof(e));
	if(strength <= 0) return TriggerOff();
	e.data[0] = 0x21;
	EncodeZones(e, position, strength);
	return e;
}

TriggerEffect
TriggerWeapon(int startPos, int endPos, int strength)
{
	TriggerEffect e;
	memset(&e, 0, sizeof(e));
	if(strength <= 0) return TriggerOff();
	startPos = ClampI(startPos, 2, 7);
	endPos = ClampI(endPos, startPos + 1, 8);
	uint16_t zones = (uint16_t)((1 << startPos) | (1 << endPos));
	e.data[0] = 0x25;
	e.data[1] = (uint8_t)(zones & 0xff);
	e.data[2] = (uint8_t)(zones >> 8);
	e.data[3] = (uint8_t)(ClampI(strength, 1, 8) - 1);
	return e;
}

TriggerEffect
TriggerVibration(int position, int amplitude, int frequency)
{
	TriggerEffect e;
	memset(&e, 0, sizeof(e));
	if(amplitude <= 0 || frequency <= 0) return TriggerOff();
	e.data[0] = 0x26;
	EncodeZones(e, position, amplitude);
	e.data[9] = (uint8_t)ClampI(frequency, 1, 255);
	return e;
}

// =====================================================================
// Module state
// =====================================================================

static Settings
DefaultSettings()
{
	Settings s;
	s.enabled = true;
	s.intensity = 100;
	s.lightbar = true;
	s.playerLeds = true;
	s.armourGlint = true;
	s.clubLights = true;
	s.resprayFlash = true;
	s.triggers = true;
	s.triggerStrength = 100;
	s.rumble = true;
	s.rumbleStrength = 100;
	s.testFiring = false;
	s.vehicleTriggers = true;
	s.vehicleRumble = true;
	s.gameShake = true;
	s.fireSync = true;
	s.snapOffset = 0;
	s.haptics = true;
	s.hapticsVolume = 100;
	s.hapticRumble = true;
	s.engineBuzz = true;
	s.engineStrength = 50;     // 20 was too weak in cars on longer play (user feedback); bikes scale with it
	s.damageBuzz = true;
	s.menuBuzz = true;
	s.pickupBuzz = true;
	s.speakerPhone = true;
	s.policeScanner = true;
	s.ringBuzz = true;
	s.speakerVolume = 100;
	s.gyroAim = GYRO_SCOPES;
	s.gyroSensitivity = 100;
	s.gyroInvertX = false;
	s.gyroInvertY = false;
	s.touchpadMap = true;
	s.padInput = PADINPUT_AUTO;
	s.btHapticsLevel = 100;  // same as USB (with signed samples; see DualSenseAudio)
#ifdef _WIN32
	s.btBufferLength = 128; // Windows delivers the reports less evenly: 48 stutters, 128 is near perfect (user test)
#else
	s.btBufferLength = 48;  // DS5Dongle's default; clean on Linux and macOS
#endif
	s.btTwoFrames = true;
	s.ledProbe = -1;
	s.testWeapon = 0;
	s.hidRelease = HID_RELEASE_ZERO_BOTH;
	s.speakerHidVolume = 100;
	s.speakerPath = SPEAKER_PATH_SPEAKER;
	return s;
}
static Settings gSettings = DefaultSettings();

static const float DEFAULT_PRESS_POINT = 0.1f;  // reVC's stock trigger threshold
static float gPressPoint[2] = { DEFAULT_PRESS_POINT, DEFAULT_PRESS_POINT };

static bool gInitTried = false;
static bool gSdlReady = false;
static void *gPad = nullptr;          // SDL_Gamepad* / SDL_GameController*
static bool gPadEffectsOk = false;    // false after a failed send (no hidraw access etc.)
static bool gPadBluetooth = false;
static char gPadName[128] = "";
static uint32_t gNextScanMs = 0;
static uint32_t gNextTickMs = 0;
static uint32_t gLastSendMs = 0;
static bool gHaveSent = false;
static bool gNeedTriggerSync = true;  // send triggers once after connect even if "off"
static bool gReleased = false;        // disabled state already pushed to pad
static PadState gLastSent;
static bool gWarnedNonPS5 = false;

// Animation state derived from facts/events
static int gPrevWB = WB_PLAYING;
static uint32_t gWBStartMs = 0;
static uint32_t gMissionPassMs = 0;
static bool gMissionPassActive = false;
static Preview gPreview = PREVIEW_NONE;

// Pay'n'Spray flash
static const uint32_t RESPRAY_BLINKS = 5;
static const uint32_t RESPRAY_BLINK_MS = 500;   // one blink: on, then off
static const uint32_t RESPRAY_ON_MS = 320;
static const float RESPRAY_MIN_LEVEL = 0.55f;   // brightness of the darkest coloured paint (light paint: 1)
static const float RESPRAY_GREY_LEVEL = 0.3f;   // black shows as this much white (white paint: 1)
static const float RESPRAY_DESATURATE = 0.6f;   // share of the weakest channel taken out (LEDs wash out)

// A paint colour (sRGB, as the game stores it for the screen) to lightbar drive levels.
// LEDs add light linearly, so the screen's gamma has to come off first: sent as they
// are, the small channels shine far too bright (police blue looked white, dull reds
// pink). Then the hue is normalised and a little of the weakest channel removed, and
// brightness follows the paint a bit: light paint full, dark paint dimmer but visible.
static Rgb
PaintToLed(uint8_t r, uint8_t g, uint8_t b)
{
	float s[3] = { r / 255.0f, g / 255.0f, b / 255.0f };
	float smax = s[0] > s[1] ? (s[0] > s[2] ? s[0] : s[2]) : (s[1] > s[2] ? s[1] : s[2]);
	float smin = s[0] < s[1] ? (s[0] < s[2] ? s[0] : s[2]) : (s[1] < s[2] ? s[1] : s[2]);
	Rgb c;
	if(smax < 0.02f || (smax - smin) / smax < 0.15f) {
		// black, greys, silver, white: white at a level that follows the paint
		float level = RESPRAY_GREY_LEVEL + (1.0f - RESPRAY_GREY_LEVEL) * smax;
		c.r = c.g = c.b = level;
		return c;
	}
	float l[3];
	for(int i = 0; i < 3; i++) l[i] = powf(s[i], 2.2f);
	float lmax = l[0] > l[1] ? (l[0] > l[2] ? l[0] : l[2]) : (l[1] > l[2] ? l[1] : l[2]);
	for(int i = 0; i < 3; i++) l[i] /= lmax;   // hue only, brightest channel = 1
	float lmin = l[0] < l[1] ? (l[0] < l[2] ? l[0] : l[2]) : (l[1] < l[2] ? l[1] : l[2]);
	float k = RESPRAY_DESATURATE * lmin;
	for(int i = 0; i < 3; i++) l[i] = (l[i] - k) / (1.0f - k);
	float level = RESPRAY_MIN_LEVEL + (1.0f - RESPRAY_MIN_LEVEL) * smax;
	c.r = l[0] * level;
	c.g = l[1] * level;
	c.b = l[2] * level;
	return c;
}

static bool gResprayActive = false;
static uint32_t gResprayMs = 0;
static Rgb gResprayCol;
static uint32_t gPreviewStartMs = 0;

static const uint32_t TICK_MS = 33;        // ~30 Hz
static const uint32_t KEEPALIVE_MS = 1000; // resend even if unchanged
static const uint32_t SCAN_MS = 1500;      // look for a pad this often when none is open

Settings &GetSettings() { return gSettings; }

// ---------------------------------------------------------------------
// Phase 4: haptic cues (rendered by DualSenseAudio.cpp on channels 3-4)
// ---------------------------------------------------------------------

static uint32_t gNextAudioScanMs = 0;
static uint32_t gNextAudioCheckMs = 0;
static const uint32_t AUDIO_SCAN_MS = 5000;   // look for the USB audio device this often
static const uint32_t AUDIO_CHECK_MS = 2000;  // check the open device is still there
static bool gAudioRumbleMode = false;         // rumble currently goes to the actuators, not HID
static bool gHapticReleasePending = false;    // send the one-off HID "release" packet
static bool gSpeakerCfgPending = false;       // send the pad's speaker volume / output path

struct CueDef
{
	const char *name;
	Audio::Shape shape;
	int repeat;       // number of hits (1 = single)
	float spacing;    // s between hits
};

// Tuning table, indexed by HapticCue.
// f0 -> f1 (Hz, exponential sweep), amp, attack s, decay s (time constant), duration s, noise share, pan.
// The actuators are strongest around 80-250 Hz; short decays read as "sharp", noise as "gritty".
static const CueDef gCues[] = {
	{ "none",       {   0,   0, 0.00f, 0.000f,  0.000f, 0.00f,  0.00f,  0 }, 1, 0.0f },
	{ "pistol",     { 150,  70, 0.75f, 0.001f,  0.022f, 0.09f,  0.30f,  0 }, 1, 0.0f },
	{ "revolver",   { 130,  55, 0.95f, 0.001f,  0.035f, 0.13f,  0.35f,  0 }, 1, 0.0f },
	{ "shotgun",    {  95,  40, 1.00f, 0.002f,  0.060f, 0.22f,  0.50f,  0 }, 1, 0.0f },
	{ "sniper",     { 115,  45, 1.00f, 0.001f,  0.050f, 0.20f,  0.30f,  0 }, 1, 0.0f },
	{ "rocket",     {  70,  35, 1.00f, 0.010f,  0.140f, 0.45f,  0.60f,  0 }, 1, 0.0f },
	{ "smg",        { 190, 120, 0.55f, 0.001f,  0.010f, 0.045f, 0.25f,  0 }, 1, 0.0f },
	{ "rifle",      { 160,  85, 0.70f, 0.001f,  0.016f, 0.06f,  0.25f,  0 }, 1, 0.0f },
	{ "mg",         { 130,  70, 0.85f, 0.001f,  0.020f, 0.07f,  0.30f,  0 }, 1, 0.0f },
	{ "minigun",    { 210, 160, 0.45f, 0.001f,  0.008f, 0.03f,  0.20f,  0 }, 1, 0.0f },
	{ "throw",      { 120, 200, 0.35f, 0.020f,  0.060f, 0.15f,  0.10f,  0 }, 1, 0.0f },
	{ "detonator",  { 250, 250, 0.50f, 0.0005f, 0.006f, 0.02f,  0.00f,  0 }, 1, 0.0f },
	{ "camera",     { 300, 200, 0.40f, 0.0005f, 0.008f, 0.03f,  0.20f,  0 }, 1, 0.0f },
	{ "melee hit",  {  85,  45, 0.90f, 0.002f,  0.045f, 0.14f,  0.25f,  0 }, 1, 0.0f },
	{ "landing",    {  60,  35, 1.00f, 0.003f,  0.090f, 0.30f,  0.35f,  0 }, 1, 0.0f },
	{ "punch",      {  75,  40, 0.95f, 0.002f,  0.040f, 0.13f,  0.30f,  0 }, 1, 0.0f },
	{ "hurt",       {  55,  35, 0.90f, 0.002f,  0.070f, 0.22f,  0.40f,  0 }, 1, 0.0f },
	{ "ui move",    { 230, 230, 0.35f, 0.0005f, 0.006f, 0.02f,  0.00f,  0 }, 1, 0.0f },
	{ "ui select",  { 170, 120, 0.60f, 0.001f,  0.020f, 0.07f,  0.00f,  0 }, 1, 0.0f },
	{ "ui back",    { 140,  80, 0.45f, 0.001f,  0.025f, 0.07f,  0.00f,  0 }, 1, 0.0f },
	{ "ui fail",    {  70,  60, 0.60f, 0.002f,  0.040f, 0.09f,  0.20f,  0 }, 2, 0.12f },
	{ "ui open",    {  60, 160, 0.50f, 0.080f,  0.150f, 0.30f,  0.00f,  0 }, 1, 0.0f },
	{ "pickup weapon", { 120, 90, 0.70f, 0.001f, 0.030f, 0.09f, 0.10f,  0 }, 2, 0.09f },
	{ "pickup item",{ 180, 240, 0.45f, 0.005f,  0.050f, 0.14f,  0.00f,  0 }, 1, 0.0f },
	{ "money",      { 220, 220, 0.40f, 0.0005f, 0.012f, 0.04f,  0.00f,  0 }, 3, 0.06f },
	{ "package",    { 150, 300, 0.55f, 0.010f,  0.080f, 0.25f,  0.00f,  0 }, 2, 0.15f },
	{ "checkpoint", { 160, 200, 0.60f, 0.002f,  0.050f, 0.15f,  0.00f,  0 }, 1, 0.0f },
	{ "countdown",  { 110, 110, 0.60f, 0.002f,  0.050f, 0.12f,  0.00f,  0 }, 1, 0.0f },
	{ "go",         {  80, 160, 1.00f, 0.003f,  0.150f, 0.45f,  0.10f,  0 }, 1, 0.0f },
	{ "explosion",  {  55,  28, 1.00f, 0.004f,  0.250f, 0.90f,  0.55f,  0 }, 1, 0.0f },
	{ "test left",  { 160, 160, 0.80f, 0.010f,  1.000f, 0.40f,  0.00f, -1 }, 1, 0.0f },
	{ "test right", { 160, 160, 0.80f, 0.010f,  1.000f, 0.40f,  0.00f,  1 }, 1, 0.0f },
	{ "test sweep", {  30, 400, 0.80f, 0.020f, 10.000f, 2.50f,  0.00f,  0 }, 1, 0.0f },
};
static_assert(sizeof(gCues) / sizeof(gCues[0]) == HC_COUNT, "gCues must have one entry per HapticCue");

// Shot cue per weapon class (melee uses HC_MELEE_HIT when a hit connects)
static const uint8_t gWeaponCue[] = {
	HC_NONE,      // none
	HC_NONE,      // melee
	HC_NONE,      // chainsaw: continuous, through motor emulation
	HC_THROW,     // thrown
	HC_DETONATOR, // detonator
	HC_CAMERA,    // camera
	HC_PISTOL,    // pistol
	HC_REVOLVER,  // revolver
	HC_SHOTGUN,   // shotgun
	HC_SHOTGUN,   // auto shotgun
	HC_SNIPER,    // sniper
	HC_ROCKET,    // rocket
	HC_SMG,       // smg
	HC_RIFLE,     // rifle
	HC_MG,        // machine gun
	HC_MINIGUN,   // minigun
	HC_NONE,      // flamethrower: ammo drains continuously, so no per-"shot" cue
};
static_assert(sizeof(gWeaponCue) == WC_COUNT, "gWeaponCue must have one entry per WeaponClass");

static bool
HapticsLive()
{
	return gSettings.enabled && gSettings.haptics && Audio::IsOpen();
}

bool HapticsActive() { return HapticsLive(); }

const char *
HapticCueName(int cue)
{
	return cue >= 0 && cue < HC_COUNT ? gCues[cue].name : "?";
}

void
PlayHaptic(int cue, float strength, float pan)
{
	if(cue <= HC_NONE || cue >= HC_COUNT || !HapticsLive()) return;
	const CueDef &c = gCues[cue];
	for(int i = 0; i < (c.repeat > 0 ? c.repeat : 1); i++)
		Audio::Play(c.shape, strength, pan, c.spacing * (float)i);
}

// --- Phase 4b: controller speaker (forwarded to DualSenseAudio) ---
// the speaker is a USB-audio channel; the Bluetooth haptics output has no speaker
// over Bluetooth only while the speaker audio is really going out (libopus found, encoder fine)
bool SpeakerAvailable() { return HapticsLive() && gSettings.speakerPhone && (!Audio::IsBluetooth() || Audio::BluetoothSpeakerReady()); }

bool
SpeakerSfxAvailable(int route)
{
	if(route == SPEAKER_SFX_SOUNDS) return SpeakerAvailable();
	if(route == SPEAKER_SFX_SCANNER)
		return HapticsLive() && gSettings.policeScanner && (!Audio::IsBluetooth() || Audio::BluetoothSpeakerReady());
	return false;
}
void SpeakerSfxPlay(int id, const int16_t *pcm, int frames, int rate, bool loop, int loopStart, int loopEnd, float gain)
{ Audio::SfxPlay(id, pcm, frames, rate, loop, loopStart, loopEnd, gain); }
void SpeakerSfxGain(int id, float gain) { Audio::SfxGain(id, gain); }
void SpeakerSfxStop(int id) { Audio::SfxStop(id); }
uint32_t SpeakerBegin(const void *owner) { return Audio::SpeakerBegin(owner); }
uint32_t SpeakerFlush(const void *owner) { return Audio::SpeakerFlush(owner); }
void SpeakerFeed(const void *owner, uint32_t gen, const int16_t *left, const int16_t *right, int frames, int rate)
{
	Audio::SpeakerFeed(owner, gen, left, right, frames, rate);
}
void SpeakerPlay(const void *owner, bool playing) { Audio::SpeakerPlay(owner, playing); }
void SpeakerSetGain(const void *owner, float gain) { Audio::SpeakerSetGain(owner, gain); }
void SpeakerEnd(const void *owner) { Audio::SpeakerEnd(owner); }
void SpeakerMarkRinging(const void *owner) { Audio::SpeakerSetVibrate(owner, gSettings.ringBuzz ? 1.0f : 0.0f); }

void
SpeakerTestTone()
{
	if(!HapticsLive()) {
		DSLOG("speaker: no audio device (needs the pad on USB)");
		return;
	}
	gSpeakerCfgPending = true;   // make sure the pad's speaker is on
	Audio::SpeakerTestTone();
}

void
ListAudioDevices()
{
	if(!gSdlReady) {
		DSLOG("SDL not loaded");
		return;
	}
	Audio::ListDevices();
}

// pan towards the trigger that fired: the hand that feels the shot
static float
SidePan(int side)
{
	return side == TRIG_RIGHT ? 0.5f : (side == TRIG_LEFT ? -0.5f : 0.0f);
}

// One-shot events reported between Updates (all on the game thread)
static float gPendingMelee = 0.0f;       // strength of a melee hit landed since the last tick
static bool gPendingMeleeArmed = false;  // with a melee weapon (else fists / kicks)
static float gHurtAccum = 0.0f;          // damage not yet felt (debounced)
static uint32_t gLastHurtMs = 0;
static uint32_t gHurtUntilMs = 0;        // classic-rumble fallback burst
static uint8_t gHurtLow = 0, gHurtHigh = 0;
static uint32_t gBlastStartMs = 0, gBlastUntilMs = 0;   // explosion: also mutes the game's own shake
static float gBlastLevel = 0.0f;

static const uint32_t HURT_MIN_GAP_MS = 120;  // burning etc. hurt every frame; feel it in pulses

// damage dealt -> strength 0.45..1
static float
MeleeStrength(float damage)
{
	float s = 0.45f + damage / 40.0f;
	return s > 1.0f ? 1.0f : s;
}

static void
OnHurt(float amount, uint32_t t)
{
	if(!gSettings.damageBuzz || amount <= 0.0f) return;
	gHurtAccum += amount;
	if(gLastHurtMs != 0 && t - gLastHurtMs < HURT_MIN_GAP_MS) return;
	float k = 0.35f + gHurtAccum / 40.0f;
	if(k > 1.0f) k = 1.0f;
	gHurtAccum = 0.0f;
	gLastHurtMs = t;
	if(HapticsLive()) {
		PlayHaptic(HC_HURT, k, 0.0f);
	} else {
		gHurtLow = (uint8_t)(200.0f * k);
		gHurtHigh = (uint8_t)(90.0f * k);
		gHurtUntilMs = t + 90 + (uint32_t)(90.0f * k);
	}
}

void
OnExplosion(float intensity, float pan)
{
	if(!gSettings.enabled || !gSettings.gameShake || intensity <= 0.02f) return;
	if(intensity > 1.0f) intensity = 1.0f;
	uint32_t t = NowMs();
	if(t < gBlastUntilMs && intensity <= gBlastLevel * 0.5f) return;   // a much bigger blast is still going
	gBlastLevel = intensity;
	gBlastStartMs = t;
	gBlastUntilMs = t + 300 + (uint32_t)(500.0f * intensity);
	PlayHaptic(HC_EXPLOSION, intensity, pan * 0.6f);   // no-op without audio haptics; HID path in ComposeEvents
}

void
OnRespray(uint8_t r, uint8_t g, uint8_t b)
{
	if(!gSettings.enabled || !gSettings.resprayFlash) return;
	gResprayCol = PaintToLed(r, g, b);
	gResprayMs = NowMs();
	gResprayActive = true;
	DSVERBOSE("respray: paint %d,%d,%d -> lightbar %.2f,%.2f,%.2f", r, g, b,
	          gResprayCol.r, gResprayCol.g, gResprayCol.b);
}

void
ResetFacts(Facts &f)
{
	memset(&f, 0, sizeof(f));
	f.health = 1.0f;
	f.fireTrigger = TRIG_NONE;
	f.aimTrigger = TRIG_NONE;
	f.accelTrigger = TRIG_NONE;
	f.brakeTrigger = TRIG_NONE;
}

// =====================================================================
// Pad management
// =====================================================================

// ---------------------------------------------------------------------
// Motion + touchpad state (PollInput)
// ---------------------------------------------------------------------
static bool gGyroOk = false;         // gyro sensor switched on for the open pad
static bool gGyroTried = false;
static float gGyroBias[3] = { 0.0f, 0.0f, 0.0f };
static double gStillSince = -1.0;    // seconds; -1 = moving
static bool gGyroCalibrated = false;
static float gGyroYaw = 0.0f, gGyroPitch = 0.0f;
static bool gGyroMoving = false;
static bool gGyroFrameOk = false;
static double gLastPoll = -1.0;
static TouchFrame gTouch;
static bool gTouchOk = false;
static bool gPrevDown[2] = { false, false };
static float gPrevX[2], gPrevY[2];
static bool gPrevClick = false;

static void
ResetInputState()
{
	gGyroOk = gGyroTried = gGyroCalibrated = gGyroMoving = gGyroFrameOk = false;
	gGyroBias[0] = gGyroBias[1] = gGyroBias[2] = 0.0f;
	gStillSince = gLastPoll = -1.0;
	gGyroYaw = gGyroPitch = 0.0f;
	memset(&gTouch, 0, sizeof(gTouch));
	gTouch.zoom = 1.0f;
	gTouchOk = false;
	gPrevDown[0] = gPrevDown[1] = gPrevClick = false;
}

static void
ClosePad()
{
	if(!gPad) return;
	ResetInputState();
	if(Audio::IsOpen()) Audio::Close();   // the USB audio device belongs to this pad
	gAudioRumbleMode = false;
	gNextAudioScanMs = 0;
	if(sdl::major == 3) sdl::CloseGamepad3(gPad);
	else if(sdl::major == 2) sdl::Close2(gPad);
	gPad = nullptr;
	gPadEffectsOk = false;
	gHaveSent = false;
}

static bool
PadStillConnected()
{
	if(!gPad) return false;
	if(sdl::major == 3) return sdl::GamepadConnected3(gPad);
	return sdl::GetAttached2(gPad) != 0;
}

static void
OnPadOpened(const char *name)
{
	snprintf(gPadName, sizeof(gPadName), "%s", name ? name : "DualSense");
	gPadEffectsOk = true;
	gHaveSent = false;
	gNeedTriggerSync = true;
	gReleased = false;
	gPadBluetooth = false;
	ResetInputState();
	if(sdl::major == 3 && sdl::GetGamepadConnectionState3)
		gPadBluetooth = sdl::GetGamepadConnectionState3(gPad) == 2; // SDL_JOYSTICK_CONNECTION_WIRELESS
	DSLOG("PS5 controller connected: \"%s\" (SDL %s%s)", gPadName, sdl::versionStr,
	      gPadBluetooth ? ", Bluetooth" : "");
}

static void
ScanForPad()
{
	if(sdl::major == 3) {
		int count = 0;
		uint32_t *ids = sdl::GetGamepads3(&count);
		if(!ids) return;
		for(int i = 0; i < count && !gPad; i++) {
			int type = sdl::GetGamepadTypeForID3(ids[i]);
			if(type != sdl::SDL3_GAMEPAD_TYPE_PS5) {
				if(!gWarnedNonPS5) {
					DSVERBOSE("gamepad id %u is type %d, not PS5", ids[i], type);
				}
				continue;
			}
			void *gp = sdl::OpenGamepad3(ids[i]);
			if(gp) {
				gPad = gp;
				OnPadOpened(sdl::GetGamepadName3(gp));
			} else {
				DSLOG("SDL_OpenGamepad failed: %s", sdl::GetError());
			}
		}
		if(count > 0 && !gPad && !gWarnedNonPS5) {
			gWarnedNonPS5 = true;
			DSLOG("%d gamepad(s) found but none reports as PS5. If this is a DualSense, close "
			      "Steam Input / DS4Windows / DSX (they make it look like an Xbox pad).", count);
		}
		sdl::Free(ids);
	} else if(sdl::major == 2) {
		int n = sdl::NumJoysticks2();
		int controllers = 0;
		for(int i = 0; i < n && !gPad; i++) {
			if(!sdl::IsGameController2(i)) continue;
			controllers++;
			if(sdl::TypeForIndex2(i) != sdl::SDL2_CONTROLLER_TYPE_PS5) continue;
			void *gc = sdl::Open2(i);
			if(gc) {
				gPad = gc;
				OnPadOpened(sdl::Name2(gc));
			} else {
				DSLOG("SDL_GameControllerOpen failed: %s", sdl::GetError());
			}
		}
		if(controllers > 0 && !gPad && !gWarnedNonPS5) {
			gWarnedNonPS5 = true;
			DSLOG("%d controller(s) found but none reports as PS5. If this is a DualSense, close "
			      "Steam Input / DS4Windows / DSX (they make it look like an Xbox pad).", controllers);
		}
	}
}

static bool
SendRaw(const DS5Effects &fx)
{
	if(!gPad || !gPadEffectsOk) return false;
	bool ok;
	if(sdl::major == 3) ok = sdl::SendGamepadEffect3(gPad, &fx, (int)sizeof(fx));
	else ok = sdl::SendEffect2(gPad, &fx, (int)sizeof(fx)) == 0;
	if(!ok) {
		gPadEffectsOk = false;
		DSLOG("sending effects failed: %s", sdl::GetError());
#if defined(__linux__)
		DSLOG("On Linux this usually means no read/write access to /dev/hidraw* for the DualSense. "
		      "Install a udev rule (see DualSenseFX notes), replug the pad, and close Steam if it holds the device.");
#elif defined(_WIN32)
		DSLOG("On Windows this usually means another program holds the DualSense exclusively "
		      "(DS4Windows/HidHide, or Steam Input). Close it or turn its PlayStation support off, then replug the pad.");
#elif defined(__APPLE__)
		DSLOG("On macOS this usually means another app holds the DualSense (Steam, PS Remote Play, DSX-style tools). "
		      "Quit it and replug the pad. Start reVC with SDL_JOYSTICK_MFI=0 to keep Apple's GameController path out of it.");
#endif
		DSLOG("effects disabled until the controller is reconnected");
	}
	return ok;
}

// =====================================================================
// Compositor (facts -> PadState)
// =====================================================================

static float
Pulse(uint32_t t, uint32_t periodMs, float lo, float hi)
{
	float ph = (float)(t % periodMs) / (float)periodMs;
	float s = 0.5f - 0.5f * cosf(ph * 6.2831853f);
	return Lerp(lo, hi, s);
}

static Rgb
HealthColour(float h, uint32_t t)
{
	// h is health/100 (not /max), so 100%-completion's 200 HP is green down to the same
	// absolute values a normal 100-HP Tommy would see turn amber/red
	h = Clamp01(h);
	Rgb c;
	if(h >= 0.5f)
		c = Mix(COL_AMBER, COL_GREEN, Clamp01((h - 0.5f) / 0.25f)); // full green from 75 HP
	else if(h >= 0.15f)
		c = Mix(COL_RED, COL_AMBER, (h - 0.15f) / 0.35f);
	else
		c = COL_RED;
	if(h < 0.25f)  // critical: slow pulse, faster as it drops
		c = Scale(c, Pulse(t, h < 0.1f ? 700 : 1200, 0.15f, 1.0f));
	return c;
}

// Armour: every 2.5 s a 450 ms cyan sweep rises and falls over the health colour.
// More armour = a stronger sweep. No armour = no sweep.
static Rgb
ArmourGlint(Rgb base, float armour, uint32_t t)
{
	armour = Clamp01(armour);
	if(armour <= 0.0f) return base;
	const uint32_t period = 2500, sweep = 450;
	uint32_t ph = t % period;
	if(ph >= sweep) return base;
	float bell = sinf((float)ph / (float)sweep * 3.14159265f);
	return Mix(base, COL_ARMOUR, bell * (0.35f + 0.6f * armour));
}

// Menus: slow Vice City neon cycle, eased between keys (~14 s per loop)
static Rgb
ViceCityCycle(uint32_t t)
{
	static const Rgb keys[] = {
		{ 1.00f, 0.08f, 0.55f },  // hot pink
		{ 1.00f, 0.32f, 0.30f },  // coral
		{ 1.00f, 0.10f, 0.35f },  // rose
		{ 0.85f, 0.05f, 0.90f },  // magenta
		{ 0.50f, 0.08f, 1.00f },  // violet
		{ 0.95f, 0.20f, 0.70f },  // orchid pink
		{ 1.00f, 0.40f, 0.42f },  // sunset coral
		{ 0.70f, 0.10f, 0.95f },  // purple
	};
	const int n = (int)(sizeof(keys) / sizeof(keys[0]));
	const uint32_t step = 1800;
	uint32_t i = (t / step) % n;
	float u = (float)(t % step) / (float)step;
	u = u * u * (3.0f - 2.0f * u); // smoothstep
	return Mix(keys[i], keys[(i + 1) % n], u);
}

// red / blue alternating with a short dark gap after each colour
static Rgb
PoliceFlash(uint32_t t, uint32_t cycleMs, Rgb a, Rgb b)
{
	float ph = (float)(t % cycleMs) / (float)cycleMs;
	if(ph < 0.40f) return a;
	if(ph < 0.50f) return COL_BLACK;
	if(ph < 0.90f) return b;
	return COL_BLACK;
}

// Malibu Club dance floor: an unhurried 80s groove, 105 BPM. Every beat hits a new vivid
// colour that decays, with an extra hit on the off-beat of beats 2 and 4; the player LEDs
// step through a pattern (one step per beat, a new pattern every 2 bars); the last two
// beats of every 8th bar are a white strobe.
static const uint32_t DISCO_BEAT_MS = 571;                     // 105 BPM
static const uint32_t DISCO_LED_STEP_MS = DISCO_BEAT_MS;       // one LED step per beat
static const uint32_t DISCO_STROBE_MS = DISCO_BEAT_MS / 4;     // ~143 ms on / off

// Player LED patterns, LEDs left to right = bits 0x01 0x02 0x04 0x08 0x10
static const uint8_t kLedCentreOut[] = { 0x04, 0x0A, 0x11, 0x00 };
static const uint8_t kLedSweepLR[]   = { 0x01, 0x02, 0x04, 0x08, 0x10, 0x00 };
static const uint8_t kLedEdgesIn[]   = { 0x11, 0x0A, 0x04, 0x00 };
static const uint8_t kLedSweepRL[]   = { 0x10, 0x08, 0x04, 0x02, 0x01, 0x00 };
static const uint8_t kLedPingPong[]  = { 0x01, 0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02 };
static const uint8_t kLedFill[]      = { 0x01, 0x03, 0x07, 0x0F, 0x1F, 0x1E, 0x1C, 0x18, 0x10, 0x00 };
static const uint8_t kLedAlternate[] = { 0x15, 0x0A };

struct LedPattern
{
	const uint8_t *steps;
	int count;
};
#define LED_PATTERN(a) { a, (int)(sizeof(a) / sizeof(a[0])) }
static const LedPattern gLedPatterns[] = {
	LED_PATTERN(kLedCentreOut), LED_PATTERN(kLedSweepLR), LED_PATTERN(kLedEdgesIn),
	LED_PATTERN(kLedSweepRL), LED_PATTERN(kLedPingPong), LED_PATTERN(kLedFill),
	LED_PATTERN(kLedAlternate),
};
#undef LED_PATTERN

static int
DiscoColourIndex(uint32_t beat, int n)
{
	uint32_t h = beat + 0x9E3779B9u;   // integer hash (lowbias32)
	h ^= h >> 16; h *= 0x7FEB352Du;
	h ^= h >> 15; h *= 0x846CA68Bu;
	h ^= h >> 16;
	return (int)(h % (uint32_t)n);
}

static Rgb
DiscoLights(uint32_t t, uint8_t *leds)
{
	static const Rgb pal[] = {
		{ 1.00f, 0.05f, 0.60f },  // hot pink
		{ 0.00f, 0.85f, 1.00f },  // cyan
		{ 0.55f, 0.08f, 1.00f },  // violet
		{ 0.35f, 1.00f, 0.08f },  // lime
		{ 1.00f, 0.00f, 1.00f },  // magenta
		{ 1.00f, 0.40f, 0.00f },  // orange
		{ 0.08f, 0.20f, 1.00f },  // electric blue
		{ 1.00f, 0.85f, 0.05f },  // yellow
		{ 1.00f, 0.05f, 0.10f },  // red
	};
	const int n = (int)(sizeof(pal) / sizeof(pal[0]));
	uint32_t beat = t / DISCO_BEAT_MS;
	uint32_t inBeat = t % DISCO_BEAT_MS;
	float ph = (float)inBeat / (float)DISCO_BEAT_MS;
	uint32_t bar = beat / 4;

	if((bar % 8) == 7 && (beat % 4) >= 2) {
		bool on = ((inBeat / DISCO_STROBE_MS) % 2) == 0;
		*leds = on ? 0x1F : 0x00;
		return on ? COL_WHITE : COL_BLACK;
	}

	// a new random colour every beat, never the same one twice in a row
	static uint32_t lastBeat = 0xFFFFFFFFu;
	static int idx = 0;
	if(beat != lastBeat) {
		idx = (idx + 1 + DiscoColourIndex(beat, n - 1)) % n;
		lastBeat = beat;
	}
	float env = 0.18f + 0.82f * expf(-ph * 4.5f);
	if((beat % 2) == 1 && ph >= 0.5f)
		env = fmaxf(env, 0.18f + 0.55f * expf(-(ph - 0.5f) * 7.0f));

	// a new LED pattern every 2 bars, each starting from its first step
	const int nPatterns = (int)(sizeof(gLedPatterns) / sizeof(gLedPatterns[0]));
	const LedPattern &lp = gLedPatterns[(bar / 2) % nPatterns];
	uint32_t sincePattern = (beat - (bar / 2) * 8) * DISCO_BEAT_MS + inBeat;
	*leds = lp.steps[(sincePattern / DISCO_LED_STEP_MS) % lp.count];
	return Scale(pal[idx], env);
}

// Player LED bits: 0x01 and 0x10 are the outer pair, 0x02 and 0x08 the inner pair,
// 0x04 the centre. Grow symmetrically from the centre, like the PS5's own
// player indicator (same patterns SDL and the Linux driver use for players 1-5).
static uint8_t
StarLeds(int stars)
{
	static const uint8_t fill[6] = { 0x00, 0x04, 0x0A, 0x15, 0x1B, 0x1F };
	return fill[ClampI(stars, 0, 5)];
}

// ---------------------------------------------------------------------
// Phase 2: weapon triggers + weapon rumble
//
// Effects follow what the game actually does, not the button:
//  - automatic weapons vibrate only while shots are really coming out
//    (shot = ammo went down), so a minigun stays quiet while it spins up
//  - "click" weapons kick the trigger back on every shot, so a held shotgun
//    still thumps on each refire
//  - chainsaw buzzes only while the attack animation runs
//  - melee kicks when the hit connects
// ---------------------------------------------------------------------

enum FeelKind { FEEL_OFF, FEEL_FEEDBACK, FEEL_SNAP, FEEL_VIBRATE };

struct WeaponFeel
{
	const char *name;
	int kind;
	int a, b, c;      // FEEDBACK: pos, strength | SNAP: start, end, strength | VIBRATE: pos, amplitude, default Hz
	int aim;          // tension on the aim trigger (0..8)
	int kick;         // trigger kick strength on each shot / hit (0..8)
	uint8_t shotLow, shotHigh; uint16_t shotMs;   // rumble burst per shot / hit
	uint8_t contLow, contHigh;                    // rumble while firing continuously
};

// Tuning table, indexed by WeaponClass. Strengths/amplitudes 1..8 before scaling, rumble 0..255.
static const WeaponFeel gWeaponFeel[WC_COUNT] = {
	//  name            kind           a  b  c   aim kick  shotL shotH ms   contL contH
	{ "none",          FEEL_OFF,      0, 0, 0,  0,  0,    0,    0,   0,   0,    0 },
	{ "melee",         FEEL_SNAP,     2, 4, 5,  0,  6,  170,   70,  90,   0,    0 },
	{ "chainsaw",      FEEL_VIBRATE,  1, 7, 45, 0,  8,  220,  220, 120,  90,  190 },
	{ "thrown",        FEEL_FEEDBACK, 1, 5, 0,  3,  0,   70,   40,  60,   0,    0 },
	{ "detonator",     FEEL_SNAP,     4, 6, 6,  0,  0,    0,   60,  40,   0,    0 },
	{ "camera",        FEEL_SNAP,     3, 5, 4,  3,  0,    0,   70,  40,   0,    0 },
	{ "pistol",        FEEL_SNAP,     2, 5, 6,  3,  6,  100,  180,  70,   0,    0 },
	{ "revolver",      FEEL_SNAP,     3, 6, 8,  3,  8,  160,  210,  90,   0,    0 },
	{ "shotgun",       FEEL_SNAP,     3, 7, 8,  4,  8,  255,  190, 150,   0,    0 },
	{ "auto shotgun",  FEEL_SNAP,     3, 6, 7,  4,  8,  230,  180, 120,   0,    0 },
	{ "sniper",        FEEL_SNAP,     3, 6, 7,  3,  8,  210,  190, 120,   0,    0 },
	{ "rocket",        FEEL_SNAP,     4, 7, 8,  4,  8,  255,  130, 260,   0,    0 },
	{ "smg",           FEEL_VIBRATE,  1, 6, 14, 3,  0,   60,  160,  45,  45,  130 },
	{ "rifle",         FEEL_VIBRATE,  1, 7, 10, 3,  0,   90,  180,  55,  55,  140 },
	{ "machine gun",   FEEL_VIBRATE,  1, 8, 11, 4,  0,  130,  210,  60,  75,  170 },
	{ "minigun",       FEEL_VIBRATE,  1, 8, 25, 4,  0,    0,    0,   0, 120,  240 },
	{ "flamethrower",  FEEL_VIBRATE,  1, 4, 30, 3,  0,    0,    0,   0,  35,  100 },
};

const char *
WeaponClassName(int wc)
{
	return wc >= 0 && wc < WC_COUNT ? gWeaponFeel[wc].name : "?";
}

// strength 1..8 scaled by the trigger strength setting; never rounds a non-zero effect away
static int
ScaleForce(int v)
{
	if(v <= 0) return 0;
	int pct = ClampI(gSettings.triggerStrength, 0, 200);
	if(pct == 0) return 0;
	return ClampI((v * pct + 50) / 100, 1, 8);
}

static uint8_t
ScaleRumble(int v)
{
	if(v <= 0) return 0;
	return (uint8_t)ClampI((v * ClampI(gSettings.rumbleStrength, 0, 200) + 50) / 100, 0, 255);
}

// Event tracking (counters come from the game, cumulative)
static bool gCountersInit = false;
static int gSeenShots = 0, gSeenHits = 0;
static int gTestShots = 0;          // debug "simulate shot"
static uint32_t gLastShotMs = 0;    // last real (or simulated) shot
static bool gHaveShot = false;
static uint32_t gKickUntilMs = 0;
static int gKickStrength = 0;
static uint32_t gBurstUntilMs = 0;
static uint8_t gBurstLow = 0, gBurstHigh = 0;
static int gPrevWeaponClass = -1;

static const uint32_t KICK_MS = 90;

// A shot or a melee hit: trigger kick, plus either a haptic cue (USB audio) or a rumble burst.
static void
StartBurst(const WeaponFeel &feel, uint32_t t, bool hit, int wc, int fireSide, bool active)
{
	if(feel.kick > 0) {
		gKickStrength = feel.kick;
		gKickUntilMs = t + KICK_MS;
	}
	int cue = hit ? (int)HC_MELEE_HIT : (int)gWeaponCue[wc];
	if(cue != HC_NONE && HapticsLive()) {
		if(active && gSettings.rumble)
			PlayHaptic(cue, 1.0f, hit ? 0.0f : SidePan(fireSide));
		return;   // the cue replaces the rumble burst
	}
	if(feel.shotMs > 0 && (feel.shotLow || feel.shotHigh)) {
		gBurstLow = feel.shotLow;
		gBurstHigh = feel.shotHigh;
		gBurstUntilMs = t + feel.shotMs + (hit ? 30 : 0);
	}
}

static void
ComposeWeapons(const Facts &f, uint32_t t, PadState &out)
{
	out.left = TriggerOff();
	out.right = TriggerOff();
	out.rumbleLow = out.rumbleHigh = 0;
	gPressPoint[0] = gPressPoint[1] = DEFAULT_PRESS_POINT;

	int wc = f.weaponClass;
	int fireSide = f.fireTrigger;
	int aimSide = f.aimTrigger;
	bool clipEmpty = f.clipEmpty;
	bool attacking = f.attacking;
	float spin = f.gunSpin;
	float rateHz = f.fireRateHz;
	bool testing = gSettings.testWeapon > 0 && gSettings.testWeapon < WC_COUNT;

	if(testing) {
		// debug: feel a profile anywhere, fire on R2, aim on L2
		wc = gSettings.testWeapon;
		fireSide = TRIG_RIGHT;
		aimSide = TRIG_LEFT;
		clipEmpty = false;
		attacking = gSettings.testFiring;
		spin = gSettings.testFiring ? 1.0f : 0.0f;
		rateHz = 0.0f;
	}
	if(wc < 0 || wc >= WC_COUNT) wc = WC_NONE;
	const WeaponFeel &feel = gWeaponFeel[wc];
	bool active = testing ||
	              (f.inGame && !f.paused && f.wastedBusted == WB_PLAYING && f.controlsEnabled && f.vehicleKind == VK_NONE);

	// --- events: new shots / melee hits since last tick ---
	if(!gCountersInit || wc != gPrevWeaponClass) {
		gSeenShots = f.shotCount;
		gSeenHits = f.meleeHitCount;
		gCountersInit = true;
		gPrevWeaponClass = wc;
		gHaveShot = false;
		gKickUntilMs = gBurstUntilMs = 0;
	}
	if(f.shotCount != gSeenShots || gTestShots > 0) {
		gSeenShots = f.shotCount;
		gTestShots = 0;
		gLastShotMs = t;
		gHaveShot = true;
		StartBurst(feel, t, false, wc, fireSide, active);
	}
	if(f.meleeHitCount != gSeenHits) {
		gSeenHits = f.meleeHitCount;
		// fists and melee weapons report their hits through EV_PUNCH/MELEE_LANDED (CPed::FightHitPed);
		// only the chainsaw's contact comes this way
		if(wc == WC_CHAINSAW) StartBurst(feel, t, true, wc, fireSide, active);
	}
	if(testing && gSettings.testFiring && feel.kind == FEEL_VIBRATE) {
		gLastShotMs = t;   // simulated continuous fire
		gHaveShot = true;
	}

	// a fist / kick / melee weapon hit landed since the last tick
	if(gPendingMelee > 0.0f) {
		float k = gPendingMelee;
		bool armed = gPendingMeleeArmed;
		gPendingMelee = 0.0f;
		if(active) {
			gKickStrength = armed ? 6 : 5;
			gKickUntilMs = t + KICK_MS;
			if(gSettings.rumble) {
				if(HapticsLive()) {
					PlayHaptic(armed ? HC_MELEE_HIT : HC_PUNCH, k, 0.0f);
				} else {
					gBurstLow = (uint8_t)((armed ? 170.0f : 150.0f) * k);
					gBurstHigh = (uint8_t)((armed ? 70.0f : 60.0f) * k);
					gBurstUntilMs = t + 90;
				}
			}
		}
	}

	if(!active) return;
	if(wc == WC_NONE) {
		// unarmed: no trigger feel, just the punch kick and its rumble
		if(gSettings.rumble && t < gBurstUntilMs) {
			out.rumbleLow = ScaleRumble(gBurstLow);
			out.rumbleHigh = ScaleRumble(gBurstHigh);
		}
		if(gSettings.triggers && t < gKickUntilMs && (fireSide == TRIG_LEFT || fireSide == TRIG_RIGHT)) {
			TriggerEffect kick = TriggerFeedback(0, ScaleForce(gKickStrength));
			if(fireSide == TRIG_LEFT) out.left = kick;
			else out.right = kick;
		}
		return;
	}

	int hz = rateHz > 0.0f ? (int)(rateHz + 0.5f) : feel.c;
	if(wc == WC_CHAINSAW || wc == WC_FLAMETHROWER) hz = feel.c; // engines/flames: fixed buzz
	hz = ClampI(hz, 3, 60);
	// "firing" = a shot within ~2 shot intervals
	uint32_t window = (uint32_t)ClampI(2000 / hz, 120, 400);
	bool firing = gHaveShot && t - gLastShotMs < window;
	if(wc == WC_CHAINSAW) firing = attacking;

	// --- rumble ---
	if(gSettings.rumble) {
		int lo = 0, hi = 0;
		if(firing && feel.kind == FEEL_VIBRATE) {
			lo = feel.contLow;
			hi = feel.contHigh;
			if(gWeaponCue[wc] != HC_NONE && HapticsLive()) {
				// every shot already has its own cue; keep only a bed of buzz under them
				lo = lo * 35 / 100;
				hi = hi * 35 / 100;
			}
		}
		if(wc == WC_MINIGUN && !firing && spin > 0.02f) { lo = (int)(30 * spin); hi = (int)(110 * spin); }
		if(t < gBurstUntilMs) { lo = lo > gBurstLow ? lo : gBurstLow; hi = hi > gBurstHigh ? hi : gBurstHigh; }
		out.rumbleLow = ScaleRumble(lo);
		out.rumbleHigh = ScaleRumble(hi);
	}

	if(!gSettings.triggers) return;

	bool limp = clipEmpty && wc >= WC_PISTOL;  // empty clip / reloading: trigger goes slack
	TriggerEffect fire = TriggerOff();
	float press = DEFAULT_PRESS_POINT;
	bool kicking = t < gKickUntilMs && !limp;

	if(kicking) {
		// push the trigger back against the finger for a moment
		fire = TriggerFeedback(0, ScaleForce(gKickStrength));
	} else if(!limp) {
		switch(feel.kind) {
		case FEEL_FEEDBACK:
			fire = TriggerFeedback(feel.a, ScaleForce(feel.b));
			break;
		case FEEL_SNAP:
			fire = TriggerWeapon(feel.a, feel.b, ScaleForce(feel.c));
			// the resistance breaks as the trigger enters the end zone; fire there
			press = ((float)feel.b + 0.3f) / 10.0f + (float)ClampI(gSettings.snapOffset, -20, 20) / 100.0f;
			if(press < DEFAULT_PRESS_POINT) press = DEFAULT_PRESS_POINT;
			if(press > 0.9f) press = 0.9f;
			break;
		case FEEL_VIBRATE:
			if(firing)
				fire = TriggerVibration(feel.a, ScaleForce(feel.b), hz);
			else if(wc == WC_MINIGUN && spin > 0.02f)
				fire = TriggerVibration(feel.a, ScaleForce(1 + (int)(2.0f * spin)), 12 + (int)(18.0f * spin)); // spin-up hum
			else
				fire = TriggerFeedback(feel.a, ScaleForce(2)); // loaded, waiting for the first shot
			break;
		default:
			break;
		}
	}

	TriggerEffect aim = feel.aim > 0 ? TriggerFeedback(2, ScaleForce(feel.aim)) : TriggerOff();

	TriggerEffect *slot[2] = { &out.left, &out.right };
	if(aimSide == TRIG_LEFT || aimSide == TRIG_RIGHT)
		*slot[aimSide] = aim;
	if(fireSide == TRIG_LEFT || fireSide == TRIG_RIGHT) {
		*slot[fireSide] = fire; // fire wins if both actions share a trigger
		if(gSettings.fireSync && feel.kind == FEEL_SNAP && !limp) {
			// keep the click press point during a kick too, so the press state doesn't jump
			if(kicking)
				press = ((float)feel.b + 0.3f) / 10.0f + (float)ClampI(gSettings.snapOffset, -20, 20) / 100.0f;
			gPressPoint[fireSide] = press < DEFAULT_PRESS_POINT ? DEFAULT_PRESS_POINT : (press > 0.9f ? 0.9f : press);
		}
	}
}

void
SimulateShot()
{
	gTestShots++;
}

// ---------------------------------------------------------------------
// Phase 3: vehicles
// ---------------------------------------------------------------------

static uint32_t gSirenTickMs = 0;
static int gSirenTicks = 0;   // 2 = switched on, 1 = switched off
static bool gWasAirborne = false;
static uint32_t gAirStartMs = 0;
static uint32_t gLandUntilMs = 0;
static uint8_t gLandLow = 0, gLandHigh = 0;

static void
MaxRumble(PadState &out, int lo, int hi)
{
	uint8_t l = ScaleRumble(lo), h = ScaleRumble(hi);
	if(l > out.rumbleLow) out.rumbleLow = l;
	if(h > out.rumbleHigh) out.rumbleHigh = h;
}

// ABS: only on a (nearly) full brake press. The trigger gets a faint buzz in its last
// part of travel; the pumping is felt as rumble / haptic pulses.
static const float ABS_FULL_PRESS = 0.92f;
static const int ABS_TRIGGER_ZONE = 7;     // 0..9: where on the trigger's travel the buzz starts
static const int ABS_TRIGGER_HZ = 8;
static const uint32_t ABS_PULSE_MS = 60;   // 60 ms on / 60 ms off

static void
ComposeVehicle(const Facts &f, uint32_t t, PadState &out)
{
	bool driving = f.inGame && !f.paused && f.wastedBusted == WB_PLAYING && f.controlsEnabled &&
	               f.vehicleKind != VK_NONE && gSettings.testWeapon == 0;
	if(!driving) {
		gWasAirborne = false;
		return;
	}
	int vk = f.vehicleKind;
	bool wheeled = vk == VK_CAR || vk == VK_BIKE;
	float sr = f.speedRatio < 0.0f ? 0.0f : (f.speedRatio > 1.0f ? 1.0f : f.speedRatio);

	// --- landing detection (cars and bikes) ---
	bool air = wheeled && f.airborne;
	if(air && !gWasAirborne) gAirStartMs = t;
	if(!air && gWasAirborne) {
		uint32_t airMs = t - gAirStartMs;
		if(airMs > 250) {
			int k = ClampI(90 + (int)(airMs / 6), 90, 255);
			if(HapticsLive()) {
				if(gSettings.vehicleRumble) PlayHaptic(HC_LANDING, (float)k / 255.0f, 0.0f);
			} else {
				gLandLow = (uint8_t)k;
				gLandHigh = (uint8_t)(k / 2);
				gLandUntilMs = t + ClampI(100 + (int)(airMs / 8), 100, 300);
			}
		}
	}
	gWasAirborne = air;

	// --- triggers ---
	if(gSettings.triggers && gSettings.vehicleTriggers) {
		TriggerEffect gas = TriggerOff(), brk = TriggerOff();
		if(f.wrecked) {
			gas = TriggerFeedback(0, ScaleForce(8));          // dead engine: pedal won't go
			brk = TriggerFeedback(0, ScaleForce(6));
		} else if(air) {
			// wheels in the air: both pedals go slack
		} else {
			switch(vk) {
			case VK_CAR:
			case VK_BIKE: {
				int maxGas = vk == VK_BIKE ? 5 : 7;
				int gasForce = ClampI(2 + (int)(3.0f * f.engineLoad + 2.0f * sr + 0.5f), 1, maxGas);
				if(f.wheelSpin && f.throttle > 0.6f)
					gas = TriggerVibration(1, ScaleForce(vk == VK_BIKE ? 3 : 4), 35);  // tyres losing grip
				else if(f.twoStageThrottle)
					// free light zone, then a wall that clicks through to full throttle
					gas = TriggerWeapon(THROTTLE_WALL_START, THROTTLE_WALL_END, ScaleForce(ClampI(gasForce + 1, 3, 8)));
				else
					gas = TriggerFeedback(1, ScaleForce(gasForce));
				if(f.wheelLock && !f.reversing && f.brake >= ABS_FULL_PRESS)
					// ABS: only a faint buzz deep in the travel; the pumping itself is in the rumble / haptics below
					brk = TriggerVibration(ABS_TRIGGER_ZONE, ScaleForce(1), ABS_TRIGGER_HZ);
				else if(f.reversing || sr < 0.05f)
					brk = TriggerFeedback(1, ScaleForce(1));                          // reverse: light
				else
					brk = TriggerFeedback(1, ScaleForce(ClampI(2 + (int)(5.0f * sr + 0.5f), 1, vk == VK_BIKE ? 5 : 7)));
				break;
			}
			case VK_BOAT:
				if(f.twoStageThrottle)
					gas = TriggerWeapon(THROTTLE_WALL_START, THROTTLE_WALL_END, ScaleForce(3 + (int)(2.0f * sr + 0.5f)));
				else
					gas = TriggerFeedback(1, ScaleForce(2 + (int)(3.0f * sr + 0.5f)));
				brk = TriggerFeedback(1, ScaleForce(2));
				break;
			case VK_HELI:
				gas = TriggerFeedback(1, ScaleForce(3));  // collective up
				brk = TriggerFeedback(1, ScaleForce(2));  // down
				break;
			case VK_PLANE:
				gas = TriggerFeedback(1, ScaleForce(3 + (int)(2.0f * sr + 0.5f)));
				brk = TriggerFeedback(1, ScaleForce(2));
				break;
			default:
				break;
			}
		}
		TriggerEffect *slot[2] = { &out.left, &out.right };
		if(f.brakeTrigger == TRIG_LEFT || f.brakeTrigger == TRIG_RIGHT) *slot[f.brakeTrigger] = brk;
		if(f.accelTrigger == TRIG_LEFT || f.accelTrigger == TRIG_RIGHT) *slot[f.accelTrigger] = gas;
	}

	// --- rumble ---
	if(gSettings.vehicleRumble) {
		if(t < gLandUntilMs) MaxRumble(out, gLandLow, gLandHigh);
		if(!air && wheeled) {
			if(f.wheelLock && sr > 0.05f && f.brake >= ABS_FULL_PRESS && !f.reversing) {
				// ABS pumping on a full press: short pulses (~8 a second) that grow with speed,
				// mostly on the big (left) motor / actuator
				if((t / ABS_PULSE_MS) % 2 == 0)
					MaxRumble(out, (int)(70.0f * (0.5f + 0.5f * sr)), (int)(25.0f * (0.5f + 0.5f * sr)));
			} else if(f.wheelLock && sr > 0.05f) {
				// locked wheels scrubbing: grows with how hard you brake and how fast you go
				MaxRumble(out, (int)((10.0f + 25.0f * f.brake) * (0.4f + 0.6f * sr)), (int)((28.0f + 50.0f * f.brake) * (0.4f + 0.6f * sr)));
			}
			else if(f.skidding && sr > 0.15f && f.brake < 0.1f)
				MaxRumble(out, 20, (int)(40.0f + 50.0f * sr));                  // sliding / drifting
			if(f.wheelSpin && f.throttle > 0.3f) MaxRumble(out, 60, 50);      // wheelspin
		}
		if(f.wrecked) MaxRumble(out, (t / 120) % 2 ? 70 : 30, 20);           // burning wreck
	}
	// siren switched: tick-tick for on, one tick for off (70 ms ticks, 70 ms apart)
	if(gSirenTicks > 0) {
		uint32_t el = t - gSirenTickMs;
		bool on = el < 70 || (gSirenTicks == 2 && el >= 140 && el < 210);
		if(on) MaxRumble(out, 60, 170);
		if(el >= (gSirenTicks == 2 ? 210u : 70u)) gSirenTicks = 0;
	}
}

// The game's own CPad::StartShake requests: crashes, explosions, gunfire nearby...
static void
ComposeGameShake(const Facts &f, uint32_t t, PadState &out)
{
	if(!gSettings.gameShake || f.gameShake <= 0 || !f.inGame || f.paused) return;
	if(t < gBlastUntilMs) return;   // our own explosion feedback is playing instead
	MaxRumble(out, f.gameShake, (f.gameShake * 3) / 5);
}

// Classic-rumble side of the Phase 4 one-shots (audio haptics play cues instead)
static void
ComposeEvents(const Facts &f, uint32_t t, PadState &out)
{
	if(!f.inGame || f.paused) return;
	if(t < gHurtUntilMs) MaxRumble(out, gHurtLow, gHurtHigh);
	if(t < gBlastUntilMs && !HapticsLive()) {
		float k = gBlastLevel * (1.0f - (float)(t - gBlastStartMs) / (float)(gBlastUntilMs - gBlastStartMs));
		if(k > 0.0f) MaxRumble(out, (int)(255.0f * k), (int)(150.0f * k));
	}
}

// ---------------------------------------------------------------------
// Phase 4: engine haptics (audio haptics only)
// ---------------------------------------------------------------------

struct EngineFeel
{
	float ampIdle, ampMax;     // 0..1 at idle / full load
	float hzIdle, hzMax;       // carrier, follows rpm
	float lopeIdle, lopeMax;   // firing-pulse depth at idle / redline (smooths out with revs)
	float lopeHzIdle, lopeHzMax;
	float skew;                // second pulse position (0.5 even, ~0.3 V-twin "potato")
	float noise;
};

// indexed by EngineKind. Kept low on purpose: this plays for minutes at a time, and strong
// continuous vibration numbs the hands. Adaptation (below) lowers it further when cruising.
static const EngineFeel gEngineFeel[] = {
	//  amp idle/max   hz idle/max   lope idle/max  lopeHz idle/max  skew   noise
	{ 0.00f, 0.00f,    50,  50,      0.00f, 0.00f,   10, 10,        0.50f, 0.00f },  // none / electric
	{ 0.06f, 0.14f,    45, 120,      0.25f, 0.05f,   12, 40,        0.50f, 0.10f },  // car
	{ 0.11f, 0.20f,    38,  85,      0.40f, 0.15f,    9, 25,        0.50f, 0.20f },  // diesel
	{ 0.10f, 0.22f,    60, 190,      0.20f, 0.05f,   18, 60,        0.50f, 0.10f },  // sport bike
	{ 0.30f, 0.45f,    40,  80,      0.85f, 0.45f,  5.5f, 14,       0.32f, 0.15f },  // chopper (V-twin)
	{ 0.07f, 0.15f,    90, 190,      0.15f, 0.05f,   25, 60,        0.50f, 0.25f },  // scooter
	{ 0.09f, 0.20f,    45, 110,      0.20f, 0.10f,   10, 30,        0.50f, 0.35f },  // boat
	{ 0.12f, 0.18f,    55,  70,      0.60f, 0.50f,   11, 15,        0.50f, 0.15f },  // heli: rotor thump
	{ 0.09f, 0.18f,    60, 150,      0.15f, 0.10f,   20, 50,        0.50f, 0.15f },  // plane
};
static_assert(sizeof(gEngineFeel) / sizeof(gEngineFeel[0]) == EK_COUNT, "gEngineFeel must have one entry per EngineKind");

// Adaptation: like the hands themselves, stop "hearing" a steady buzz. Each throttle change,
// gear change or rev swing refreshes it; when cruising it settles to ENGINE_SETTLED of its level.
static const float ENGINE_SETTLED = 0.45f;
static const float ENGINE_SETTLE_TAU_S = 2.5f;
static float gEngineFresh = 1.0f;     // 0..1
static float gEnginePrevLoad = 0.0f, gEnginePrevRpm = 0.0f;
static bool gEngineWasOn = false;

static void
UpdateEngine(const Facts &f)
{
	Audio::Engine e = { 0.0f, 50.0f, 0.0f, 10.0f, 0.5f, 0.0f };
	bool driving = f.inGame && !f.paused && f.wastedBusted == WB_PLAYING && f.vehicleKind != VK_NONE &&
	               f.engineOn && !f.wrecked && gSettings.engineBuzz && gSettings.testWeapon == 0;
	int kind = f.engineKind;
	if(driving && kind > EK_NONE && kind < EK_COUNT) {
		const EngineFeel &ef = gEngineFeel[kind];
		float rpm = Clamp01(f.engineRpm);
		float load = Clamp01(0.6f * rpm + 0.4f * f.throttle);
		if(!gEngineWasOn) {
			gEngineFresh = 1.0f;   // getting in / starting up is felt in full
			gEnginePrevLoad = load;
			gEnginePrevRpm = rpm;
		}
		float change = fabsf(load - gEnginePrevLoad) * 8.0f + fabsf(rpm - gEnginePrevRpm) * 4.0f;
		gEngineFresh *= expf(-(float)TICK_MS / 1000.0f / ENGINE_SETTLE_TAU_S);
		if(change > gEngineFresh) gEngineFresh = change > 1.0f ? 1.0f : change;
		gEnginePrevLoad = load;
		gEnginePrevRpm = rpm;
		float adapt = ENGINE_SETTLED + (1.0f - ENGINE_SETTLED) * gEngineFresh;
		e.amp = Lerp(ef.ampIdle, ef.ampMax, load) * adapt * (float)ClampI(gSettings.engineStrength, 0, 200) / 100.0f;
		e.hz = Lerp(ef.hzIdle, ef.hzMax, rpm);
		e.lope = Lerp(ef.lopeIdle, ef.lopeMax, rpm);
		e.lopeHz = Lerp(ef.lopeHzIdle, ef.lopeHzMax, rpm);
		e.lopeSkew = ef.skew;
		e.noise = ef.noise;
	}
	gEngineWasOn = e.amp > 0.0f;
	Audio::SetEngine(e);
}

static void
Compose(const Facts &fIn, uint32_t t, PadState &out)
{
	Facts f = fIn;

	// previews override the relevant facts for a few seconds
	if(gPreview != PREVIEW_NONE) {
		uint32_t el = t - gPreviewStartMs;
		if(el > (gPreview == PREVIEW_CLUB ? 16000u : 4500u)) gPreview = PREVIEW_NONE;
		else {
			f.inGame = true;
			f.paused = false;
			if(gPreview == PREVIEW_WASTED) f.wastedBusted = WB_WASTED;
			if(gPreview == PREVIEW_BUSTED) f.wastedBusted = WB_BUSTED;
			if(gPreview == PREVIEW_CLUB) { f.inClub = true; f.vehicleKind = VK_NONE; }
		}
	}

	// wasted/busted edge detection
	if(f.wastedBusted != gPrevWB) {
		gPrevWB = f.wastedBusted;
		gWBStartMs = t;
	}

	Rgb col = COL_BLACK;
	uint8_t leds = 0;

	if(!f.inGame || f.paused) {
		col = ViceCityCycle(t);
	} else if(f.wastedBusted == WB_WASTED) {
		uint32_t el = t - gWBStartMs;
		if(el < 300) col = COL_RED;
		else col = Scale(COL_RED, 1.0f - Clamp01((float)(el - 300) / 2500.0f));
	} else if(f.wastedBusted == WB_BUSTED) {
		uint32_t el = t - gWBStartMs;
		if(el < 1200) col = COL_BLUE;
		else col = Scale(COL_BLUE, 1.0f - Clamp01((float)(el - 1200) / 1500.0f));
	} else {
		int stars = ClampI(f.wantedLevel, 0, 6);
		uint8_t discoLeds = 0;
		bool useDiscoLeds = false;
		if(stars >= 6) {
			// fast strobe, every 4th flash white
			uint32_t step = (t / 70) % 8;
			switch(step) {
			case 0: col = COL_RED; break;
			case 2: col = COL_BLUE; break;
			case 4: col = COL_RED; break;
			case 6: col = COL_WHITE; break;
			default: col = COL_BLACK; break;
			}
			leds = ((t / 120) % 2) ? 0x1F : 0x00;
		} else {
			if(stars >= 2) {
				uint32_t cycle = 900 - (uint32_t)(stars - 2) * 150; // 900, 750, 600, 450 ms
				col = PoliceFlash(t, cycle, COL_RED, COL_BLUE);
			} else if(f.vehicleKind != VK_NONE && f.sirenOn && f.vehicleRole == VR_POLICE) {
				col = PoliceFlash(t, 800, COL_RED, COL_BLUE);
			} else if(f.vehicleKind != VK_NONE && f.sirenOn && f.vehicleRole == VR_EMERGENCY) {
				col = PoliceFlash(t, 800, COL_RED, COL_WHITE);
			} else if(f.vehicleKind != VK_NONE && f.sirenOn && f.vehicleRole == VR_FIRE) {
				col = PoliceFlash(t, 800, COL_RED, COL_YELLOW);
			} else if(f.vehicleKind != VK_NONE && f.vehicleRole == VR_TAXI) {
				col = COL_YELLOW;
			} else if(f.inClub && gSettings.clubLights && f.vehicleKind == VK_NONE && f.health >= 0.25f) {
				col = DiscoLights(t, &discoLeds);   // low health still shows the warning colour
				useDiscoLeds = stars == 0;          // a wanted star keeps the LEDs honest
			} else {
				col = HealthColour(f.health, t);
				if(gSettings.armourGlint)
					col = ArmourGlint(col, f.armour, t);
			}
			leds = useDiscoLeds ? discoLeds : StarLeds(stars);
		}
	}

	// Pay'n'Spray: 5 blinks in the new paint colour, and a "spray gun" dot passing across
	// the player LEDs, left to right then back, once per blink
	if(gResprayActive) {
		uint32_t el = t - gResprayMs;
		if(el >= RESPRAY_BLINKS * RESPRAY_BLINK_MS) gResprayActive = false;
		else if(f.inGame && !f.paused && f.wastedBusted == WB_PLAYING) {
			uint32_t slot = el / RESPRAY_BLINK_MS, ph = el % RESPRAY_BLINK_MS;
			col = ph < RESPRAY_ON_MS ? gResprayCol : COL_BLACK;
			int pos = (int)(ph * 5 / RESPRAY_BLINK_MS);
			if(slot % 2) pos = 4 - pos;
			leds = (uint8_t)(1 << pos);   // bit 0 is the leftmost LED
		}
	}

	// mission passed: gold flashes on top of everything except wasted/busted
	if(gMissionPassActive) {
		uint32_t el = t - gMissionPassMs;
		if(el >= 2200) gMissionPassActive = false;
		else if(f.wastedBusted == WB_PLAYING) {
			// 4 flashes, 275 ms on / 275 ms off, last one fades out
			uint32_t slot = el / 275;
			bool on = (slot % 2) == 0;
			float k = slot >= 6 ? 1.0f - Clamp01((float)(el - 1650) / 550.0f) : 1.0f;
			col = on ? Scale(COL_GOLD, k) : COL_BLACK;
		}
	}

	if(gSettings.ledProbe >= 0 && gSettings.ledProbe <= 4)
		leds = (uint8_t)(1 << gSettings.ledProbe);   // debug: light exactly one bit

	if(!gSettings.lightbar) col = COL_MENU;  // leave a neutral colour if user disabled lightbar FX

	float k = (float)ClampI(gSettings.intensity, 0, 100) / 100.0f;
	col = Scale(col, k);
	out.r = (uint8_t)(Clamp01(col.r) * 255.0f + 0.5f);
	out.g = (uint8_t)(Clamp01(col.g) * 255.0f + 0.5f);
	out.b = (uint8_t)(Clamp01(col.b) * 255.0f + 0.5f);
	out.playerLeds = gSettings.playerLeds ? leds : 0;

	ComposeWeapons(f, t, out);
	ComposeVehicle(f, t, out);
	ComposeGameShake(f, t, out);
	ComposeEvents(f, t, out);
	if(HapticsLive()) UpdateEngine(f);
}

// =====================================================================
// Packet build + send
// =====================================================================

// rumbleBits: 0 = leave rumble alone, else the enableBits1 rumble flags to send
// (0x01 rumble emulation, 0x02 rumble instead of audio haptics) with s.rumbleLow/High.
static void
BuildPacket(const PadState &s, bool sendTriggers, uint8_t rumbleBits, bool sendSpeaker, DS5Effects &fx)
{
	memset(&fx, 0, sizeof(fx));
	if(sendSpeaker) {
		// Phase 4b: speaker volume + output path (bits 4-5 of the audio control byte)
		fx.enableBits1 |= 0x20 | 0x80;   // speaker volume valid, audio control valid
		fx.speakerVolume = (uint8_t)ClampI(gSettings.speakerHidVolume, 0, 255);
		fx.audioEnableBits = (uint8_t)((ClampI(gSettings.speakerPath, 0, SPEAKER_PATH_COUNT - 1) & 3) << 4);
	}
	fx.enableBits2 |= 0x04;  // lightbar colour
	fx.enableBits2 |= 0x10;  // player LEDs
	fx.ledRed = s.r;
	fx.ledGreen = s.g;
	fx.ledBlue = s.b;
	fx.padLights = (uint8_t)((s.playerLeds & 0x1F) | 0x20); // instant change, no fade
	if(sendTriggers) {
		fx.enableBits1 |= 0x04 | 0x08;
		memcpy(fx.rightTrigger, s.right.data, 11);
		memcpy(fx.leftTrigger, s.left.data, 11);
	}
	if(rumbleBits) {
		fx.enableBits1 |= rumbleBits & 0x03;
		fx.rumbleLeft = s.rumbleLow;    // left = big/low-frequency motor
		fx.rumbleRight = s.rumbleHigh;  // right = small/high-frequency motor
	}
}

static void
PushState(const PadState &sIn, uint32_t t, bool force)
{
	// Phase 4: with audio haptics, rumble is rendered on the actuators and HID rumble stays off
	bool audioRumble = HapticsLive() && gSettings.hapticRumble;
	if(audioRumble != gAudioRumbleMode) {
		gAudioRumbleMode = audioRumble;
		if(audioRumble) gHapticReleasePending = true;
		else Audio::SetRumble(0.0f, 0.0f);
	}
	PadState s = sIn;
	if(audioRumble) {
		Audio::SetRumble((float)s.rumbleLow / 255.0f, (float)s.rumbleHigh / 255.0f);
		s.rumbleLow = s.rumbleHigh = 0;
	}

	bool lightsChanged = !gHaveSent || s.r != gLastSent.r || s.g != gLastSent.g || s.b != gLastSent.b ||
	                     s.playerLeds != gLastSent.playerLeds;
	// triggers: only resend when they change, re-sending restarts some effects
	bool trigChanged = gNeedTriggerSync || !gHaveSent || !SameTrigger(s.left, gLastSent.left) ||
	                   !SameTrigger(s.right, gLastSent.right);
	bool rumbleChanged = !gHaveSent || s.rumbleLow != gLastSent.rumbleLow || s.rumbleHigh != gLastSent.rumbleHigh;
	bool keepalive = t - gLastSendMs >= KEEPALIVE_MS;

	uint8_t rumbleBits = 0;
	bool release = audioRumble && gHapticReleasePending;
	if(release) {
		static const uint8_t releaseBits[HID_RELEASE_COUNT] = { 0x03, 0x01, 0x02, 0x00 };
		rumbleBits = releaseBits[ClampI(gSettings.hidRelease, 0, HID_RELEASE_COUNT - 1)];
	} else if(!audioRumble && (rumbleChanged || (keepalive && (s.rumbleLow || s.rumbleHigh)))) {
		rumbleBits = 0x01 | 0x02;
	}

	bool speaker = gSpeakerCfgPending && HapticsLive();

	if(!force && !lightsChanged && !trigChanged && !rumbleBits && !release && !speaker && !keepalive)
		return;

	DS5Effects fx;
	BuildPacket(s, trigChanged, rumbleBits, speaker, fx);
	if(SendRaw(fx)) {
		gLastSent = s;
		gHaveSent = true;
		gNeedTriggerSync = false;
		gLastSendMs = t;
		if(speaker) {
			gSpeakerCfgPending = false;
			DSVERBOSE("speaker: volume %d, path %d", gSettings.speakerHidVolume, gSettings.speakerPath);
		}
		if(release) {
			gHapticReleasePending = false;
			DSVERBOSE("haptics: HID rumble released (mode %d, bits 0x%02x)", gSettings.hidRelease, rumbleBits);
		}
	}
}

static void
PushReleased(uint32_t t)
{
	// neutral state: dim blue lightbar, LEDs off, triggers off, motors off
	PadState s;
	memset(&s, 0, sizeof(s));
	s.r = 0; s.g = 0; s.b = 64;
	s.left = TriggerOff();
	s.right = TriggerOff();
	gNeedTriggerSync = true;
	PushState(s, t, true);
}

// =====================================================================
// Public API
// =====================================================================

bool
Init()
{
	if(gInitTried) return gSdlReady;
	gInitTried = true;

	const char *v = getenv("REVC_DUALSENSE_DEBUG");
	gVerbose = v && *v && *v != '0';

	if(!sdl::Load()) {
		DSLOG("SDL3/SDL2 not found, DualSense effects disabled");
		return false;
	}

	// We only want output effects; keep SDL out of everything else.
	sdl::SetHint("SDL_NO_SIGNAL_HANDLERS", "1");                 // don't steal Ctrl+C / SIGTERM
	sdl::SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");   // no SDL window, never "focused"
	sdl::SetHint("SDL_JOYSTICK_HIDAPI", "1");
	sdl::SetHint("SDL_JOYSTICK_HIDAPI_PS5", "1");
	sdl::SetHint("SDL_JOYSTICK_HIDAPI_PS5_PLAYER_LED", "0");     // we own the player LEDs
	if(sdl::major == 2)
		sdl::SetHint("SDL_JOYSTICK_HIDAPI_PS5_RUMBLE", "1");     // SDL2: needed for effects over Bluetooth
	else
		sdl::SetHint("SDL_JOYSTICK_ENHANCED_REPORTS", "1");      // SDL3 equivalent

	bool ok = sdl::major == 3 ? sdl::Init3(sdl::INIT_GAMEPAD) : sdl::Init2(sdl::INIT_GAMEPAD) == 0;
	if(!ok) {
		DSLOG("SDL gamepad init failed: %s", sdl::GetError());
		return false;
	}

	// Nobody drains SDL's event queue (GLFW owns the window), so don't fill it.
	if(sdl::major == 3) {
		if(sdl::SetGamepadEventsEnabled3) sdl::SetGamepadEventsEnabled3(false);
		if(sdl::SetJoystickEventsEnabled3) sdl::SetJoystickEventsEnabled3(false);
	} else {
		if(sdl::ControllerEventState2) sdl::ControllerEventState2(0); // SDL_IGNORE
		if(sdl::JoystickEventState2) sdl::JoystickEventState2(0);
	}

	gSdlReady = true;
	DSLOG("using SDL %s for DualSense effects", sdl::versionStr);
	gNextScanMs = 0;
	return true;
}

void
Shutdown()
{
	if(gSdlReady) {
		if(gPad && gPadEffectsOk)
			PushReleased(NowMs());
		ClosePad();
		Audio::Shutdown();
		sdl::QuitSubSystem(sdl::INIT_GAMEPAD);
	}
	gSdlReady = false;
	// Keep the library loaded: SDL may still have helper threads winding down.
}

void
SettingsChanged()
{
	if(gSettings.intensity < 0) gSettings.intensity = 0;
	if(gSettings.intensity > 100) gSettings.intensity = 100;
	gSettings.triggerStrength = ClampI(gSettings.triggerStrength, 0, 200);
	gSettings.rumbleStrength = ClampI(gSettings.rumbleStrength, 0, 200);
	gSettings.hapticsVolume = ClampI(gSettings.hapticsVolume, 0, 200);
	gSettings.hidRelease = ClampI(gSettings.hidRelease, 0, HID_RELEASE_COUNT - 1);
	gSettings.engineStrength = ClampI(gSettings.engineStrength, 0, 200);
	gSettings.speakerVolume = ClampI(gSettings.speakerVolume, 0, 200);
	gSettings.gyroAim = ClampI(gSettings.gyroAim, 0, GYRO_COUNT - 1);
	gSettings.gyroSensitivity = ClampI(gSettings.gyroSensitivity, 10, 400);
	gSettings.padInput = ClampI(gSettings.padInput, 0, PADINPUT_COUNT - 1);
	gSettings.btHapticsLevel = ClampI(gSettings.btHapticsLevel, 0, 200);
	gSettings.btBufferLength = ClampI(gSettings.btBufferLength, 16, 255);
	gSettings.speakerHidVolume = ClampI(gSettings.speakerHidVolume, 0, 255);
	gSettings.speakerPath = ClampI(gSettings.speakerPath, 0, SPEAKER_PATH_COUNT - 1);
	gSpeakerCfgPending = true;
	gNextAudioScanMs = 0;               // haptics switched on: look for the device right away
	gHapticReleasePending = true;       // harmless if not in audio mode; lets you re-test release modes
	if(gSettings.enabled) gReleased = false;
	gNextTickMs = 0; // apply on next Update
}

void
OnEvent(Event ev, float value)
{
	uint32_t t = NowMs();
	int cue = HC_NONE;
	switch(ev) {
	case EV_MISSION_PASSED:
		gMissionPassActive = true;
		gMissionPassMs = t;
		break;
	case EV_SIREN_ON:
	case EV_SIREN_OFF:
		gSirenTicks = ev == EV_SIREN_ON ? 2 : 1;
		gSirenTickMs = t;
		break;
	case EV_PUNCH_LANDED:
	case EV_MELEE_LANDED: {
		float k = MeleeStrength(value);   // felt on the next tick, where the fire trigger is known
		if(k > gPendingMelee) gPendingMelee = k;
		gPendingMeleeArmed = ev == EV_MELEE_LANDED;
		break;
	}
	case EV_DAMAGE_TAKEN:
		if(gSettings.enabled) OnHurt(value, t);
		break;
	case EV_UI_MOVE:   if(gSettings.menuBuzz) cue = HC_UI_MOVE; break;
	case EV_UI_SELECT: if(gSettings.menuBuzz) cue = HC_UI_SELECT; break;
	case EV_UI_BACK:   if(gSettings.menuBuzz) cue = HC_UI_BACK; break;
	case EV_UI_FAIL:   if(gSettings.menuBuzz) cue = HC_UI_FAIL; break;
	case EV_UI_OPEN:   if(gSettings.menuBuzz) cue = HC_UI_OPEN; break;
	case EV_PICKUP_WEAPON:  if(gSettings.pickupBuzz) cue = HC_PICKUP_WEAPON; break;
	case EV_PICKUP_ITEM:    if(gSettings.pickupBuzz) cue = HC_PICKUP_ITEM; break;
	case EV_PICKUP_MONEY:   if(gSettings.pickupBuzz) cue = HC_MONEY; break;
	case EV_PICKUP_PACKAGE: if(gSettings.pickupBuzz) cue = HC_PACKAGE; break;
	case EV_CHECKPOINT:     if(gSettings.pickupBuzz) cue = HC_CHECKPOINT; break;
	case EV_COUNTDOWN:      if(gSettings.pickupBuzz) cue = HC_COUNTDOWN; break;
	case EV_COUNTDOWN_GO:   if(gSettings.pickupBuzz) cue = HC_GO; break;
	}
	if(cue != HC_NONE) PlayHaptic(cue, 1.0f, 0.0f);   // audio haptics only
}

void
StartPreview(Preview p)
{
	gPreview = p;
	gPreviewStartMs = NowMs();
	if(p == PREVIEW_MISSION_PASSED) OnEvent(EV_MISSION_PASSED);
}

bool
IsActive()
{
	return gSdlReady && gPad && gPadEffectsOk;
}

// ---------------------------------------------------------------------
// Motion + touchpad
// ---------------------------------------------------------------------

static double
NowSeconds()
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Gyro tuning
static const float GYRO_STILL = 0.03f;        // rad/s (1.7 deg/s): "lying still / held still" for bias tracking
static const double GYRO_STILL_TIME = 1.0;    // s of stillness before the bias follows
static const float GYRO_DEADZONE = 0.005f;    // rad/s (0.3 deg/s) left after calibration: zero, then a soft ramp
static const float GYRO_MOVING = 0.25f;       // rad/s (14 deg/s): a deliberate turn (pauses camera auto-follow)

static void
PollGyro(double now, float dt)
{
	gGyroFrameOk = false;
	gGyroYaw = gGyroPitch = 0.0f;
	gGyroMoving = false;
	if(!gGyroTried) {
		gGyroTried = true;
		if(sdl::major == 3 && sdl::SetGamepadSensorEnabled3 && sdl::GetGamepadSensorData3)
			gGyroOk = sdl::SetGamepadSensorEnabled3(gPad, sdl::SENSOR_GYRO, true);
		else if(sdl::major == 2 && sdl::SetSensorEnabled2 && sdl::GetSensorData2)
			gGyroOk = sdl::SetSensorEnabled2(gPad, sdl::SENSOR_GYRO, 1) == 0;
		DSLOG("gyro: %s", gGyroOk ? "on" : "not available");
	}
	if(!gGyroOk) return;

	float g[3] = { 0.0f, 0.0f, 0.0f };
	bool ok = sdl::major == 3 ? sdl::GetGamepadSensorData3(gPad, sdl::SENSOR_GYRO, g, 3)
	                          : sdl::GetSensorData2(gPad, sdl::SENSOR_GYRO, g, 3) == 0;
	if(!ok) return;

	// Bias: while the controller is still, slowly follow what it reads
	float d[3] = { g[0] - gGyroBias[0], g[1] - gGyroBias[1], g[2] - gGyroBias[2] };
	float dev = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	if(dev < GYRO_STILL || (!gGyroCalibrated && dev < 4.0f * GYRO_STILL)) {
		if(gStillSince < 0.0) gStillSince = now;
		if(now - gStillSince >= GYRO_STILL_TIME || !gGyroCalibrated) {
			float k = dt / (gGyroCalibrated ? 3.0f : 0.5f);
			if(k > 1.0f) k = 1.0f;
			for(int i = 0; i < 3; i++) gGyroBias[i] += (g[i] - gGyroBias[i]) * k;
			if(now - gStillSince >= GYRO_STILL_TIME) gGyroCalibrated = true;
		}
	} else
		gStillSince = -1.0;

	float w[3];
	for(int i = 0; i < 3; i++) {
		float v = g[i] - gGyroBias[i];
		float m = fabsf(v);
		if(m < GYRO_DEADZONE) v = 0.0f;
		else if(m < 2.0f * GYRO_DEADZONE) v *= (m - GYRO_DEADZONE) / GYRO_DEADZONE;
		w[i] = v;
	}
	float scale = dt * ClampI(gSettings.gyroSensitivity, 10, 400) / 100.0f;
	// SDL axes with the pad held in front of you: x right, y up, z towards you;
	// positive = counter-clockwise seen from the axis. So +y turns left, +x tilts up.
	gGyroYaw = w[1] * scale * (gSettings.gyroInvertX ? -1.0f : 1.0f);
	gGyroPitch = w[0] * scale * (gSettings.gyroInvertY ? -1.0f : 1.0f);
	gGyroMoving = sqrtf(w[0] * w[0] + w[1] * w[1]) > GYRO_MOVING;
	gGyroFrameOk = true;
}

static void
PollTouch()
{
	TouchFrame f;
	memset(&f, 0, sizeof(f));
	f.zoom = 1.0f;
	gTouchOk = false;
	bool down[2] = { false, false };
	float x[2] = { 0.0f, 0.0f }, y[2] = { 0.0f, 0.0f };
	bool click = false;
	if(sdl::major == 3 && sdl::GetGamepadTouchpadFinger3 && sdl::GetGamepadButton3) {
		for(int i = 0; i < 2; i++) {
			float p;
			if(!sdl::GetGamepadTouchpadFinger3(gPad, 0, i, &down[i], &x[i], &y[i], &p)) down[i] = false;
		}
		click = sdl::GetGamepadButton3(gPad, sdl::BUTTON_TOUCHPAD);
	} else if(sdl::major == 2 && sdl::GetTouchpadFinger2 && sdl::GetButton2) {
		for(int i = 0; i < 2; i++) {
			uint8_t st = 0;
			float p;
			if(sdl::GetTouchpadFinger2(gPad, 0, i, &st, &x[i], &y[i], &p) != 0) st = 0;
			down[i] = st != 0;
		}
		click = sdl::GetButton2(gPad, sdl::BUTTON_TOUCHPAD) != 0;
	} else
		return;

	f.fingers = (down[0] ? 1 : 0) + (down[1] ? 1 : 0);
	f.clicked = click && !gPrevClick;
	bool same = down[0] == gPrevDown[0] && down[1] == gPrevDown[1];
	if(f.fingers == 1) {
		int i = down[0] ? 0 : 1;
		f.centreX = x[i];
		f.centreY = y[i];
		if(same) {
			f.panX = x[i] - gPrevX[i];
			f.panY = y[i] - gPrevY[i];
		}
	} else if(f.fingers == 2) {
		f.centreX = (x[0] + x[1]) * 0.5f;
		f.centreY = (y[0] + y[1]) * 0.5f;
		if(same) {
			f.panX = f.centreX - (gPrevX[0] + gPrevX[1]) * 0.5f;
			f.panY = f.centreY - (gPrevY[0] + gPrevY[1]) * 0.5f;
			// the pad is about 16:9, so measure the pinch in a square space
			float dx = (x[0] - x[1]) * 1.78f, dy = y[0] - y[1];
			float pdx = (gPrevX[0] - gPrevX[1]) * 1.78f, pdy = gPrevY[0] - gPrevY[1];
			float dist = sqrtf(dx * dx + dy * dy), prev = sqrtf(pdx * pdx + pdy * pdy);
			if(prev > 0.05f && dist > 0.05f) f.zoom = dist / prev;
		}
	}
	for(int i = 0; i < 2; i++) {
		gPrevDown[i] = down[i];
		gPrevX[i] = x[i];
		gPrevY[i] = y[i];
	}
	gPrevClick = click;
	gTouch = f;
	gTouchOk = true;
}

void
PollInput()
{
	if(!gInitTried) Init();
	double now = NowSeconds();
	float dt = gLastPoll < 0.0 ? 0.0f : (float)(now - gLastPoll);
	gLastPoll = now;
	if(dt > 0.1f) dt = 0.0f;   // a hitch or a long pause: don't turn the camera by it
	gGyroFrameOk = false;
	gTouchOk = false;
	if(!gSdlReady || !gPad) return;

	if(sdl::major == 3) sdl::UpdateGamepads3();
	else sdl::Update2();
	PollGyro(now, dt);
	PollTouch();
}

bool
GetGyroFrame(float *yaw, float *pitch, bool *moving)
{
	*yaw = gGyroFrameOk ? gGyroYaw : 0.0f;
	*pitch = gGyroFrameOk ? gGyroPitch : 0.0f;
	*moving = gGyroFrameOk && gGyroMoving;
	return gGyroFrameOk;
}

bool
GetTouchFrame(TouchFrame &t)
{
	t = gTouch;
	if(!gTouchOk) {
		memset(&t, 0, sizeof(t));
		t.zoom = 1.0f;
	}
	return gTouchOk;
}

// ---------------------------------------------------------------------
// Buttons and sticks from SDL (Bluetooth)
// ---------------------------------------------------------------------
static bool gSdlInput = false;

bool
UsingSdlInput()
{
	return gSdlInput;
}

bool
GetGamepadState(bool glfwSeesGamepad, unsigned char buttons[15], float axes[6])
{
	bool want = false;
	if(gSdlReady && gPad) {
		switch(gSettings.padInput) {
		case PADINPUT_SDL: want = true; break;
		case PADINPUT_GLFW: want = false; break;
		default: want = gPadBluetooth || !glfwSeesGamepad; break;
		}
	}
	bool have3 = sdl::major == 3 && sdl::GetGamepadButton3 && sdl::GetGamepadAxis3;
	bool have2 = sdl::major == 2 && sdl::GetButton2 && sdl::GetAxis2;
	if(want && !have3 && !have2) want = false;
	if(want != gSdlInput)
		DSLOG("controller input: %s", want ? (gPadBluetooth ? "SDL (Bluetooth)" : "SDL") : "GLFW");
	gSdlInput = want;
	if(!want) return false;

	// fresh state for this frame (cheap; PollInput updates again later)
	if(sdl::major == 3) sdl::UpdateGamepads3();
	else sdl::Update2();

	// GLFWgamepadstate button order -> SDL button (same numbering in SDL2 and SDL3)
	static const int sdlButton[15] = {
		0,  // A / cross      <- SOUTH
		1,  // B / circle     <- EAST
		2,  // X / square     <- WEST
		3,  // Y / triangle   <- NORTH
		9,  // left bumper    <- LEFT_SHOULDER
		10, // right bumper   <- RIGHT_SHOULDER
		4,  // back / create  <- BACK
		6,  // start / options<- START
		5,  // guide / PS     <- GUIDE
		7,  // left thumb     <- LEFT_STICK
		8,  // right thumb    <- RIGHT_STICK
		11, // dpad up
		14, // dpad right
		12, // dpad down
		13, // dpad left
	};
	for(int i = 0; i < 15; i++)
		buttons[i] = (have3 ? sdl::GetGamepadButton3(gPad, sdlButton[i]) : sdl::GetButton2(gPad, sdlButton[i]) != 0) ? 1 : 0;
	// axes: same order in both (left x/y, right x/y, left/right trigger)
	for(int i = 0; i < 6; i++) {
		int v = have3 ? sdl::GetGamepadAxis3(gPad, i) : sdl::GetAxis2(gPad, i);
		float f = v / 32767.0f;
		if(f < -1.0f) f = -1.0f;
		if(f > 1.0f) f = 1.0f;
		axes[i] = i >= 4 ? f * 2.0f - 1.0f : f;   // triggers: 0..1 -> -1 released .. 1 pressed
	}
	return true;
}

bool
IsBluetooth()
{
	return IsActive() && gPadBluetooth;
}

void
RestoreDefaults()
{
	gSettings = DefaultSettings();
	SettingsChanged();
}

float
GetTriggerPressPoint(int side)
{
	if(side < 0 || side > 1 || !gSettings.enabled || !gSettings.triggers || !IsActive())
		return DEFAULT_PRESS_POINT;
	return gPressPoint[side];
}

void
PrintStatus()
{
	if(!gSdlReady)
		DSLOG("status: SDL %s, not initialised", sdl::versionStr);
	else if(!gPad)
		DSLOG("status: SDL %s, no PS5 controller", sdl::versionStr);
	else
		DSLOG("status: SDL %s, \"%s\"%s, effects %s, enabled=%d intensity=%d", sdl::versionStr, gPadName,
		      gPadBluetooth ? " (BT)" : "", gPadEffectsOk ? "OK" : "FAILED", gSettings.enabled, gSettings.intensity);
	if(Audio::IsOpen())
		DSLOG("haptics: \"%s\" (%d ch), %s, volume %d%%, rumble via %s, HID release mode %d", Audio::DeviceName(),
		      Audio::DeviceChannels(), gSettings.haptics ? "on" : "off", gSettings.hapticsVolume,
		      gAudioRumbleMode ? "actuators" : "HID", gSettings.hidRelease);
	else
		DSLOG("haptics: no audio device%s", gSettings.haptics ? "" : " (switched off)");
	if(gPad)
		DSLOG("gyro: %s, %s, bias %.4f %.4f %.4f rad/s, aim mode %d, sensitivity %d%%; touchpad: %s, %d finger(s)",
		      gGyroOk ? "on" : "not available", gGyroCalibrated ? "calibrated" : "calibrating",
		      gGyroBias[0], gGyroBias[1], gGyroBias[2], gSettings.gyroAim, gSettings.gyroSensitivity,
		      gTouchOk ? "OK" : "no data", gTouch.fingers);
}

// Open the haptics output while a pad is connected: its USB audio device on USB, or
// Bluetooth haptics reports on Bluetooth. Notice when it goes away. Without it everything
// stays on classic HID rumble.
static void
UpdateAudio(uint32_t t)
{
	bool want = gSettings.enabled && gSettings.haptics && gPad && gPadEffectsOk;
	if(!want) {
		if(Audio::IsOpen()) {
			Audio::Close();
			DSLOG("haptics: closed");
		}
		return;
	}
	Audio::SetVolume((float)gSettings.hapticsVolume / 100.0f);
	Audio::SetBluetoothLevel((float)gSettings.btHapticsLevel / 100.0f);
	Audio::SetBluetoothBufferLength(gSettings.btBufferLength);
	Audio::SetBluetoothTwoFrames(gSettings.btTwoFrames);
	Audio::SetBluetoothSpeaker(gSettings.speakerPhone || gSettings.policeScanner,
	                           gSettings.speakerPath == SPEAKER_PATH_HEADPHONES || gSettings.speakerPath == SPEAKER_PATH_MONO_HP);
	Audio::SetSpeakerVolume((float)gSettings.speakerVolume / 100.0f);
	if(Audio::IsOpen()) {
		if(t >= gNextAudioCheckMs) {
			gNextAudioCheckMs = t + AUDIO_CHECK_MS;
			bool bt = Audio::IsBluetooth();
			// Bluetooth: writes stopped working while the pad is still there; don't hammer it
			if(!Audio::CheckAlive()) gNextAudioScanMs = t + (bt ? 10000 : 1000);
		}
	} else if(t >= gNextAudioScanMs) {
		gNextAudioScanMs = t + AUDIO_SCAN_MS;
		bool opened = gPadBluetooth
			? Audio::TryOpenBluetooth(sdl::GetGamepadSerial3 ? sdl::GetGamepadSerial3(gPad) : nullptr)
			: Audio::TryOpen();
		if(opened) {
			gNextAudioCheckMs = t + AUDIO_CHECK_MS;
			gSpeakerCfgPending = true;
		}
	}
}

void
Update(const Facts &facts)
{
	if(!gInitTried) Init();
	if(!gSdlReady) return;

	uint32_t t = NowMs();
	if(t < gNextTickMs) return;
	gNextTickMs = t + TICK_MS;

	if(sdl::major == 3) sdl::UpdateGamepads3();
	else sdl::Update2();

	if(gPad && !PadStillConnected()) {
		DSLOG("PS5 controller disconnected");
		ClosePad();
		gNextScanMs = t + 500;
	}
	if(!gPad) {
		if(t >= gNextScanMs) {
			gNextScanMs = t + SCAN_MS;
			ScanForPad();
		}
		if(!gPad) return;
	}
	UpdateAudio(t);
	if(!gPadEffectsOk) return;

	if(!gSettings.enabled) {
		gPressPoint[0] = gPressPoint[1] = DEFAULT_PRESS_POINT;
		if(!gReleased) {
			PushReleased(t);
			gReleased = true;
		}
		return;
	}

	PadState s;
	Compose(facts, t, s);
	PushState(s, t, false);
}

} // namespace DualSenseFX
