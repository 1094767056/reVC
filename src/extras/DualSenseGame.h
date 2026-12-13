#pragma once

// reVC glue for DualSenseFX: gathers game facts and forwards them.
// Kept separate so DualSenseFX.cpp stays free of game headers.
//
// Include after common.h (config.h). Without DUALSENSE_FX every hook below is an
// empty inline function, so the one-line hooks in game code compile to nothing.

#ifdef DUALSENSE_FX

void DualSenseGame_Update(bool inFrontendOnly); // once per frame (Idle / FrontendIdle)
void DualSenseGame_MissionPassed();             // script: mission passed tune
void DualSenseGame_Shutdown();
void DualSenseGame_LoadSettings();              // from LoadINISettings()
void DualSenseGame_SaveSettings();              // from SaveINISettings()
void DualSenseGame_DebugMenu();                 // from DebugMenuPopulate()

// Phase 4 hooks (game code -> facts)
void DualSenseGame_PlayerMeleeHit(float damage, bool withWeapon); // CPed::FightHitPed, attacker is the player
void DualSenseGame_FrontEndSound(int sound);                      // cDMAudio::PlayFrontEndSound
void DualSenseGame_Explosion(int type, float x, float y, float z); // CExplosion::AddExplosion
void DualSenseGame_PollInput();                                    // CPad::UpdatePads: gyro + touchpad
class CVehicle;
void DualSenseGame_Respray(CVehicle *veh);                         // CGarage: Pay'n'Spray done, door opening
// Camera look from the gyro this frame (radians: dBeta > 0 turns left, dAlpha > 0 looks up),
// 0 when gyro aiming doesn't apply. firstPerson: scope / first-person aim cameras, else the
// on-foot follow camera. Returns true while the controller is being turned deliberately.
bool DualSenseGame_GyroLook(bool firstPerson, float *dBeta, float *dAlpha);
// Map page: touchpad movement this frame (pan in screen fractions, pinch zoom ratio round
// cx/cy, click). False when there's no touchpad or the option is off.
bool DualSenseGame_MapTouch(float *panX, float *panY, float *zoom, float *cx, float *cy, bool *clicked);

#ifdef DUALSENSE_MENU
// Options > Controls > DualSense (MenuScreensCustom.cpp). One CFO "dynamic" entry per item.
enum
{
	DSM_STATUS,    // read-only: how the pad is connected
	DSM_EFFECTS,   // master switch
	DSM_LIGHTBAR,  // off / brightness
	DSM_LEDS,      // player LEDs
	DSM_TRIGGERS,  // off / adaptive trigger strength
	DSM_RUMBLE,    // off / rumble strength
	DSM_HAPTICS,   // off / HD haptics volume
	DSM_ENGINE,    // off / engine buzz strength
	DSM_PHONE,     // "Sounds on controller": calls, ringing, pickups, reload on the pad speaker
	DSM_SCANNER,   // the police radio on the pad speaker
	DSM_SPEAKER,   // pad speaker volume
	DSM_GYRO,      // gyro aiming: off / scopes / on foot
	DSM_GYROSENS,  // gyro sensitivity
	DSM_TOUCHMAP,  // touchpad opens the map
	DSM_COUNT
};
wchar *DualSenseMenu_Draw(int item, bool *disabled, bool hovering);
void DualSenseMenu_Press(int item, int8 action);
void DualSenseMenuRestoreDefaults(int8 action);
template<int I> wchar *DualSenseMenuDraw(bool *disabled, bool hovering) { return DualSenseMenu_Draw(I, disabled, hovering); }
template<int I> void DualSenseMenuPress(int8 action) { DualSenseMenu_Press(I, action); }
#endif

#else

inline void DualSenseGame_Update(bool) {}
inline void DualSenseGame_MissionPassed() {}
inline void DualSenseGame_Shutdown() {}
inline void DualSenseGame_LoadSettings() {}
inline void DualSenseGame_SaveSettings() {}
inline void DualSenseGame_DebugMenu() {}
inline void DualSenseGame_PlayerMeleeHit(float, bool) {}
inline void DualSenseGame_FrontEndSound(int) {}
inline void DualSenseGame_Explosion(int, float, float, float) {}
inline void DualSenseGame_PollInput() {}
class CVehicle;
inline void DualSenseGame_Respray(CVehicle *) {}
inline bool DualSenseGame_GyroLook(bool, float *dBeta, float *dAlpha) { *dBeta = *dAlpha = 0.0f; return false; }
inline bool DualSenseGame_MapTouch(float *, float *, float *, float *, float *, bool *) { return false; }

#endif // DUALSENSE_FX
