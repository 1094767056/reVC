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
	DSM_PHONE,     // phone calls + ringing on the pad speaker
	DSM_SPEAKER,   // pad speaker volume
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

#endif // DUALSENSE_FX
