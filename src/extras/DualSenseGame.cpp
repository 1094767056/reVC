#include "common.h"

#ifdef DUALSENSE_FX

#include "DualSenseGame.h"
#include "DualSenseFX.h"

#include "World.h"
#include "Frontend.h"
#include "ModelIndices.h"
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "Vehicle.h"
#include "Wanted.h"
#include "Camera.h"
#include "ControllerConfig.h"
#include "Pad.h"
#include "Weapon.h"
#include "WeaponInfo.h"
#include "main.h"
#include "Automobile.h"
#include "Bike.h"
#include "HandlingMgr.h"
#include "Timer.h"
#include "Game.h"
#include "DMAudio.h"
#include "Explosion.h"
#include "CutsceneMgr.h"
#include "GitSHA1.h"
#include "Text.h"
#include "VehicleModelInfo.h"
#include "Font.h"
#ifdef DEBUGMENU
#include "debugmenu.h"
#endif

// Defined in re3.cpp (LOAD_INI_SETTINGS)
#ifdef LOAD_INI_SETTINGS
bool ReadIniIfExists(const char *cat, const char *key, bool *out);
bool ReadIniIfExists(const char *cat, const char *key, int32 *out);
void StoreIni(const char *cat, const char *key, int32 val);
#endif

// Save reVC.ini right away (debug menu changes), writing the player's own camera
// settings rather than the ones pad auto-aim is overriding at the moment.
static void
SaveSettingsNow(void)
{
#ifdef LOAD_INI_SETTINGS
	bool mouse3rd, freeCam;
	bool overridden = false;
#ifdef PAD_TUNING
	overridden = CPad::GetUserCameraMode(&mouse3rd, &freeCam);
#endif
	bool curMouse3rd = CCamera::m_bUseMouse3rdPerson, curFreeCam = CCamera::bFreeCam;
	if(overridden) {
		CCamera::m_bUseMouse3rdPerson = mouse3rd;
		CCamera::bFreeCam = freeCam;
	}
	SaveINISettings();
	if(overridden) {
		CCamera::m_bUseMouse3rdPerson = curMouse3rd;
		CCamera::bFreeCam = curFreeCam;
	}
#endif
}

// Debug-menu test override: -1 = use the real wanted level
static int32 gWantedOverride = -1;
static int32 gArmourOverride = -10; // -10 = off, else 0..100 %
static DualSenseFX::Facts gLastFacts;

static int
GetWeaponClass(int type)
{
	using namespace DualSenseFX;
	switch(type) {
	case WEAPONTYPE_UNARMED: return WC_NONE;
	case WEAPONTYPE_BRASSKNUCKLE:
	case WEAPONTYPE_SCREWDRIVER:
	case WEAPONTYPE_GOLFCLUB:
	case WEAPONTYPE_NIGHTSTICK:
	case WEAPONTYPE_KNIFE:
	case WEAPONTYPE_BASEBALLBAT:
	case WEAPONTYPE_HAMMER:
	case WEAPONTYPE_CLEAVER:
	case WEAPONTYPE_MACHETE:
	case WEAPONTYPE_KATANA: return WC_MELEE;
	case WEAPONTYPE_CHAINSAW: return WC_CHAINSAW;
	case WEAPONTYPE_GRENADE:
	case WEAPONTYPE_DETONATOR_GRENADE:
	case WEAPONTYPE_TEARGAS:
	case WEAPONTYPE_MOLOTOV: return WC_THROWN;
	case WEAPONTYPE_DETONATOR: return WC_DETONATOR;
	case WEAPONTYPE_CAMERA: return WC_CAMERA;
	case WEAPONTYPE_COLT45: return WC_PISTOL;
	case WEAPONTYPE_PYTHON: return WC_REVOLVER;
	case WEAPONTYPE_SHOTGUN:
	case WEAPONTYPE_STUBBY_SHOTGUN: return WC_SHOTGUN;
	case WEAPONTYPE_SPAS12_SHOTGUN: return WC_SHOTGUN_AUTO;
	case WEAPONTYPE_SNIPERRIFLE:
	case WEAPONTYPE_LASERSCOPE: return WC_SNIPER;
	case WEAPONTYPE_ROCKETLAUNCHER: return WC_ROCKET;
	case WEAPONTYPE_TEC9:
	case WEAPONTYPE_UZI:
	case WEAPONTYPE_SILENCED_INGRAM:
	case WEAPONTYPE_MP5: return WC_SMG;
	case WEAPONTYPE_M4:
	case WEAPONTYPE_RUGER: return WC_RIFLE;
	case WEAPONTYPE_M60: return WC_MG;
	case WEAPONTYPE_MINIGUN: return WC_MINIGUN;
	case WEAPONTYPE_FLAMETHROWER: return WC_FLAMETHROWER;
	default: return WC_NONE;
	}
}

// Which trigger (if any) an action is bound to. Pad button ids are those of
// MapIdToButtonId() in ControllerConfig.cpp: 5 = L2, 6 = R2.
static int
TriggerSideOf(e_ControllerAction action)
{
	int key = ControlsManager.m_aSettings[action][JOYSTICK].m_Key;
	if(key == 5) return DualSenseFX::TRIG_LEFT;
	if(key == 6) return DualSenseFX::TRIG_RIGHT;
	return DualSenseFX::TRIG_NONE;
}

// Shot / hit detection state (per weapon in hand)
static int gShotCount = 0, gHitCount = 0;
static int gTrackedType = -1;
static int32 gPrevClip = 0, gPrevTotal = 0;
static int gPrevState = WEAPONSTATE_READY;

static void
TrackWeaponEvents(CWeapon *weapon)
{
	int type = weapon->m_eWeaponType;
	if(type != gTrackedType) {
		gTrackedType = type;
		gPrevClip = weapon->m_nAmmoInClip;
		gPrevTotal = weapon->m_nAmmoTotal;
		gPrevState = weapon->m_eWeaponState;
		return;
	}
	// a shot: the clip or the total went down (reloads only move ammo into the clip)
	if(weapon->m_nAmmoInClip < gPrevClip || weapon->m_nAmmoTotal < gPrevTotal)
		gShotCount++;
	// infinite-ammo situations: count the transition into FIRING instead
	else if(weapon->m_eWeaponState == WEAPONSTATE_FIRING && gPrevState != WEAPONSTATE_FIRING &&
	        weapon->m_nAmmoInClip == gPrevClip && weapon->m_nAmmoTotal == gPrevTotal)
		gShotCount++;
	if(weapon->m_eWeaponState == WEAPONSTATE_MELEE_MADECONTACT && gPrevState != WEAPONSTATE_MELEE_MADECONTACT)
		gHitCount++;
	gPrevClip = weapon->m_nAmmoInClip;
	gPrevTotal = weapon->m_nAmmoTotal;
	gPrevState = weapon->m_eWeaponState;
}

static int
GetEngineKind(CVehicle *veh)
{
	using namespace DualSenseFX;
	tHandlingData *h = veh->pHandling;
	if(h && h->Transmission.nEngineType == 'E') return EK_NONE;   // RC toys, electric carts
	int mi = veh->GetModelIndex();
	if(veh->IsBike()) {
		if(mi == MI_FREEWAY || mi == MI_ANGEL) return EK_CHOPPER;
		if(mi == MI_FAGGIO || mi == MI_PIZZABOY) return EK_SCOOTER;
		return EK_SPORTBIKE;
	}
	if(veh->IsBoat()) return EK_BOAT;
	if(veh->IsHeli()) return EK_HELI;
	if(veh->IsPlane()) return EK_PLANE;
	if(h && h->Transmission.nEngineType == 'D') return EK_DIESEL;
	return EK_CAR;
}

static void
GatherVehicleFacts(CVehicle *veh, DualSenseFX::Facts &f)
{
	f.accelTrigger = TriggerSideOf(VEHICLE_ACCELERATE);
#ifdef PAD_TUNING
	f.twoStageThrottle = CPad::bTwoStageThrottle && CPad::bAnalogPedals && (veh->IsCar() || veh->IsBike() || veh->IsBoat());
#endif
	f.brakeTrigger = TriggerSideOf(VEHICLE_BRAKE);
	f.throttle = Clamp(veh->m_fGasPedal, 0.0f, 1.0f);
	f.brake = Clamp(veh->m_fBrakePedal, 0.0f, 1.0f);

	float speed = veh->GetMoveSpeed().Magnitude();
	f.speedKmh = speed * 180.0f;
	float vmax = veh->pHandling ? veh->pHandling->Transmission.fMaxVelocity : 0.0f;
	f.speedRatio = vmax > 0.0f ? Clamp(speed / vmax, 0.0f, 1.2f) : 0.0f;
	f.reversing = DotProduct(veh->GetMoveSpeed(), veh->GetForward()) < -0.01f;
	f.engineLoad = f.throttle * (1.0f - 0.7f * Min(f.speedRatio, 1.0f));
	f.wrecked = veh->GetStatus() == STATUS_WRECKED || veh->m_fHealth < 250.0f;

	int wheels = 0, onGround = 0;
	tWheelState *states = nil;
	if(veh->IsCar()) {
		CAutomobile *car = (CAutomobile*)veh;
		wheels = 4; onGround = car->m_nWheelsOnGround; states = car->m_aWheelState;
	} else if(veh->IsBike()) {
		CBike *bike = (CBike*)veh;
		wheels = 2; onGround = bike->m_nWheelsOnGround; states = bike->m_aWheelState;
	}
	if(states) {
		f.airborne = onGround == 0;
		for(int i = 0; i < wheels; i++) {
			if(states[i] == WHEEL_STATE_SPINNING) f.wheelSpin = true;
			if(states[i] == WHEEL_STATE_SKIDDING) f.skidding = true;
			// locked = wheel stopped or sliding under firm braking at speed (~20 km/h+)
			if((states[i] == WHEEL_STATE_FIXED || states[i] == WHEEL_STATE_SKIDDING) && f.brake > 0.6f && speed > 0.1f)
				f.wheelLock = true;
		}
	}

	// Phase 4: engine haptics
	f.engineKind = GetEngineKind(veh);
	f.engineOn = veh->bEngineOn && !f.wrecked;
	// "rpm" = where we are inside the current gear (a sawtooth that drops on each upshift)
	float rpm = Min(f.speedRatio, 1.0f);
	cTransmission *tr = veh->pHandling ? &veh->pHandling->Transmission : nil;
	int gear = veh->m_nCurrentGear;
	if(tr && (veh->IsCar() || veh->IsBike()) && gear >= 1 && gear <= tr->nNumberOfGears) {
		float hi = tr->Gears[gear].fMaxVelocity;
		float lo = gear > 1 ? tr->Gears[gear - 1].fMaxVelocity * 0.55f : 0.0f;
		float v = fabsf(DotProduct(veh->GetMoveSpeed(), veh->GetForward()));
		if(hi > lo + 0.001f)
			rpm = Clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
	}
	// spinning wheels or wheels in the air rev freely
	rpm = Max(rpm, f.throttle * (f.wheelSpin || f.airborne ? 1.0f : 0.35f));
	f.engineRpm = rpm;
}

// The game asks for pad shakes via CPad::StartShake; on GLFW builds nothing plays or
// counts them down, so do it here (same as the XInput path does on Windows).
static int
TakeGameShake(void)
{
	CPad *pad = CPad::GetPad(0);
	int freq = pad->ShakeDur > 0 ? pad->ShakeFreq : 0;
#ifndef XINPUT
	int32 step = (int32)CTimer::GetTimeStepInMilliseconds();
	if(pad->ShakeDur <= step) pad->ShakeDur = 0;
	else pad->ShakeDur -= step;
	if(pad->ShakeDur == 0) pad->ShakeFreq = 0;
#endif
	return FrontEndMenuManager.m_PrefsUseVibration ? freq : 0;
}

static void
GatherWeaponFacts(CPlayerPed *ped, DualSenseFX::Facts &f)
{
	CPad *pad = CPad::GetPad(0);
	f.controlsEnabled = !pad->ArePlayerControlsDisabled();
	f.fireTrigger = TriggerSideOf(PED_FIREWEAPON);
	f.aimTrigger = TriggerSideOf(PED_LOCK_TARGET);

	CWeapon *weapon = ped->GetWeapon();
	if(weapon == nil) return;
	int type = weapon->m_eWeaponType;
	f.weaponClass = GetWeaponClass(type);
	TrackWeaponEvents(weapon);
	f.shotCount = gShotCount;
	f.meleeHitCount = gHitCount;
	f.attacking = ped->GetPedState() == PED_ATTACK;
	f.gunSpin = type == WEAPONTYPE_MINIGUN ? Clamp(ped->m_fGunSpinSpeed / 0.45f, 0.0f, 1.0f) : 0.0f;
	f.firing = weapon->m_eWeaponState == WEAPONSTATE_FIRING;
	f.clipEmpty = weapon->m_eWeaponState == WEAPONSTATE_RELOADING ||
	              weapon->m_eWeaponState == WEAPONSTATE_OUT_OF_AMMO ||
	              weapon->m_nAmmoInClip <= 0 || weapon->m_nAmmoTotal <= 0;

	// Automatic weapons fire once per loop of the firing animation
	CWeaponInfo *info = CWeaponInfo::GetWeaponInfo((eWeaponType)type);
	if(info) {
		float loop = info->m_fAnimLoopEnd - info->m_fAnimLoopStart;
		if(loop > 0.015f && loop < 1.0f)
			f.fireRateHz = 1.0f / loop;
	}

	int camMode = TheCamera.Cams[TheCamera.ActiveCam].Mode;
	f.aiming = pad->GetTarget() || camMode == CCam::MODE_SNIPER || camMode == CCam::MODE_M16_1STPERSON ||
	           camMode == CCam::MODE_ROCKETLAUNCHER || camMode == CCam::MODE_CAMERA;
}

static int
GetVehicleKind(CVehicle *veh)
{
	if(veh == nil) return DualSenseFX::VK_NONE;
	if(veh->IsCar()) return DualSenseFX::VK_CAR;
	if(veh->IsBike()) return DualSenseFX::VK_BIKE;
	if(veh->IsBoat()) return DualSenseFX::VK_BOAT;
	if(veh->IsHeli()) return DualSenseFX::VK_HELI;
	if(veh->IsPlane()) return DualSenseFX::VK_PLANE;
	return DualSenseFX::VK_OTHER;
}

static int
GetVehicleRole(CVehicle *veh)
{
	if(veh == nil) return DualSenseFX::VR_NORMAL;
	if(veh->IsTaxi()) return DualSenseFX::VR_TAXI;
	int mi = veh->GetModelIndex();
	if(mi == MI_AMBULAN) return DualSenseFX::VR_EMERGENCY;
	if(mi == MI_FIRETRUCK) return DualSenseFX::VR_FIRE;
	if(veh->UsesSiren()) return DualSenseFX::VR_POLICE;
	return DualSenseFX::VR_NORMAL;
}

static void
GatherFacts(DualSenseFX::Facts &f)
{
	DualSenseFX::ResetFacts(f);

	CPlayerInfo &player = CWorld::Players[CWorld::PlayerInFocus];
	CPlayerPed *ped = player.m_pPed;
	if(ped == nil) return; // inGame stays false

	f.inGame = true;
	f.paused = FrontEndMenuManager.m_bMenuActive;

	// health on the standard 100-HP scale (extra max health from 100% completion counts as "full")
	f.health = Clamp(ped->m_fHealth / 100.0f, 0.0f, 1.0f);
	float maxArmour = Max(1.0f, (float)player.m_nMaxArmour);
	f.armour = Clamp(ped->m_fArmour / maxArmour, 0.0f, 1.0f);
	if(gArmourOverride >= 0) f.armour = gArmourOverride / 100.0f;

	f.wantedLevel = ped->m_pWanted ? ped->m_pWanted->GetWantedLevel() : 0;
	if(gWantedOverride >= 0) f.wantedLevel = gWantedOverride;

	switch(player.m_WBState) {
	case WBSTATE_WASTED: f.wastedBusted = DualSenseFX::WB_WASTED; break;
	case WBSTATE_BUSTED: f.wastedBusted = DualSenseFX::WB_BUSTED; break;
	default: f.wastedBusted = DualSenseFX::WB_PLAYING; break;
	}

	CVehicle *veh = FindPlayerVehicle();
	f.vehicleKind = GetVehicleKind(veh);
	f.vehicleRole = GetVehicleRole(veh);
	f.sirenOn = veh && veh->m_bSirenOrAlarm;
	f.inClub = CGame::currArea == AREA_MALIBU_CLUB;

	// confirmation rumble when the player switches the siren (same vehicle, value flipped)
	static CVehicle *sirenVeh = nil;
	static bool sirenWas = false;
	if(veh && veh == sirenVeh && veh->UsesSiren() && f.sirenOn != sirenWas)
		DualSenseFX::OnEvent(f.sirenOn ? DualSenseFX::EV_SIREN_ON : DualSenseFX::EV_SIREN_OFF);
	sirenVeh = veh;
	sirenWas = f.sirenOn;

	GatherWeaponFacts(ped, f);
	if(veh)
		GatherVehicleFacts(veh, f);
	f.gameShake = TakeGameShake();

	// Phase 4: health + armour lost since last frame (bullets, punches, falls, fire, crashes)
	static CPlayerPed *hurtPed = nil;
	static float prevHp = -1.0f;
	float hp = ped->m_fHealth + ped->m_fArmour;
	if(ped == hurtPed && prevHp >= 0.0f && hp < prevHp - 0.5f && !f.paused && player.m_WBState == WBSTATE_PLAYING)
		DualSenseFX::OnEvent(DualSenseFX::EV_DAMAGE_TAKEN, prevHp - hp);
	hurtPed = ped;
	prevHp = hp;
}

// ---------------------------------------------------------------------
// Phase 4 hooks
// ---------------------------------------------------------------------

void
DualSenseGame_PlayerMeleeHit(float damage, bool withWeapon)
{
	DualSenseFX::OnEvent(withWeapon ? DualSenseFX::EV_MELEE_LANDED : DualSenseFX::EV_PUNCH_LANDED, damage);
}

void
DualSenseGame_FrontEndSound(int sound)
{
	using namespace DualSenseFX;
	switch(sound) {
	case SOUND_FRONTEND_HIGHLIGHT_OPTION: OnEvent(EV_UI_MOVE); break;
	case SOUND_FRONTEND_ENTER_OR_ADJUST:  OnEvent(EV_UI_SELECT); break;
	case SOUND_FRONTEND_BACK:             OnEvent(EV_UI_BACK); break;
	case SOUND_FRONTEND_FAIL:             OnEvent(EV_UI_FAIL); break;
	case SOUND_FRONTEND_MENU_STARTING:    OnEvent(EV_UI_OPEN); break;
	case SOUND_PICKUP_WEAPON:
	case SOUND_PICKUP_WEAPON_BOUGHT:      OnEvent(EV_PICKUP_WEAPON); break;
	case SOUND_PICKUP_HEALTH:
	case SOUND_PICKUP_ARMOUR:
	case SOUND_PICKUP_ADRENALINE:
	case SOUND_PICKUP_BONUS:              OnEvent(EV_PICKUP_ITEM); break;
	case SOUND_PICKUP_MONEY:
	case SOUND_PICKUP_PACMAN_PILL:        OnEvent(EV_PICKUP_MONEY); break;
	case SOUND_PICKUP_HIDDEN_PACKAGE:
	case SOUND_PICKUP_PACMAN_PACKAGE:
	case SOUND_PICKUP_FLOAT_PACKAGE:
	case SOUND_EVIDENCE_PICKUP:           OnEvent(EV_PICKUP_PACKAGE); break;
	case SOUND_PART_MISSION_COMPLETE:     OnEvent(EV_CHECKPOINT); break;
	case SOUND_RACE_START_3:
	case SOUND_RACE_START_2:
	case SOUND_RACE_START_1:              OnEvent(EV_COUNTDOWN); break;
	case SOUND_RACE_START_GO:             OnEvent(EV_COUNTDOWN_GO); break;
	default: break;
	}
}

// Explosions: felt within ~25-85 m depending on size, panned to the side they're on.
// Independent of the menu's Vibration option (CPad::StartShake_Distance needs it).
void
DualSenseGame_Explosion(int type, float x, float y, float z)
{
	if(CCutsceneMgr::IsRunning()) return;
	float size;
	switch(type) {
	case EXPLOSION_MOLOTOV: size = 0.35f; break;
	case EXPLOSION_CAR:
	case EXPLOSION_CAR_QUICK:
	case EXPLOSION_BOAT:
	case EXPLOSION_HELI:
	case EXPLOSION_HELI2:
	case EXPLOSION_HELI_BOMB: size = 1.0f; break;
	default: size = 0.8f; break;   // grenade, rocket, mine, barrel, tank shell
	}
	CVector d = CVector(x, y, z) - TheCamera.GetPosition();
	float dist = d.Magnitude();
	float range = 25.0f + 60.0f * size;
	if(dist >= range) return;
	float closeness = 1.0f - dist / range;
	float intensity = size * closeness * Sqrt(closeness);   // falls off a little faster than linear
	// pan: which side of the view the blast is on
	const CVector &front = TheCamera.Cams[TheCamera.ActiveCam].Front;
	float rightX = front.y, rightY = -front.x;   // front rotated 90 degrees clockwise in the XY plane
	float d2 = Sqrt(d.x * d.x + d.y * d.y);
	float pan = d2 > 0.5f ? (d.x * rightX + d.y * rightY) / d2 : 0.0f;
	DualSenseFX::OnExplosion(intensity, pan);
}

void
DualSenseGame_Update(bool inFrontendOnly)
{
	static bool announced = false;
	if(!announced) {
		// which build is running (handy when the same tree is built on several machines)
		printf("[DualSenseFX] reVC build %s\n", g_GIT_SHA1);
		fflush(stdout);
		announced = true;
	}
	DualSenseFX::Facts f;
	if(inFrontendOnly)
		DualSenseFX::ResetFacts(f); // main menu before a game is loaded: inGame = false
	else
		GatherFacts(f);
	gLastFacts = f;
	DualSenseFX::Update(f);
}

void
DualSenseGame_Respray(CVehicle *veh)
{
	if(!veh) return;
	const RwRGBA &c = CVehicleModelInfo::ms_vehicleColourTable[veh->m_currentColour1];
	DualSenseFX::OnRespray(c.red, c.green, c.blue);
}

void
DualSenseGame_PollInput()
{
	DualSenseFX::PollInput();
	const DualSenseFX::Settings &s = DualSenseFX::GetSettings();
	DualSenseFX::TouchFrame t;
	// touchpad click in game opens the map, like the console GTAs
	if(s.touchpadMap && DualSenseFX::GetTouchFrame(t) && t.clicked &&
	   !FrontEndMenuManager.m_bMenuActive && !FrontEndMenuManager.m_bGameNotLoaded && !TheCamera.m_WideScreenOn)
		FrontEndOpenMapFromTouchpad();
}

bool
DualSenseGame_GyroLook(bool firstPerson, float *dBeta, float *dAlpha)
{
	*dBeta = *dAlpha = 0.0f;
	const DualSenseFX::Settings &s = DualSenseFX::GetSettings();
	if(s.gyroAim == DualSenseFX::GYRO_OFF) return false;
	if(!firstPerson && s.gyroAim != DualSenseFX::GYRO_ON_FOOT) return false;
	if(FrontEndMenuManager.m_bMenuActive || CPad::GetPad(0)->ArePlayerControlsDisabled()) return false;
	bool moving;
	if(!DualSenseFX::GetGyroFrame(dBeta, dAlpha, &moving)) return false;
	return moving;
}

bool
DualSenseGame_MapTouch(float *panX, float *panY, float *zoom, float *cx, float *cy, bool *clicked)
{
	DualSenseFX::TouchFrame t;
	if(!DualSenseFX::GetSettings().touchpadMap || !DualSenseFX::GetTouchFrame(t)) return false;
	*panX = t.panX;
	*panY = t.panY;
	*zoom = t.zoom;
	*cx = t.centreX;
	*cy = t.centreY;
	*clicked = t.clicked;
	return true;
}

void
DualSenseGame_MissionPassed()
{
	DualSenseFX::OnEvent(DualSenseFX::EV_MISSION_PASSED);
}

void
DualSenseGame_Shutdown()
{
	DualSenseFX::Shutdown();
}

void
DualSenseGame_LoadSettings()
{
#if defined LOAD_INI_SETTINGS && defined PAD_TUNING
	ReadIniIfExists("PadTuning", "LookSensitivity", &CPad::nLookSensitivity);
	ReadIniIfExists("PadTuning", "AimSensitivity", &CPad::nAimSensitivity);
	ReadIniIfExists("PadTuning", "LookCurve", &CPad::nLookCurve);
	ReadIniIfExists("PadTuning", "RightDeadzone", &CPad::nRightDeadzone);
	ReadIniIfExists("PadTuning", "L3Sprint", &CPad::bL3Sprint);
	ReadIniIfExists("PadTuning", "SprintToggle", &CPad::bSprintToggle);
	ReadIniIfExists("PadTuning", "AutoAim", &CPad::bPadAutoAim);
	ReadIniIfExists("PadTuning", "AutoAimSkipCops", &CPad::bAutoAimSkipCops);
	ReadIniIfExists("PadTuning", "SirenDoubleClick", &CPad::bSirenDoubleClick);
	ReadIniIfExists("PadTuning", "CamAutoFollow", &CPad::bCamAutoFollow);
	ReadIniIfExists("PadTuning", "CamFollowDelay", &CPad::nCamFollowDelay);
	ReadIniIfExists("PadTuning", "CamFollowSpeed", &CPad::nCamFollowSpeed);
	ReadIniIfExists("PadTuning", "AnalogPedals", &CPad::bAnalogPedals);
	ReadIniIfExists("PadTuning", "TwoStageThrottle", &CPad::bTwoStageThrottle);
	ReadIniIfExists("PadTuning", "LightThrottle", &CPad::nLightThrottlePct);
#endif
#ifdef LOAD_INI_SETTINGS
	DualSenseFX::Settings &s = DualSenseFX::GetSettings();
	int32 intensity = s.intensity;
	ReadIniIfExists("DualSense", "Enabled", &s.enabled);
	ReadIniIfExists("DualSense", "Intensity", &intensity);
	ReadIniIfExists("DualSense", "Lightbar", &s.lightbar);
	ReadIniIfExists("DualSense", "PlayerLEDs", &s.playerLeds);
	ReadIniIfExists("DualSense", "ArmourGlint", &s.armourGlint);
	ReadIniIfExists("DualSense", "ClubLights", &s.clubLights);
	ReadIniIfExists("DualSense", "ResprayFlash", &s.resprayFlash);
	ReadIniIfExists("DualSense", "Triggers", &s.triggers);
	ReadIniIfExists("DualSense", "Rumble", &s.rumble);
	ReadIniIfExists("DualSense", "VehicleTriggers", &s.vehicleTriggers);
	ReadIniIfExists("DualSense", "VehicleRumble", &s.vehicleRumble);
	ReadIniIfExists("DualSense", "GameShake", &s.gameShake);
	int32 trigStr = s.triggerStrength, rumbleStr = s.rumbleStrength;
	ReadIniIfExists("DualSense", "TriggerStrength", &trigStr);
	ReadIniIfExists("DualSense", "RumbleStrength", &rumbleStr);
	s.triggerStrength = trigStr;
	s.rumbleStrength = rumbleStr;
	ReadIniIfExists("DualSense", "FireAtClick", &s.fireSync);
	int32 snapOffset = s.snapOffset;
	ReadIniIfExists("DualSense", "ClickOffset", &snapOffset);
	s.snapOffset = snapOffset;
	ReadIniIfExists("DualSense", "Haptics", &s.haptics);
	int32 hapticsVol = s.hapticsVolume;
	ReadIniIfExists("DualSense", "HapticsVolume", &hapticsVol);
	s.hapticsVolume = hapticsVol;
	ReadIniIfExists("DualSense", "HapticRumble", &s.hapticRumble);
	ReadIniIfExists("DualSense", "EngineBuzz", &s.engineBuzz);
	int32 engineStr = s.engineStrength;
	ReadIniIfExists("DualSense", "EngineStrength", &engineStr);
	s.engineStrength = engineStr;
	ReadIniIfExists("DualSense", "DamageBuzz", &s.damageBuzz);
	ReadIniIfExists("DualSense", "MenuBuzz", &s.menuBuzz);
	ReadIniIfExists("DualSense", "PickupBuzz", &s.pickupBuzz);
	ReadIniIfExists("DualSense", "SpeakerPhone", &s.speakerPhone);
	ReadIniIfExists("DualSense", "PoliceScanner", &s.policeScanner);
	ReadIniIfExists("DualSense", "RingBuzz", &s.ringBuzz);
	int32 speakerVol = s.speakerVolume;
	ReadIniIfExists("DualSense", "SpeakerVolume", &speakerVol);
	s.speakerVolume = speakerVol;
	int32 gyroAim = s.gyroAim, gyroSens = s.gyroSensitivity;
	ReadIniIfExists("DualSense", "GyroAim", &gyroAim);
	ReadIniIfExists("DualSense", "GyroSensitivity", &gyroSens);
	s.gyroAim = gyroAim;
	s.gyroSensitivity = gyroSens;
	ReadIniIfExists("DualSense", "GyroInvertX", &s.gyroInvertX);
	ReadIniIfExists("DualSense", "GyroInvertY", &s.gyroInvertY);
	ReadIniIfExists("DualSense", "TouchpadMap", &s.touchpadMap);
	int32 padInput = s.padInput;
	ReadIniIfExists("DualSense", "PadInput", &padInput);
	s.padInput = padInput;
	int32 btLevel = s.btHapticsLevel;
	ReadIniIfExists("DualSense", "BluetoothHapticsGain", &btLevel);
	s.btHapticsLevel = btLevel;
	int32 btBuffer = s.btBufferLength;
	ReadIniIfExists("DualSense", "BluetoothHapticsBuffer", &btBuffer);
	s.btBufferLength = btBuffer;
	s.intensity = intensity;
	DualSenseFX::SettingsChanged();
#endif
}

void
DualSenseGame_SaveSettings()
{
#if defined LOAD_INI_SETTINGS && defined PAD_TUNING
	StoreIni("PadTuning", "LookSensitivity", CPad::nLookSensitivity);
	StoreIni("PadTuning", "AimSensitivity", CPad::nAimSensitivity);
	StoreIni("PadTuning", "LookCurve", CPad::nLookCurve);
	StoreIni("PadTuning", "RightDeadzone", CPad::nRightDeadzone);
	StoreIni("PadTuning", "L3Sprint", (int32)CPad::bL3Sprint);
	StoreIni("PadTuning", "SprintToggle", (int32)CPad::bSprintToggle);
	StoreIni("PadTuning", "AutoAim", (int32)CPad::bPadAutoAim);
	StoreIni("PadTuning", "AutoAimSkipCops", (int32)CPad::bAutoAimSkipCops);
	StoreIni("PadTuning", "SirenDoubleClick", (int32)CPad::bSirenDoubleClick);
	StoreIni("PadTuning", "CamAutoFollow", (int32)CPad::bCamAutoFollow);
	StoreIni("PadTuning", "CamFollowDelay", CPad::nCamFollowDelay);
	StoreIni("PadTuning", "CamFollowSpeed", CPad::nCamFollowSpeed);
	StoreIni("PadTuning", "AnalogPedals", (int32)CPad::bAnalogPedals);
	StoreIni("PadTuning", "TwoStageThrottle", (int32)CPad::bTwoStageThrottle);
	StoreIni("PadTuning", "LightThrottle", CPad::nLightThrottlePct);
#endif
#ifdef LOAD_INI_SETTINGS
	DualSenseFX::Settings &s = DualSenseFX::GetSettings();
	StoreIni("DualSense", "Enabled", (int32)s.enabled);
	StoreIni("DualSense", "Intensity", (int32)s.intensity);
	StoreIni("DualSense", "Lightbar", (int32)s.lightbar);
	StoreIni("DualSense", "PlayerLEDs", (int32)s.playerLeds);
	StoreIni("DualSense", "ArmourGlint", (int32)s.armourGlint);
	StoreIni("DualSense", "ClubLights", (int32)s.clubLights);
	StoreIni("DualSense", "ResprayFlash", (int32)s.resprayFlash);
	StoreIni("DualSense", "Triggers", (int32)s.triggers);
	StoreIni("DualSense", "Rumble", (int32)s.rumble);
	StoreIni("DualSense", "VehicleTriggers", (int32)s.vehicleTriggers);
	StoreIni("DualSense", "VehicleRumble", (int32)s.vehicleRumble);
	StoreIni("DualSense", "GameShake", (int32)s.gameShake);
	StoreIni("DualSense", "TriggerStrength", (int32)s.triggerStrength);
	StoreIni("DualSense", "RumbleStrength", (int32)s.rumbleStrength);
	StoreIni("DualSense", "FireAtClick", (int32)s.fireSync);
	StoreIni("DualSense", "ClickOffset", (int32)s.snapOffset);
	StoreIni("DualSense", "Haptics", (int32)s.haptics);
	StoreIni("DualSense", "HapticsVolume", (int32)s.hapticsVolume);
	StoreIni("DualSense", "HapticRumble", (int32)s.hapticRumble);
	StoreIni("DualSense", "EngineBuzz", (int32)s.engineBuzz);
	StoreIni("DualSense", "EngineStrength", (int32)s.engineStrength);
	StoreIni("DualSense", "DamageBuzz", (int32)s.damageBuzz);
	StoreIni("DualSense", "MenuBuzz", (int32)s.menuBuzz);
	StoreIni("DualSense", "PickupBuzz", (int32)s.pickupBuzz);
	StoreIni("DualSense", "SpeakerPhone", (int32)s.speakerPhone);
	StoreIni("DualSense", "PoliceScanner", (int32)s.policeScanner);
	StoreIni("DualSense", "RingBuzz", (int32)s.ringBuzz);
	StoreIni("DualSense", "SpeakerVolume", (int32)s.speakerVolume);
	StoreIni("DualSense", "GyroAim", (int32)s.gyroAim);
	StoreIni("DualSense", "GyroSensitivity", (int32)s.gyroSensitivity);
	StoreIni("DualSense", "GyroInvertX", (int32)s.gyroInvertX);
	StoreIni("DualSense", "GyroInvertY", (int32)s.gyroInvertY);
	StoreIni("DualSense", "TouchpadMap", (int32)s.touchpadMap);
	StoreIni("DualSense", "PadInput", (int32)s.padInput);
	StoreIni("DualSense", "BluetoothHapticsGain", (int32)s.btHapticsLevel);
	StoreIni("DualSense", "BluetoothHapticsBuffer", (int32)s.btBufferLength);
#endif
}

#ifdef DUALSENSE_MENU
// ---------------------------------------------------------------------
// Options > Controls > DualSense. Left/right step a value, Cross/Enter steps it up and
// wraps round. Strengths show the setting's real value, so numbers tuned in the debug
// menu (e.g. engine 35 %) display as they are and snap to the menu's steps on change.

struct DSMenuLevel
{
	bool *on;     // nil: no separate switch, 0 % means off (rumble)
	int *value;
	int min, max, step, def;
	bool canBeOff;
};

static bool
DSMenuLevelFor(int item, DSMenuLevel &l)
{
	DualSenseFX::Settings &s = DualSenseFX::GetSettings();
	switch(item) {
	case DSM_LIGHTBAR: l = { &s.lightbar, &s.intensity, 10, 100, 10, 100, true }; return true;
	case DSM_TRIGGERS: l = { &s.triggers, &s.triggerStrength, 25, 200, 25, 100, true }; return true;
	case DSM_RUMBLE: l = { nil, &s.rumbleStrength, 25, 200, 25, 100, true }; return true;
	case DSM_HAPTICS: l = { &s.haptics, &s.hapticsVolume, 25, 200, 25, 100, true }; return true;
	case DSM_ENGINE: l = { &s.engineBuzz, &s.engineStrength, 10, 100, 10, 50, true }; return true;
	case DSM_SPEAKER: l = { nil, &s.speakerVolume, 25, 200, 25, 100, false }; return true;
	case DSM_GYROSENS: l = { nil, &s.gyroSensitivity, 25, 400, 25, 100, false }; return true;
	}
	return false;
}

static bool *
DSMenuSwitchFor(int item)
{
	DualSenseFX::Settings &s = DualSenseFX::GetSettings();
	switch(item) {
	case DSM_EFFECTS: return &s.enabled;
	case DSM_LEDS: return &s.playerLeds;
	case DSM_PHONE: return &s.speakerPhone;
	case DSM_SCANNER: return &s.policeScanner;
	case DSM_TOUCHMAP: return &s.touchpadMap;
	}
	return nil;
}

static bool
DSMenuIsOn(const DSMenuLevel &l)
{
	return l.on ? *l.on : *l.value > 0;
}

// dir: -1 left, +1 right, 0 Cross/Enter (up, wrapping round)
static void
DSMenuStep(const DSMenuLevel &l, int dir)
{
	bool wrap = dir == 0;
	if(wrap) dir = 1;
	if(!DSMenuIsOn(l)) {
		if(dir < 0) return;
		int v = *l.value < l.min ? l.def : *l.value;
		if(l.on) *l.on = true;
		*l.value = Clamp(v, l.min, l.max);
		return;
	}
	// out of range: clamping is the step; off the step grid: go to the next grid line
	// that way; on the grid: one step
	int v = Clamp(*l.value, l.min, l.max);
	int off = (v - l.min) % l.step;
	if(off != 0)
		v = dir > 0 ? v - off + l.step : v - off;
	else if(v == *l.value)
		v += dir * l.step;
	if(v > l.max) {
		if(!wrap) v = l.max;
		else if(l.canBeOff) { if(l.on) *l.on = false; else *l.value = 0; return; }
		else v = l.min;
	}
	if(v < l.min) {
		if(!l.canBeOff) v = l.min;
		else { if(l.on) *l.on = false; else *l.value = 0; return; }
	}
	*l.value = v;
}

wchar *
DualSenseMenu_Draw(int item, bool *disabled, bool hovering)
{
	static wchar text[DSM_COUNT][32];
	DualSenseFX::Settings &s = DualSenseFX::GetSettings();
	if(item < 0 || item >= DSM_COUNT) return nil;

	if(item == DSM_STATUS) {
		*disabled = true;
		if(!DualSenseFX::IsActive()) return TheText.Get("FDS_NON");
		if(DualSenseFX::IsBluetooth()) return TheText.Get(DualSenseFX::HapticsActive() ? "FDS_BHA" : "FDS_BT");
		return TheText.Get(DualSenseFX::HapticsActive() ? "FDS_UHA" : "FDS_USB");
	}
	// effects items grey out with the master switch; gyro and touchpad are input, not effects
	if(item != DSM_EFFECTS && item < DSM_GYRO && !s.enabled) *disabled = true;
	if(item == DSM_GYROSENS && s.gyroAim == DualSenseFX::GYRO_OFF) *disabled = true;
	if(item == DSM_GYRO) {
		static const char *names[] = { "FEM_OFF", "FDS_GSC", "FDS_GFT" };
		return TheText.Get(names[Clamp(s.gyroAim, 0, (int)DualSenseFX::GYRO_COUNT - 1)]);
	}
	if(item == DSM_ENGINE && !s.haptics) *disabled = true;
	if(item == DSM_SPEAKER && !s.speakerPhone && !s.policeScanner) *disabled = true;

	if(bool *sw = DSMenuSwitchFor(item))
		return TheText.Get(*sw ? "FEM_ON" : "FEM_OFF");
	DSMenuLevel l;
	if(!DSMenuLevelFor(item, l)) return nil;
	if(!DSMenuIsOn(l)) return TheText.Get("FEM_OFF");
	char buf[16];
	sprintf(buf, "%d%%", *l.value);
	AsciiToUnicode(buf, text[item]);
	return text[item];
}

void
DualSenseMenu_Press(int item, int8 action)
{
	int dir;
	if(action == FEOPTION_ACTION_LEFT) dir = -1;
	else if(action == FEOPTION_ACTION_RIGHT) dir = 1;
	else if(action == FEOPTION_ACTION_SELECT) dir = 0;
	else return;

	DualSenseFX::Settings &s = DualSenseFX::GetSettings();
	if(item == DSM_GYRO) {
		int n = DualSenseFX::GYRO_COUNT;
		if(dir == 0) s.gyroAim = (s.gyroAim + 1) % n;
		else s.gyroAim = Clamp(s.gyroAim + dir, 0, n - 1);
	} else if(bool *sw = DSMenuSwitchFor(item))
		*sw = dir == 0 ? !*sw : dir > 0;
	else {
		DSMenuLevel l;
		if(!DSMenuLevelFor(item, l)) return;
		DSMenuStep(l, dir);
	}
	DualSenseFX::SettingsChanged();
	SaveSettingsNow();

	// a taste of the new setting
	if(item == DSM_HAPTICS && s.haptics)
		DualSenseFX::PlayHaptic(DualSenseFX::HC_PICKUP_ITEM, 1.0f, 0.0f);
	else if((item == DSM_SPEAKER && (s.speakerPhone || s.policeScanner)) || (item == DSM_PHONE && s.speakerPhone) ||
	        (item == DSM_SCANNER && s.policeScanner))
		DualSenseFX::SpeakerTestTone();
}

void
DualSenseMenuRestoreDefaults(int8 action)
{
	if(action != FEOPTION_ACTION_SELECT) return;
	DualSenseFX::RestoreDefaults();
	SaveSettingsNow();
}
#endif

#ifdef DEBUGMENU
static void DSChanged(void) { DualSenseFX::SettingsChanged(); SaveSettingsNow(); }
static void PadChanged(void) { SaveSettingsNow(); }
static void DSPreviewPass(void) { DualSenseFX::StartPreview(DualSenseFX::PREVIEW_MISSION_PASSED); }
static void DSPreviewWasted(void) { DualSenseFX::StartPreview(DualSenseFX::PREVIEW_WASTED); }
static void DSPreviewBusted(void) { DualSenseFX::StartPreview(DualSenseFX::PREVIEW_BUSTED); }
static void DSPreviewClub(void) { DualSenseFX::StartPreview(DualSenseFX::PREVIEW_CLUB); }
static void
DSPreviewRespray(void)
{
	// the current car's paint, or a random colour from the game's table on foot
	if(FindPlayerVehicle())
		DualSenseGame_Respray(FindPlayerVehicle());
	else {
		static int n = 0;
		const RwRGBA &c = CVehicleModelInfo::ms_vehicleColourTable[(n++ * 37) % 95];
		DualSenseFX::OnRespray(c.red, c.green, c.blue);
	}
}
static void DSTestShot(void) { DualSenseFX::SimulateShot(); }
static void DSListAudio(void) { DualSenseFX::ListAudioDevices(); }
static void DSSpeakerTest(void) { DualSenseFX::SpeakerTestTone(); }
static void DSTestBlast(void) { DualSenseFX::OnExplosion(1.0f, 0.0f); }
static void DSReleaseChanged(void) { DualSenseFX::SettingsChanged(); } // debug only, not saved
static int32 gTestCue = DualSenseFX::HC_TEST_LEFT;

static void
DSPlayTestCue(void)
{
	if(!DualSenseFX::HapticsActive()) {
		printf("[DualSenseFX] haptics not active (needs the pad on USB and its 4-channel audio device; "
		       "try \"Haptics: list audio devices\")\n");
		fflush(stdout);
		return;
	}
	DualSenseFX::PlayHaptic(gTestCue, 1.0f, 0.0f);
}

static void
DSStatus(void)
{
	DualSenseFX::PrintStatus();
	const DualSenseFX::Facts &f = gLastFacts;
	printf("[DualSenseFX] weapon: %s, %.1f shots/s, clipEmpty=%d firing=%d aiming=%d, fire on %s, aim on %s, "
	       "controls=%d, press point L2=%.2f R2=%.2f\n",
	       DualSenseFX::WeaponClassName(f.weaponClass), f.fireRateHz, f.clipEmpty, f.firing, f.aiming,
	       f.fireTrigger == 0 ? "L2" : f.fireTrigger == 1 ? "R2" : "-", f.aimTrigger == 0 ? "L2" : f.aimTrigger == 1 ? "R2" : "-",
	       f.controlsEnabled, DualSenseFX::GetTriggerPressPoint(0), DualSenseFX::GetTriggerPressPoint(1));
#ifdef PAD_TUNING
	{
		uint32 now = CTimer::GetTimeInMilliseconds();
		printf("[DualSenseFX] camera: mode=%d mouseCam=%d padActive=%d autoFollow=%d walkStick=%.2f lookIdle=%ums followed %ums ago\n",
		       TheCamera.Cams[TheCamera.ActiveCam].Mode, CCamera::m_bUseMouse3rdPerson, CPad::IsAffectedByController,
		       CPad::bCamAutoFollow, CPad::fPadWalkAmount, now - CPad::nLastLookInputTime,
		       CPad::nCamFollowActiveTime ? now - CPad::nCamFollowActiveTime : 0);
	}
#endif
	if(f.vehicleKind != DualSenseFX::VK_NONE)
		printf("[DualSenseFX] vehicle: kind=%d %.0f km/h (%.0f%% of top) gas=%.2f brake=%.2f load=%.2f air=%d spin=%d skid=%d lock=%d rev=%d wrecked=%d shake=%d engine kind=%d on=%d rpm=%.2f\n",
		       f.vehicleKind, f.speedKmh, f.speedRatio * 100.0f, f.throttle, f.brake, f.engineLoad, f.airborne, f.wheelSpin,
		       f.skidding, f.wheelLock, f.reversing, f.wrecked, f.gameShake, f.engineKind, f.engineOn, f.engineRpm);
	fflush(stdout);
}
#endif

void
DualSenseGame_DebugMenu()
{
#if defined DEBUGMENU && defined PAD_TUNING
	DebugMenuAddVar("Pad controls", "Look sensitivity %", &CPad::nLookSensitivity, PadChanged, 10, 10, 300, nil);
	DebugMenuAddVar("Pad controls", "Aim sensitivity % (scopes)", &CPad::nAimSensitivity, PadChanged, 10, 10, 300, nil);
	DebugMenuAddVar("Pad controls", "Look curve x10 (10=linear)", &CPad::nLookCurve, PadChanged, 1, 10, 30, nil);
	DebugMenuAddVar("Pad controls", "Right stick deadzone %", &CPad::nRightDeadzone, PadChanged, 1, 0, 40, nil);
	DebugMenuAddVarBool8("Pad controls", "Auto-aim (lock-on)", &CPad::bPadAutoAim, PadChanged);
	DebugMenuAddVarBool8("Pad controls", "Auto-aim skips cops (0 stars)", &CPad::bAutoAimSkipCops, PadChanged);
	DebugMenuAddVarBool8("Pad controls", "Siren: double-click L3", &CPad::bSirenDoubleClick, PadChanged);
	DebugMenuAddVarBool8("Pad controls", "Auto-follow + stick turns Tommy", &CPad::bCamAutoFollow, PadChanged);
	DebugMenuAddVarBool8("Pad controls", "Log auto-follow (terminal)", &CPad::bCamFollowLog, nil);
	DebugMenuAddVar("Pad controls", "Auto-follow delay ms", &CPad::nCamFollowDelay, PadChanged, 250, 0, 5000, nil);
	DebugMenuAddVar("Pad controls", "Auto-follow speed %", &CPad::nCamFollowSpeed, PadChanged, 10, 10, 300, nil);
	DebugMenuAddVarBool8("Pad controls", "L3 sprint while moving", &CPad::bL3Sprint, PadChanged);
	DebugMenuAddVarBool8("Pad controls", "Sprint button toggles", &CPad::bSprintToggle, PadChanged);
	DebugMenuAddVarBool8("Pad controls", "Analog throttle/brake", &CPad::bAnalogPedals, PadChanged);
	DebugMenuAddVarBool8("Pad controls", "Two-stage throttle", &CPad::bTwoStageThrottle, PadChanged);
	DebugMenuAddVar("Pad controls", "Light throttle %", &CPad::nLightThrottlePct, PadChanged, 5, 20, 90, nil);
#endif
#ifdef DEBUGMENU
	static const char *wantedNames[] = { "off", "0", "1", "2", "3", "4", "5", "6" };
	DualSenseFX::Settings &s = DualSenseFX::GetSettings();
	DebugMenuAddVarBool8("DualSense", "Enabled", &s.enabled, DSChanged);
	DebugMenuAddVar("DualSense", "Lightbar brightness %", (int32_t*)&s.intensity, DSChanged, 10, 0, 100, nil);
	DebugMenuAddVarBool8("DualSense", "Lightbar FX", &s.lightbar, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Player LEDs", &s.playerLeds, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Armour glint", &s.armourGlint, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Malibu Club lights", &s.clubLights, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Pay'n'Spray flash", &s.resprayFlash, DSChanged);
	DebugMenuAddVar("DualSense", "Override armour % (-10=off)", &gArmourOverride, nil, 10, -10, 100, nil);
	DebugMenuAddVarBool8("DualSense", "Trigger FX", &s.triggers, DSChanged);
	DebugMenuAddVar("DualSense", "Trigger strength %", (int32_t*)&s.triggerStrength, DSChanged, 10, 0, 200, nil);
	DebugMenuAddVarBool8("DualSense", "Weapon rumble", &s.rumble, DSChanged);
	DebugMenuAddVar("DualSense", "Rumble strength %", (int32_t*)&s.rumbleStrength, DSChanged, 10, 0, 200, nil);
	DebugMenuAddVarBool8("DualSense", "Vehicle triggers", &s.vehicleTriggers, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Vehicle rumble", &s.vehicleRumble, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Game shake (crashes, blasts)", &s.gameShake, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Fire at click", &s.fireSync, DSChanged);
	DebugMenuAddVar("DualSense", "Click offset %", (int32_t*)&s.snapOffset, DSChanged, 2, -20, 20, nil);
	DebugMenuAddVarBool8("DualSense", "HD haptics (USB)", &s.haptics, DSChanged);
	DebugMenuAddVar("DualSense", "Haptics volume %", (int32_t*)&s.hapticsVolume, DSChanged, 10, 0, 200, nil);
	DebugMenuAddVar("DualSense", "Bluetooth haptics level %", (int32_t*)&s.btHapticsLevel, DSChanged, 5, 0, 200, nil);
	DebugMenuAddVar("DualSense", "Bluetooth haptics buffer", (int32_t*)&s.btBufferLength, DSChanged, 8, 16, 255, nil);
	DebugMenuAddVarBool8("DualSense", "Bluetooth haptics: 2 frames/report", &s.btTwoFrames, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Rumble through haptics", &s.hapticRumble, DSChanged);
	// the debug menu shows strings[value - lowerBound], and this list starts at 1 (no "none")
	static const char *cueNames[DualSenseFX::HC_COUNT - 1];
	for(int i = 1; i < DualSenseFX::HC_COUNT; i++)
		cueNames[i - 1] = DualSenseFX::HapticCueName(i);
	DebugMenuEntry *tc = DebugMenuAddVar("DualSense", "Haptics test cue", &gTestCue, nil, 1, 1, DualSenseFX::HC_COUNT - 1, cueNames);
	DebugMenuEntrySetWrap(tc, true);
	DebugMenuAddCmd("DualSense", "Haptics: play test cue", DSPlayTestCue);
	DebugMenuAddCmd("DualSense", "Haptics: list audio devices", DSListAudio);
	static const char *releaseNames[] = { "0: zero, bits 01+02", "1: zero, bit 01", "2: bit 02 only", "3: nothing" };
	DebugMenuEntry *hr = DebugMenuAddVar("DualSense", "Haptics: HID release (test)", (int32_t*)&s.hidRelease,
	                                     DSReleaseChanged, 1, 0, DualSenseFX::HID_RELEASE_COUNT - 1, releaseNames);
	DebugMenuEntrySetWrap(hr, true);
	DebugMenuAddVarBool8("DualSense", "Engine buzz", &s.engineBuzz, DSChanged);
	DebugMenuAddVar("DualSense", "Engine buzz strength %", (int32_t*)&s.engineStrength, DSChanged, 10, 0, 200, nil);
	DebugMenuAddVarBool8("DualSense", "Damage buzz", &s.damageBuzz, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Menu buzz", &s.menuBuzz, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Pickup / checkpoint buzz", &s.pickupBuzz, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Sounds on pad speaker (calls, pickups, reload)", &s.speakerPhone, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Police scanner on pad speaker", &s.policeScanner, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Phone ring buzz", &s.ringBuzz, DSChanged);
	DebugMenuAddVar("DualSense", "Pad speaker volume %", (int32_t*)&s.speakerVolume, DSChanged, 10, 0, 200, nil);
	static const char *gyroNames[] = { "Off", "Scopes", "On foot" };
	DebugMenuEntry *gy = DebugMenuAddVar("DualSense", "Gyro aiming", (int32_t*)&s.gyroAim, DSChanged, 1,
	                                     0, DualSenseFX::GYRO_COUNT - 1, gyroNames);
	DebugMenuEntrySetWrap(gy, true);
	DebugMenuAddVar("DualSense", "Gyro sensitivity %", (int32_t*)&s.gyroSensitivity, DSChanged, 10, 10, 400, nil);
	DebugMenuAddVarBool8("DualSense", "Gyro invert left/right", &s.gyroInvertX, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Gyro invert up/down", &s.gyroInvertY, DSChanged);
	DebugMenuAddVarBool8("DualSense", "Touchpad opens map", &s.touchpadMap, DSChanged);
	static const char *padInputNames[] = { "Auto (SDL on Bluetooth)", "SDL", "GLFW" };
	DebugMenuEntry *pi = DebugMenuAddVar("DualSense", "Buttons & sticks from", (int32_t*)&s.padInput, DSChanged, 1,
	                                     0, DualSenseFX::PADINPUT_COUNT - 1, padInputNames);
	DebugMenuEntrySetWrap(pi, true);
	DebugMenuAddCmd("DualSense", "Test: explosion (full)", DSTestBlast);
	DebugMenuAddCmd("DualSense", "Speaker: test tone", DSSpeakerTest);
	DebugMenuAddVar("DualSense", "Speaker: pad volume byte (test)", (int32_t*)&s.speakerHidVolume, DSReleaseChanged, 10, 0, 255, nil);
	static const char *pathNames[] = { "0: headphones", "1: mono headphones", "2: hp + speaker", "3: speaker" };
	DebugMenuEntry *sp = DebugMenuAddVar("DualSense", "Speaker: output path (test)", (int32_t*)&s.speakerPath,
	                                     DSReleaseChanged, 1, 0, DualSenseFX::SPEAKER_PATH_COUNT - 1, pathNames);
	DebugMenuEntrySetWrap(sp, true);
	static const char *testNames[DualSenseFX::WC_COUNT];
	for(int i = 0; i < DualSenseFX::WC_COUNT; i++)
		testNames[i] = i == 0 ? "off" : DualSenseFX::WeaponClassName(i);
	DebugMenuEntry *tw = DebugMenuAddVar("DualSense", "Test weapon (R2)", (int32_t*)&s.testWeapon, DSChanged, 1, 0, DualSenseFX::WC_COUNT - 1, testNames);
	DebugMenuEntrySetWrap(tw, true);
	DebugMenuAddVarBool8("DualSense", "Test: keep firing", &s.testFiring, DSChanged);
	DebugMenuAddCmd("DualSense", "Test: one shot", DSTestShot);
	static const char *probeNames[] = { "off", "bit 0", "bit 1", "bit 2", "bit 3", "bit 4" };
	DebugMenuEntry *p = DebugMenuAddVar("DualSense", "LED probe", (int32_t*)&s.ledProbe, nil, 1, -1, 4, probeNames);
	DebugMenuEntrySetWrap(p, true);
	DebugMenuEntry *e = DebugMenuAddVar("DualSense", "Override wanted", &gWantedOverride, nil, 1, -1, 6, wantedNames);
	DebugMenuEntrySetWrap(e, true);
	DebugMenuAddCmd("DualSense", "Preview mission passed", DSPreviewPass);
	DebugMenuAddCmd("DualSense", "Preview wasted", DSPreviewWasted);
	DebugMenuAddCmd("DualSense", "Preview busted", DSPreviewBusted);
	DebugMenuAddCmd("DualSense", "Preview Malibu Club lights", DSPreviewClub);
	DebugMenuAddCmd("DualSense", "Preview Pay'n'Spray", DSPreviewRespray);
	DebugMenuAddCmd("DualSense", "Print status", DSStatus);
#endif
}

#endif // DUALSENSE_FX
