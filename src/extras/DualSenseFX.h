#pragma once

// DualSenseFX - PS5 DualSense output effects for reVC
// (lightbar, player LEDs, adaptive triggers, rumble, and over USB the
// HD haptics through the controller's audio device: DualSenseAudio.cpp).
//
// Design:
//  - Game code never talks to the controller. It only reports *facts*
//    (DualSenseFX::Facts every frame, plus a few one-shot events).
//  - This module turns facts into one merged controller state and sends it
//    as raw DS5 effect packets through SDL's gamepad subsystem, at ~30 Hz,
//    only when something changed (plus a slow keep-alive).
//  - SDL (SDL3, else SDL2 >= 2.0.16) is loaded at runtime. No SDL, no pad,
//    no permission: everything silently becomes a no-op.
//  - This header has no game dependencies, so the core can be compiled and
//    tested on its own (see DualSenseFX.cpp). Game glue: DualSenseGame.cpp.

#include <stdint.h>

namespace DualSenseFX
{

enum WastedBusted
{
	WB_PLAYING = 0,
	WB_WASTED,
	WB_BUSTED,
};

enum VehicleKind
{
	VK_NONE = 0,
	VK_CAR,
	VK_BIKE,
	VK_BOAT,
	VK_HELI,
	VK_PLANE,
	VK_OTHER,
};

enum VehicleRole
{
	VR_NORMAL = 0,
	VR_POLICE,     // police / FBI / army style red-blue lights
	VR_EMERGENCY,  // ambulance: red-white
	VR_FIRE,       // fire truck: red-yellow
	VR_TAXI,
};

// Weapon feel classes. The game glue maps its weapon ids onto these.
enum WeaponClass
{
	WC_NONE = 0,      // unarmed / nothing
	WC_MELEE,
	WC_CHAINSAW,
	WC_THROWN,        // grenade, molotov, tear gas, satchel
	WC_DETONATOR,
	WC_CAMERA,
	// firearms from here on (clip / reload logic applies)
	WC_PISTOL,
	WC_REVOLVER,
	WC_SHOTGUN,       // pump / sawn-off: heaviest snap
	WC_SHOTGUN_AUTO,  // SPAS-12
	WC_SNIPER,
	WC_ROCKET,
	WC_SMG,
	WC_RIFLE,         // M4, Ruger
	WC_MG,            // M60
	WC_MINIGUN,
	WC_FLAMETHROWER,
	WC_COUNT
};

enum TriggerSide
{
	TRIG_NONE = -1,
	TRIG_LEFT = 0,    // L2
	TRIG_RIGHT = 1,   // R2
};

// Two-stage throttle: the trigger "wall" (in tenths of trigger travel). Before it the
// throttle is gentle; once the wall clicks through, full throttle. The pad layer uses
// the same numbers to map trigger depth to throttle.
// Engine character for the engine haptics (Phase 4)
enum EngineKind
{
	EK_NONE = 0,      // electric / no engine: no buzz
	EK_CAR,
	EK_DIESEL,        // trucks, buses, tanks
	EK_SPORTBIKE,     // PCJ-600, Sanchez
	EK_CHOPPER,       // Freeway, Angel: V-twin lope
	EK_SCOOTER,       // Faggio, Pizza Boy
	EK_BOAT,
	EK_HELI,
	EK_PLANE,
	EK_COUNT
};

static const int THROTTLE_WALL_START = 5;   // 50 %
static const int THROTTLE_WALL_END = 7;     // 70 %: full throttle past here

// Facts the game reports every frame. Phase 1 uses the first block only;
// later phases read the rest (fill what you can, defaults are safe).
struct Facts
{
	// --- Phase 1 ---
	bool inGame;          // player exists and gameplay is running (not main menu / loading)
	bool paused;          // frontend menu is open on top of gameplay
	float health;         // 0..1 on the standard 100-HP scale (more max health still = 1)
	float armour;         // 0..1 of max armour
	int wantedLevel;      // 0..6
	int wastedBusted;     // WastedBusted
	int vehicleKind;      // VehicleKind (VK_NONE when on foot)
	int vehicleRole;      // VehicleRole
	bool sirenOn;         // vehicle siren / alarm active
	bool inClub;          // inside the Malibu Club (dance-floor lights)

	// --- Phase 2 (weapons) ---
	bool controlsEnabled; // player has control (no cutscene, phone call, garage...)
	int weaponClass;      // WeaponClass of the weapon in hand
	float fireRateHz;     // automatic weapons: shots per second (0 = unknown)
	bool firing;          // weapon is currently firing (weapon state)
	int shotCount;        // cumulative: +1 for every shot the player's weapon fires
	int meleeHitCount;    // cumulative: +1 when a melee attack connects
	bool attacking;       // attack animation running (chainsaw revving)
	float gunSpin;        // minigun barrel spin 0..1
	bool aiming;          // lock-on / first-person aim active
	bool clipEmpty;       // reloading, empty clip or out of ammo
	int fireTrigger;      // TriggerSide bound to "fire" on foot
	int aimTrigger;       // TriggerSide bound to "aim / lock on" on foot

	// --- Phase 3 (vehicles + rumble) ---
	int accelTrigger;     // TriggerSide bound to accelerate
	int brakeTrigger;     // TriggerSide bound to brake / reverse
	float throttle;       // gas pedal 0..1
	float brake;          // brake pedal 0..1
	float engineLoad;     // 0..1 (lots of throttle, little speed yet)
	float speedKmh;
	float speedRatio;     // speed / vehicle top speed (0..~1.2)
	bool reversing;
	bool skidding;        // any wheel sliding sideways / skidding
	bool wheelSpin;       // drive wheels spinning without grip
	bool wheelLock;       // wheels locked or sliding under braking
	bool airborne;        // no wheel touching the ground (cars, bikes)
	bool wrecked;         // wrecked or burning
	int gameShake;        // the game's own pad shake request 0..255 (crashes, explosions, ...)
	bool twoStageThrottle; // throttle trigger gets the light zone + wall

	// --- Phase 4 (engine haptics) ---
	int engineKind;       // EngineKind
	bool engineOn;        // engine running (not parked, not wrecked)
	float engineRpm;      // 0..1 within the current gear (or speed for gearless vehicles)
};

void ResetFacts(Facts &f);

enum Event
{
	EV_MISSION_PASSED = 0,
	EV_SIREN_ON,      // double tick
	EV_SIREN_OFF,     // single tick
	// Phase 4: one-shots, mostly haptic cues. OnEvent(ev, value) for the ones with a value.
	EV_PUNCH_LANDED,  // player's fist / kick hit someone; value = damage dealt
	EV_MELEE_LANDED,  // player's melee weapon hit someone; value = damage dealt
	EV_DAMAGE_TAKEN,  // player lost health/armour; value = amount
	EV_UI_MOVE,       // menu cursor moved
	EV_UI_SELECT,
	EV_UI_BACK,
	EV_UI_FAIL,
	EV_UI_OPEN,       // menu opened
	EV_PICKUP_WEAPON,
	EV_PICKUP_ITEM,   // health, armour, adrenaline, bonus
	EV_PICKUP_MONEY,
	EV_PICKUP_PACKAGE, // hidden package and other collectables
	EV_CHECKPOINT,    // race checkpoint / part of a mission done
	EV_COUNTDOWN,     // race start 3, 2, 1
	EV_COUNTDOWN_GO,
};

struct Settings
{
	bool enabled;        // master switch
	int intensity;       // 0..100, lightbar brightness
	bool lightbar;       // drive the lightbar
	bool playerLeds;     // drive the 5 player LEDs
	bool armourGlint;    // periodic cyan sweep over the health colour while wearing armour
	bool clubLights;     // disco lights on the lightbar inside the Malibu Club
	bool resprayFlash;   // Pay'n'Spray: the lightbar blinks the new paint colour
	bool triggers;       // adaptive trigger effects
	int triggerStrength; // 0..200 %, scales trigger force (capped at the hardware max)
	bool rumble;         // weapon rumble (motors)
	bool vehicleTriggers; // throttle / brake trigger feel
	bool vehicleRumble;  // landings, skids, wheelspin, burning car
	bool gameShake;      // the game's own vibration (crashes, explosions); also needs the menu's Vibration option
	int rumbleStrength;  // 0..200 %
	bool fireSync;       // move the fire press point onto the "weapon" click (needs pad hook)
	int snapOffset;      // fine-tune fire press point vs click, in % of travel (-20..20)
	// --- Phase 4 (HD haptics over USB audio) ---
	bool haptics;        // use the controller's audio haptics when it's on USB
	int hapticsVolume;   // 0..200 %
	bool hapticRumble;   // with haptics: play all rumble through the actuators instead of HID rumble
	bool engineBuzz;     // engine haptics in vehicles
	int engineStrength;  // 0..200 %
	bool damageBuzz;     // buzz when the player gets hurt
	bool menuBuzz;       // menu navigation ticks
	bool pickupBuzz;     // pickups, checkpoints, race countdown
	bool speakerPhone;   // "Sounds on controller": phone calls, ringing, pickups and the player's reload on the speaker
	bool policeScanner;  // the game's police radio (dispatch + crackle) on the controller speaker
	bool ringBuzz;       // with speakerPhone: the actuators vibrate along with the ringing
	int speakerVolume;   // 0..200 %
	// --- motion and touchpad (read through SDL; GLFW doesn't see them) ---
	int gyroAim;         // GYRO_OFF / GYRO_SCOPES / GYRO_ON_FOOT
	int gyroSensitivity; // 25..400 %; 100 = the view turns as far as the controller does
	bool gyroInvertX;
	bool gyroInvertY;
	bool touchpadMap;    // touchpad click opens/closes the map; swipe pans it, pinch zooms
	int padInput;        // PADINPUT_*: where the game reads buttons/sticks from
	int btHapticsLevel;  // 0..200 %: Bluetooth haptics level on top of the haptics volume
	int btBufferLength;  // the pad's audio buffer length over Bluetooth (16..255; 48, Windows 128), saved
	bool btTwoFrames;    // debug, not saved: two frames per Bluetooth haptics report
	// debug only, not saved:
	int ledProbe;        // -1 off, 0..4 lights just that LED bit
	int testWeapon;      // 0 off, else force a WeaponClass on R2/L2 for testing
	bool testFiring;     // with testWeapon: pretend the weapon is firing continuously
	int hidRelease;      // how HID rumble is handed back to audio haptics (0..3, see HID_RELEASE_*)
	int speakerHidVolume; // the pad's own speaker volume byte (0..255)
	int speakerPath;     // pad audio output path (0..3, see SPEAKER_PATH_*), sent with the volume
};

enum GyroAim
{
	GYRO_OFF = 0,
	GYRO_SCOPES,     // first-person aiming: sniper, rocket launcher, M4/Ruger, camera
	GYRO_ON_FOOT,    // also the normal on-foot camera
	GYRO_COUNT
};

// Buttons and sticks normally come from GLFW. Over Bluetooth, SDL switches the pad to its
// full report mode for the effects, which GLFW (macOS, Windows) can't parse: read them
// from SDL instead.
enum PadInput
{
	PADINPUT_AUTO = 0,   // SDL on Bluetooth, or when GLFW doesn't see the pad as a gamepad
	PADINPUT_SDL,        // always SDL
	PADINPUT_GLFW,       // always GLFW (the old behaviour)
	PADINPUT_COUNT
};

// The pad's audio output path (DS5 "audio control" bits 4-5). Not confirmed on hardware.
enum SpeakerPath
{
	SPEAKER_PATH_HEADPHONES = 0,  // stereo headphones, speaker off
	SPEAKER_PATH_MONO_HP,         // left channel to both headphone sides
	SPEAKER_PATH_BOTH,            // left to headphones, right to speaker
	SPEAKER_PATH_SPEAKER,         // right channel to the speaker only
	SPEAKER_PATH_COUNT
};

// Debug: which rumble bits the one-off "release" packet sends when audio haptics take
// over. Which one the firmware wants hasn't been confirmed yet.
enum HidRelease
{
	HID_RELEASE_ZERO_BOTH = 0,  // motors 0, bits 0x01 | 0x02 (what Phase 3 sends when rumble stops)
	HID_RELEASE_ZERO_EMU,       // motors 0, bit 0x01 only
	HID_RELEASE_SELECT_ONLY,    // bit 0x02 only
	HID_RELEASE_NONE,           // send nothing
	HID_RELEASE_COUNT
};

// Phase 4: one-shot haptic cues (USB audio haptics only; no-ops otherwise)
enum HapticCue
{
	HC_NONE = 0,
	HC_PISTOL,
	HC_REVOLVER,
	HC_SHOTGUN,
	HC_SNIPER,
	HC_ROCKET,
	HC_SMG,
	HC_RIFLE,
	HC_MG,
	HC_MINIGUN,
	HC_THROW,
	HC_DETONATOR,
	HC_CAMERA,
	HC_MELEE_HIT,
	HC_LANDING,
	HC_PUNCH,
	HC_HURT,
	HC_UI_MOVE,
	HC_UI_SELECT,
	HC_UI_BACK,
	HC_UI_FAIL,
	HC_UI_OPEN,
	HC_PICKUP_WEAPON,
	HC_PICKUP_ITEM,
	HC_MONEY,
	HC_PACKAGE,
	HC_CHECKPOINT,
	HC_COUNTDOWN,
	HC_GO,
	HC_EXPLOSION,
	HC_TEST_LEFT,     // 160 Hz on the left actuator only
	HC_TEST_RIGHT,    // 160 Hz on the right actuator only
	HC_TEST_SWEEP,    // 30 -> 400 Hz on both, 2.5 s
	HC_COUNT
};

Settings &GetSettings();
void SettingsChanged();  // call after editing settings so a disable takes effect immediately

// Lifecycle. Init is cheap and safe to call more than once; Update calls it lazily.
bool Init();
void Shutdown();
void Update(const Facts &facts); // call once per frame; internally throttled to ~30 Hz
void OnEvent(Event ev, float value = 0.0f);
// An explosion the player should feel: intensity 0..1 (size and distance already
// applied), pan -1 left .. +1 right relative to the camera.
void OnExplosion(float intensity, float pan);
// Pay'n'Spray finished (the door starts opening): the car's main paint colour, 0..255
void OnRespray(uint8_t r, uint8_t g, uint8_t b);

// Debug / testing helpers
enum Preview
{
	PREVIEW_NONE = 0,
	PREVIEW_MISSION_PASSED,
	PREVIEW_WASTED,
	PREVIEW_BUSTED,
	PREVIEW_CLUB,     // 10 s of the Malibu Club lights
};
void StartPreview(Preview p);   // plays a one-shot animation for a few seconds
bool IsActive();                // SDL loaded and a PS5 pad open with working effects
bool IsBluetooth();             // the open pad is on Bluetooth (haptics as 0x32; speaker with libopus)
void RestoreDefaults();         // every saved setting back to its default (then SettingsChanged)
const char *WeaponClassName(int wc);

// Where on the trigger travel (0..1) the game should treat L2 (side 0) / R2
// (side 1) as "pressed". 0.1 normally; moves deeper while a "weapon" snap
// effect is active so the shot fires at the click. Safe to call any time.
float GetTriggerPressPoint(int side);
void SimulateShot();             // debug: one shot of the current / test weapon
void PrintStatus();             // one-line status to stdout

// Phase 4
bool HapticsActive();            // audio haptics device open and enabled
void PlayHaptic(int cue, float strength = 1.0f, float pan = 0.0f); // pan -1 left .. +1 right
void ListAudioDevices();         // log SDL's playback devices (debug)
const char *HapticCueName(int cue);

// Phase 4b: controller speaker. The game's audio streaming code routes chosen streams
// (phone calls) here instead of OpenAL. 'owner' is the game's stream object. Feeds are
// thread-safe. When SpeakerAvailable() turns false the caller should un-route.
bool SpeakerAvailable();
uint32_t SpeakerBegin(const void *owner);   // returns a generation for SpeakerFeed
uint32_t SpeakerFlush(const void *owner);   // after a seek; returns the new generation
void SpeakerFeed(const void *owner, uint32_t gen, const int16_t *left, const int16_t *right, int frames, int rate);
void SpeakerPlay(const void *owner, bool playing);
void SpeakerSetGain(const void *owner, float gain); // the source's own volume, 0..1
void SpeakerEnd(const void *owner);
void SpeakerMarkRinging(const void *owner); // this source is a ringtone: vibrate along (if enabled)

// v1.3: the game's own short sounds on the speaker. The sample manager mirrors chosen sound
// channels here (and mutes them in OpenAL): route SPEAKER_SFX_SOUNDS = pickups and the player's
// reload ("Sounds on controller"), SPEAKER_SFX_SCANNER = the police radio ("Police scanner").
// id = the sound channel. Game thread.
enum { SPEAKER_SFX_NONE = 0, SPEAKER_SFX_SOUNDS = 1, SPEAKER_SFX_SCANNER = 2 };
bool SpeakerSfxAvailable(int route);
void SpeakerSfxPlay(int id, const int16_t *pcm, int frames, int rate, bool loop, int loopStart, int loopEnd, float gain);
void SpeakerSfxGain(int id, float gain);
void SpeakerSfxStop(int id);
void SpeakerTestTone();          // debug: 0.5 s beep on the speaker

// Motion and touchpad. PollInput once per frame before the game reads its pads; the
// Get functions then describe that frame. Independent of the effects master switch.
void PollInput();
// Gyro turn for this frame in radians (calibrated, sensitivity and inversion applied).
// yaw > 0 = turn left, pitch > 0 = look up. 'moving' = a deliberate turn, not hand
// tremor. Returns false when there is no gyro (no pad, or SDL without sensors).
bool GetGyroFrame(float *yaw, float *pitch, bool *moving);
struct TouchFrame
{
	int fingers;            // 0..2 on the pad now
	float panX, panY;       // movement this frame, in touchpad widths/heights (right/down > 0)
	float zoom;             // two-finger pinch this frame: distance ratio (1 = none)
	float centreX, centreY; // where the fingers are, 0..1
	bool clicked;           // the touchpad was pressed down this frame
};
bool GetTouchFrame(TouchFrame &t); // false when there is no touchpad data
// The open DualSense as a GLFW-style gamepad state (button order and axis ranges of
// GLFWgamepadstate: 15 buttons, sticks -1..1, triggers -1 released..1 pressed), when the
// game should read it from SDL (see PadInput). glfwSeesGamepad: GLFW has a mapped gamepad.
bool GetGamepadState(bool glfwSeesGamepad, unsigned char buttons[15], float axes[6]);
bool UsingSdlInput();            // the last GetGamepadState answered true

// ---------------------------------------------------------------------
// Low level: DS5 trigger effect encoding (11 bytes per trigger).
// Exposed for Phase 2. Formats follow the community-documented DS5
// trigger modes (same encodings DSX / Nielk1's generator use).
// ---------------------------------------------------------------------
struct TriggerEffect
{
	uint8_t data[11];
};

TriggerEffect TriggerOff();
// Constant resistance from start position (0..9) to the end, strength 1..8.
TriggerEffect TriggerFeedback(int position, int strength);
// "Weapon" snap: resistance between start (2..7) and end (start+1..8), then it breaks.
TriggerEffect TriggerWeapon(int startPos, int endPos, int strength);
// Vibration from position (0..9) on, amplitude 1..8, frequency in Hz (1..255).
TriggerEffect TriggerVibration(int position, int amplitude, int frequency);

} // namespace DualSenseFX
