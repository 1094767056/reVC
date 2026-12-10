#pragma once

// reVC glue for DualSenseFX: gathers game facts and forwards them.
// Kept separate so DualSenseFX.cpp stays free of game headers.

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
