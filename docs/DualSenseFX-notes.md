# DualSenseFX for reVC: handoff notes

Status as of 13 Dec 2026: all features (lightbar, LEDs, adaptive triggers, rumble, HD haptics and the pad speaker over USB audio, pad controls) are done and tested in game on **Linux** (ThinkStation, SDL 3.4.2), **Windows 10** (GL3 + GLFW + OpenAL) and **macOS** (Mac mini M4, SDL 3.4.22), with the DualSense on USB. Over Bluetooth, input and HD haptics are tested on macOS and Linux, and the speaker on Linux (see the last sections). The phase sections below are the history, oldest first; Phase 7 is Windows and Phase 8 is macOS.

## Goals and ground rules

- PS5 DualSense support for reVC (GTA Vice City, PC build). Linux first; Windows and macOS later. The Nintendo Switch build is out of scope.
- Keep it as close as possible to the original PC experience. Don't change save games, and don't make players change files they already have.
- Game code only reports facts. The module merges them into one controller state and sends it at about 30 Hz.
- If SDL or the pad is missing, or sending fails, the game runs exactly as before.

## Build and run

```
./premake5 --with-librw gmake2
cd build && make config=debug_linux-amd64-librw_gl3_glfw-oal
```

- The binary is `bin/linux-amd64-librw_gl3_glfw-oal/Debug/reVC`. Copy it into the game folder (or symlink it).
- Also copy `gamefiles/` into the game folder, including the new `models/ps5btns.txd`.
- `premake5.lua` links `dl` on Linux.
- SDL is loaded at runtime with dlopen: SDL3 first, then SDL2 ≥ 2.0.16. GLFW still owns input.
- Effects go out as the raw 47-byte DS5 effects block through `SDL_SendGamepadEffect` (SDL3) or `SDL_GameControllerSendEffect` (SDL2).
- The SDL3 path is now in use (SDL 3.4.2). No udev rule was needed for USB; `utils/linux/70-dualsense.rules` is optional.

## Files

| File | Role |
|---|---|
| `src/extras/DualSenseFX.h/.cpp` | Core module with no game headers: SDL loader, `Facts`, `Settings`, the compositor (lightbar, LEDs, triggers, rumble), packet build and send |
| `src/extras/DualSenseAudio.h/.cpp` | Phase 4: the controller's USB audio device through the same SDL (SDL3 audio stream / SDL2 audio device), haptics synth (cues + motor emulation) on channels 3–4. Internal to the module |
| `src/extras/DualSenseGame.h/.cpp` | Game glue: `GatherFacts`, weapon and vehicle facts, settings load/save in `reVC.ini`, debug menu pages "DualSense" and "Pad controls" |
| `src/core/Pad.h/.cpp` | `PAD_TUNING`: stick curve and deadzone, L2 aim-mode camera override, sprint latch, siren/horn gesture, auto-follow input |
| `src/core/Cam.cpp` | Auto-follow in `Process_FollowPedWithMouse`; console aim camera distance 3.7 while L2 is held |
| `src/peds/PlayerPed.cpp/.h`, `src/peds/Ped.cpp` | Pad lock-on (camera-relative targeting, D-pad target switching, re-target, body turn), pad turn-to-run |
| `src/skel/glfw/glfw.cpp` | Trigger press point from the module, trigger depth, right-stick radial deadzone, analog pedals and two-stage throttle |
| `src/core/ControllerConfig.cpp` | `MODERN_GAMEPAD_LAYOUT` defaults; prompt text built from the real binding (`GetPadButtonName`, `GetWideStringOfCommandKeys`) |
| `src/core/Frontend.h/.cpp`, `MenuScreensCustom.cpp` | "Controller type" option on Options → Controls (DualSense icons via `LoadControllerButtonIcons`); centred "LABEL: VALUE" for that option; the Options → Controls → DualSense page (`DUALSENSE_MENU`, logic in `DualSenseGame.cpp`); Circle resumes from the pause menu; analog map scrolling |
| `src/text/Text.cpp` | English fallbacks for missing GXT keys (`FEC_DS5`, `FEC_TYP`, …) |
| `src/extras/debugmenu.cpp` | Debug menu on the pad: PS toggles, D-pad navigates, L1/R1 page, Cross selects, Circle goes back |
| `src/core/main.cpp`, `re3.cpp`, `src/control/Script4.cpp` | Hooks: update/shutdown, ini load/save, debug menu, mission passed |
| `src/vehicles/Automobile.cpp` | Siren double-click / horn hold gesture |
| `src/weapons/WeaponEffects.cpp` | Coral and violet lock-on marker (`VICE_TARGET_COLOURS`) |
| `gamefiles/models/ps5btns.txd` | DualSense button icons, generated from `ps3btns.txd` (monochrome face buttons, Create/Options glyphs) |

The `config.h` defines are `DUALSENSE_FX` (the controller effects: lightbar, triggers, rumble, haptics, speaker), `PAD_TUNING`, `MODERN_GAMEPAD_LAYOUT`, `RIGHT_STICK_SNIPER_AIM`, `VICE_TARGET_COLOURS`, `TRIANGLE_AND_CIRCLE_BACK_BUTTON` and `CONTROLLER_TYPE_SETTING`.

**Switching things off:**
- **`DUALSENSE_FX` off:** every `DualSenseGame_*` hook is an empty inline function (`DualSenseGame.h`), `DualSenseGame.cpp` compiles to nothing, phone routing never turns on (`CStream::SetPadPhone`), and `glfw.cpp` uses the stock trigger threshold. The pad features (`PAD_TUNING` etc.) still work, on any controller.
- **Everything off** (`DUALSENSE_FX`, `PAD_TUNING`, `MODERN_GAMEPAD_LAYOUT`, `RIGHT_STICK_SNIPER_AIM`, `VICE_TARGET_COLOURS`, and `TRIANGLE_BACK_BUTTON` instead of `TRIANGLE_AND_CIRCLE_BACK_BUTTON`): checked by preprocessing every changed `.cpp` against stock `7ca74c16`. Only these are left:
  - dead code: the speaker routing in `stream.cpp`, and pad input in `debugmenu.cpp`, which needs `PAD_TUNING`
  - two harmless fixes: `Text.cpp` English fallbacks for missing GXT keys, and the debug menu giving camera control back when it closes (stock left `DisablePlayerControls` set)
  - equivalent rewrites: `CPad::GetSprint`, `RotatePlayerToTrackTarget`, and formatting
- The core module (`DualSenseFX.cpp`, `DualSenseAudio.cpp`) is always compiled but inert unless called, and premake still links `dl`.

## What it does

- **Lightbar.**
  - Menus: a slow Vice City neon cycle (pink, coral, magenta, violet).
  - Health: green, then amber, then red, pulsing below 25 HP. Health is scaled to 100 HP, so 200 max HP still reads full.
  - Armour: an optional cyan glint.
  - Wanted level of 2 or more: red/blue police flash, faster with more stars. Six stars: a strobe.
  - Siren on: red/blue in police cars, red/white in ambulances, red/yellow in fire trucks. Taxis: yellow.
  - Wasted: red fade. Busted: blue fade. Mission passed: gold flashes.
  - Malibu Club interior (`CGame::currArea == AREA_MALIBU_CLUB`): disco lights at 105 BPM. Low health and police lights still win over it.
- **Player LEDs:** wanted stars, filled from the centre outwards (`0x04, 0x0A, 0x15, 0x1B, 0x1F`). In the club, with no stars, they step once per beat through patterns that change every 2 bars (`gLedPatterns`).
- **Weapon triggers:** a per-class feel table (`gWeaponFeel`).
  - Effect modes: 0x21 resistance, 0x25 click, 0x26 vibration, 0x05 off.
  - Effects follow real events: a shot is detected when ammo drops, a melee hit when it connects. Also chainsaw rev, minigun spin, and a limp trigger on an empty clip.
  - The game's fire press point is moved onto the trigger's click ("Fire at click").
- **Vehicles:**
  - Two-stage throttle: a light zone, then a wall (trigger zones `THROTTLE_WALL_START` 5 to `THROTTLE_WALL_END` 7), then full throttle.
  - ABS only on a (nearly) full brake press with locked wheels: a faint trigger buzz deep in the travel, the pumping as rumble/haptic pulses. Landing bursts; skid and wheelspin rumble; siren tick.
  - The game's own pad shake is played too. GLFW builds never played it before.
- **Pad controls:**
  - Modern layout. On foot: R2 fire, L2 lock-on, R1/L1 weapons, Square jump, Cross sprint, Circle phone/pick-up, Triangle enter/exit, L3 crouch, R3 look behind. In a car: R2 gas, L2 brake, Square radio, Cross handbrake, Circle drive-by, L3 horn (double-click for the siren), R3 sub-missions.
  - Console-style lock-on while L2 is held: the console camera is used only while L2 is held on foot, then the PC camera's angles are rebuilt from its position. Cops are skipped at 0 stars.
  - Look and aim sensitivity, response curve and deadzone settings.
- **Auto-follow + stick turns Tommy** (pad only, PC camera):
  - Tommy turns toward the left stick instead of strafing.
  - The camera eases behind him after about 1 s with the right stick idle. Running back toward the camera never swings it.
  - Holding fire, and for 0.6 s after, gives back PC strafing so hip-fire goes to the crosshair.

User-facing description of all of this: `docs/DualSenseFX.md`.

All settings are saved immediately to `reVC.ini`, in the `[DualSense]` and `[PadTuning]` sections. The controller type is under `[Controller] Type`.

## Gotchas (all of these cost real time)

- **The PC camera turns Tommy every frame.** The end of `Process_FollowPedWithMouse` sets the player's heading to the camera. With the PC camera the player also uses `PlayerControl1stPersonRunAround` (strafing), and `CPed::CalculateNewVelocity` adds the sideways movement. All three are bypassed only when `CPlayerPed::UsePadTurnToRun()` is true.
- **The cameras store their angle differently.** In `Process_FollowPed_Rotation` (console), `Beta` is the look direction. In `Process_FollowPedWithMouse` (PC), `Beta` is the direction from the player to the camera. `CGeneral::GetATanOfXY` returns 0..2π, so wrap it with `LimitRadianAngle`.
- **`TheCamera.Orientation`** is `atan2(fwd.x, fwd.y)`, and a ped facing the camera has heading = −Orientation.
- **Camera zoom comes from the save.** A save can make the console camera sit close; that's why it's forced to distance 3.7 while L2 is held.
- **With gore on, lock-on stays on corpses.** Dead targets are released after 200 ms.
- **Pointing a gun at a cop within 15 m gives 2 stars** (vanilla `ReactToPointGun`). That's why "auto-aim skips cops" exists.
- **Vehicle pedals are 0–255,** inherited from PS2 pressure-sensitive buttons. The input merge must keep the larger value; it used to force 255.
- **`GAMEPAD_MENU` is only defined for XINPUT and handheld builds.** Hence `CONTROLLER_TYPE_SETTING`. Without it, Linux showed Xbox prompts.
- **The debug menu sets `PLAYERCONTROL_CAMERA` while it's open.** That disables pad-dependent features, so "Print status" can't show in-play state. Use "Log auto-follow (terminal)" for live logging.
- **`PCTempJoyState` is cleared in `CPad::Update`.** Read raw pad input before then: see `CPad::UpdateCamFollowInput` and `ApplyPadAimMode`, both called from `UpdatePads`.
- **`CText::Get` returns "KEY missing"** for unknown keys; fallbacks are in `Text.cpp`.

## Tested vs not tested

- **Tested in game:** lightbar, LEDs, weapon triggers and rumble, vehicle triggers and rumble, ABS, analog/two-stage throttle, siren gesture, emergency vehicle colours, lock-on and re-targeting, L2 camera, auto-follow and turn-to-run, Malibu Club lights, SDL3 path, HD haptics, phone calls and ringing on the pad speaker, unplug/replug, sniper L2 release.
- **Platforms tested (USB):** Linux, Windows 10 (GL3 Debug build), macOS on Apple Silicon (gmake Debug build).
- **Not confirmed:**
  - The DualSense controller type icons in prompts, and the full set of prompts.
  - Bluetooth: the effects packet differs over BT (CRC), and SDL should handle that. No haptics or speaker over BT by design.
  - Release builds in game; the Windows D3D9 (XInput) build; an Xcode build (see Phase 8: hardened runtime).

## Open items

- **Proposed, waiting for a decision:**
  - In vehicles, horn on Square (the siren double-click goes with it), D-pad right/left for next/previous radio station, no D-pad steering in cars.
  - L3 would become free in cars.
  - Players with saved bindings may need Options → Controls → Restore defaults.
  - Previous station needs a look at the radio code (the mouse wheel already uses one).
- The "Log auto-follow (terminal)" debug toggle can stay; it isn't saved.
- The full gamepad menu (controller diagram page) is still not enabled on Linux, on purpose.

## Phase 4a: HD haptics (written 10 Dec 2026, not tested on hardware)

New file, so re-run `./premake5 --with-librw gmake2` before `make`.

**Decisions taken:**
- **Output:** one 4-channel, 48 kHz float stream on the controller's audio device, through the SDL the module already loads. No new dependency, and the same code should work on Windows (where the pad is a 4-channel WASAPI device). Channels 1–2 (speaker) are written as silence for now; channels 3–4 are the actuators.
- **Finding the device:** the name contains "DualSense" or "Wireless Controller". Set `REVC_DUALSENSE_AUDIO=<substring>` to override. The device is only opened while a PS5 pad is connected and not on Bluetooth. It's looked for every 5 s and checked every 2 s; if it goes away, everything goes back to HID rumble.
- **Fewer than 4 channels:** the device is *not* opened, because SDL would downmix the haptics into the speaker. The log explains how to switch the PipeWire card profile to 4.0.
- **Rumble:** one or the other, never both. With the audio device open and "Rumble through haptics" on, all rumble values (weapons, vehicles, game shake) are rendered as actuator waveforms (motor emulation: left ≈ 45–70 Hz, right ≈ 140–200 Hz) and HID rumble bits stay off. Without audio, rumble works exactly as in Phase 3.
- **Cues:** firearm shots (per class, panned toward the fire trigger), thrown, detonator, camera, melee hits, vehicle landings. Each replaces the matching rumble burst. Automatic weapons keep 35 % of their continuous buzz under the per-shot cues. The flamethrower and chainsaw stay on motor emulation only. Cues obey the existing "Weapon rumble" / "Vehicle rumble" switches.
- **Latency:** 256-frame device buffer (~5 ms) plus the PipeWire quantum. Events are still detected at the 30 Hz tick, so up to 33 ms more.

**Settings:** `[DualSense] Haptics`, `HapticsVolume` (0–200 %), `HapticRumble`. Debug menu (DualSense page): "HD haptics (USB)", "Haptics volume %", "Rumble through haptics", "Haptics test cue" + "Haptics: play test cue", "Haptics: list audio devices", "Haptics: HID release (test)". The existing "Test weapon (R2)" + "Test: one shot" also plays the weapon's cue.

**Test plan (in this order):**
1. Start with the pad on USB. The log should say `haptics: using "<name>" (4 ch, 48000 Hz)`. If it doesn't, run "Haptics: list audio devices" and check the pad's channel count. 2 ch means the PipeWire profile needs switching.
2. Play test cues "test left", "test right" and "test sweep". Check that left and right aren't swapped and nothing comes out of the speaker. Check where the sweep feels strongest (that tells us how to tune the cue frequencies).
3. **HID release:** fire a weapon with classic rumble first (or toggle "Rumble through haptics" off, fire, then on), then play a test cue. If the actuators stay silent after classic rumble, cycle "Haptics: HID release (test)" through 0 → 3 and replay. Note which mode works, and make it the default (`DefaultSettings().hidRelease`). Modes 2 and 3 may leave the motors running if they were on.
4. In game: guns per class, melee, landings, skids/ABS/wheelspin/burning car (motor emulation), crash shake. Tune `gCues` and the `RUMBLE_*` constants in `DualSenseAudio.cpp`.
5. Unplug and replug USB mid-game: haptics should close, rumble should fall back to HID, then haptics should come back. With Bluetooth there should be no audio attempt.

**Not done yet:** engine rumble following RPM, footsteps, collisions and explosions as their own cues (they currently come through game shake → motor emulation), and moving event detection out of the 30 Hz tick.

### Phase 4a status after the first hardware test (10 Dec 2026)

- **Works:** SDL uses the **ALSA** driver directly and opens `DualSense Wireless Controller:USB Audio` with 4 channels. The PipeWire card profile doesn't matter in that case; the "off" profile keeps PipeWire from holding the device. The cues are felt. Left feeling like both sides is the pad's own coupling (`speaker-test -s 3` feels the same).
- **Fixed:** SDL3's ALSA backend reports 2 channels until the device is opened, so direct backends are now opened to check the real count. Sound servers (PipeWire, PulseAudio) are still trusted, because they would silently downmix. The debug-menu cue labels were also off by one (the menu shows `strings[value − lowerBound]`).

## Phase 4 round 2: more effects + phone calls on the pad speaker (written, not yet built)

**New game hooks** (one line each, all unguarded like the existing ones):
- `CPed::FightHitPed` (PedFight.cpp): `DualSenseGame_PlayerMeleeHit(damage, withWeapon)` when the attacker is the player. Fists, kicks and melee weapons all land here, not through `WEAPONSTATE_MELEE_MADECONTACT` (so hand fighting never buzzed). The old contact counter is now used for the chainsaw only.
- `cDMAudio::PlayFrontEndSound` (DMAudio.cpp): `DualSenseGame_FrontEndSound(id)`. Menu move/select/back/fail/open, weapon/item/money/package pickups, `SOUND_PART_MISSION_COMPLETE`, race countdown.
- `CExplosion::AddExplosion` (Explosion.cpp): `DualSenseGame_Explosion(type, pos)`. Vanilla `CPad::StartShake_Distance` does nothing unless the menu's Vibration option is on, and gives every blast within 70 m the same shake. Ours scales by size (molotov 0.35, grenade/rocket/barrel 0.8, car/boat/heli 1.0), falls off over 25–85 m, pans left/right relative to the camera, and mutes the game's own shake while it plays. Works with classic rumble too.
- `cSampleManager::PreloadStreamedFile` + `CStream` (sampman_oal.cpp, oal/stream.h/.cpp): phone routing, see below.

**New effects (module):**
- **Punches/kicks:** `HC_PUNCH`, plus a trigger kick on the fire trigger even when unarmed. Melee weapons use `HC_MELEE_HIT`. Strength follows the damage dealt. Classic-rumble fallback included.
- **Damage taken:** health+armour drop per frame → `HC_HURT`, strength from the amount, at most one every 120 ms (burning reads as pulses). Classic-rumble fallback included. Setting `DamageBuzz`.
- **Engine buzz** (audio haptics only): a continuous layer with carrier frequency and level following "rpm" (position inside the current gear, so it drops on upshifts; revs freely with wheelspin / in the air). Per-kind table `gEngineFeel`: car light, diesel heavier, sport bike higher-pitched, **Freeway/Angel = strong V-twin "potato" lope**, scooter buzzy, boat rough, heli rotor thump, plane. Electric (`nEngineType 'E'`: RC toys, carts) has none. Settings `EngineBuzz`, `EngineStrength`.
- **Menu buzz** (`MenuBuzz`) and **pickup / checkpoint / countdown buzz** (`PickupBuzz`): audio haptics only.
- Cues can now be multi-hit (`repeat`, `spacing` in `gCues`). Overall haptic drive is up (×1.6 into a soft limiter), because the first test felt subtle.

**Phone calls on the pad speaker (Phase 4b):**
- Phone calls are mission audio `SFX_MISSION_MOB_01A..MOB_99A`, streamed on streams 1–2. At preload, `CStream::SetPadPhone(true)` routes such a stream if `SpeakerAvailable()` (haptics device open + `SpeakerPhone` on).
- While routed: `FillBuffer` hands each decoded block to `DualSenseFX::SpeakerFeed`, which resamples to 48 kHz into a mono ring and plays it on channels 1–2. The OpenAL gain is held at 0, and the game's mission volume goes to the speaker gain instead. Start/Stop/SetPause gate playback, so preloaded audio waits. `SetPosMS` flushes the ring and bumps a generation number, so blocks decoded before a seek are dropped. If the pad goes away mid-call, `CStream::Update` un-routes and OpenAL plays again. Script timing still follows the OpenAL stream, which keeps playing silently.
- The pad's own speaker is switched on through the HID packet: speaker volume (`enableBits1` 0x20) and output path in the audio-control byte (`enableBits1` 0x80, bits 4–5 of byte 7). It's sent when the device opens and on settings changes. **Not confirmed:** the path values (0 headphones, 1 mono headphones, 2 headphones + speaker, 3 speaker) and the volume scale. Debug: "Speaker: test tone", "Speaker: pad volume byte (test)", "Speaker: output path (test)".

**Test plan for round 2:**
1. "Speaker: test tone": a beep from the pad speaker. If silent, try other "output path" values and a higher "pad volume byte".
2. A mission phone call (or replay one): the voice should come from the pad, not the PC speakers, and pausing should pause it.
3. Punch someone unarmed, then with a bat. Get hurt (fall, get shot).
4. Drive a car, a truck, then the Freeway/Angel, a PCJ and a Faggio. Idle vs revving vs upshifts.
5. "Test: explosion (full)", then real explosions near and far, left and right, with the menu Vibration option both on and off.
6. Menus: moving, selecting, backing out. Pick up a weapon, money, health.

### Round 2 feedback (10 Dec 2026)

- **Phone calls on the pad speaker work** and sound great. The HID speaker defaults (path 3, volume byte 100) are fine.
- **Vehicle buzz numbed the hands** after a short drive. Changes:
  - The ×1.6 drive (`CUE_GAIN`) now applies to one-shot cues only. Continuous layers (engine, motor emulation of skids/wheelspin/game shake, ring vibration) are back at 1.0.
  - `gEngineFeel` amplitudes are about 40 % lower.
  - **Adaptation:** `gEngineFresh` decays with τ = 2.5 s to `ENGINE_SETTLED` (45 %) while cruising. Throttle, rev and gear changes refresh it, and getting in starts at full. Net effect: idle car ≈ 40 % of the first version, settled ≈ 18 %.
- **Ringing on the pad:** `mobring` (`SFX_MISSION_MOBR1`) and `pagring` (`SFX_MISSION_PAGER`) are mission audio too, so they're routed like calls (`SetPadPhone(…, ringing)`). With `RingBuzz` on, the actuators vibrate at 170 Hz following the ringtone's loudness (an envelope follower on the routed source), so the buzz is in sync even when the script repeats the ring. No pad means no routing, and the ring plays through OpenAL as before.

### Round 3 (10 Dec 2026)

- **Engine buzz strength 20 % feels right** (felt, doesn't numb the hands). That's now the default.
- **ALSA "underrun occurred" spam while sitting in a car:** the 256-frame device buffer (~5 ms) was too small for direct ALSA once the engine layer kept the stream busy. Now 512 frames (~11 ms); `REVC_DUALSENSE_AUDIO_FRAMES=<64..8192>` overrides, and the "using …" log line shows the value. The mixer costs about 1 % of a core (about 2 % at -O0), so it was buffering, not CPU. Decaying mixer states are snapped to 0 below 1e-6, to stay out of denormal floats.

## Phase 5: cleanup (10 Dec 2026)

- **History rebuilt** on upstream `7ca74c16` as branch `dualsense-clean`. Each commit builds on its own; checked with a full Linux build in the assistant's workspace:
  1. `vendor: move librw to the commit upstream uses (f0cd0640)`
  2. `DualSenseFX: core effects module`
  3. `DualSenseFX: game glue and hooks`
  4. `Pad controls: modern layout, stick tuning, lock-on, auto-follow camera` (behind defines, enabled in 5)
  5. `DualSense controller type: PS5 button icons and prompts; enable features`
  6. `docs: DualSenseFX handoff notes`
  7. `Add DUALSENSE_FX master switch`
- **Fire truck TODO comments** (`World.cpp`, `Automobile.cpp`, committed by accident with the L2 camera fix) moved to branch `firetruck-notes`.
- **Builds checked:** all on (debug + release), `DUALSENSE_FX` off, everything off. The debug menu is still there in release builds (only removed with `MASTER`).
- **Still to test on hardware:** a release build in game, Bluetooth (lightbar/triggers/rumble should work; no haptics, no speaker), unplug/replug mid-game.
- **Running without sudo** (fixed): (1) GLFW 3.4 chose Wayland and the X11 keyboard code crashed; now `main()` asks GLFW for X11 (XWayland). (2) Haptics and speaker had only ever worked *because* of sudo: as root SDL couldn't reach PipeWire (no `XDG_RUNTIME_DIR`) and fell back to ALSA, which sees the pad's 4 channels. As a normal user SDL used PipeWire, which only offers stereo or nothing, so the module fell back to HID rumble. On Linux the pad audio now always asks SDL for the **ALSA** driver (`REVC_DUALSENSE_AUDIO_DRIVER` overrides, `SDL_AUDIO_DRIVER` in the environment wins). Only this stream changes; the game's OpenAL output still goes through PipeWire. Keep the pad's PipeWire profile on "off" so PipeWire never holds the device (otherwise opening it can fail with "busy").

## Phase 6: rebased onto upstream miami (10 Dec 2026)

- **Branch `dualsense-rebased`:** the `dualsense-clean` commits replayed onto upstream `a26fff4a` ("SDL2: drain event queue every frame…", 2 Oct 2026), 15 upstream commits newer than the old base. The librw commit dropped out (upstream already had it).
- **Conflicts:** only two. `premake5.lua` (upstream dropped `sndfile` from the Linux links; our `dl` filter kept) and `oal/stream.h` (upstream's `crossplatform.h` include plus our `<atomic>`). Everything else merged automatically and was reviewed by hand.
- **Builds checked:** debug and release all on, `DUALSENSE_FX` off, everything off. The preprocessed comparison against `a26fff4a` with everything off shows the same short list as in Phase 5 (plus the Wayland fix, which is active on purpose).
- **Use the bundled `./premake5Linux`:** upstream upgraded the bundled premake binaries (5.0.0-beta8), and the new `premake5.lua` needs it. An older `premake5` binary in the repo root may not understand it.
- **Upstream changes that matter later:**
  - `GTA_MOBILE` is now defined for all platforms. In this codebase it only enables some mobile script opcodes; harmless for us.
  - **Windows (Phase 7):** `CPad::AffectFromXinput` now applies its own per-axis stick deadzone (`ControlsManager.m_lStickDeadzone`/`m_rStickDeadzone`, 0.3) and sensitivity. On XInput builds that stacks with `PAD_TUNING`'s radial deadzone and response curve, so it needs checking there. The GLFW path is unaffected.
  - **macOS (Phase 8):** upstream has first-class macOS support. `reVC.ini` lives in the user files folder (`GetMacOSUserFilesFolder()`), which our settings use through the same `ini` object.
  - `LIBRW_SDL2` builds (Android, Switch, optional elsewhere) link SDL2 directly. Our module would then `dlopen` a second SDL (SDL3) into the same process. To check before anyone builds DualSenseFX with `LIBRW_SDL2`: possibly reuse the linked SDL2 instead.

## Phase 7: Windows 10 build (11 Dec 2026)

**Status:** Debug build compiles, links and runs; the test list below passed in game (11 Dec 2026).

- **Backend:** the same as Linux, platform `win-amd64-librw_gl3_glfw-oal` (librw GL3 + GLFW + OpenAL), so the `glfw.cpp` pad hooks carry over unchanged. The stock D3D9 build can come later.
- **The XInput deadzone note from Phase 6 doesn't apply to this build:** `config.h` only defines `XINPUT` when `RW_GL3` is off, so the GL3 build never calls `CPad::AffectFromXinput`. Check it when the D3D9 build is done.
- **No port was needed:** the module already had the Windows paths (`LoadLibraryA`/`GetProcAddress`, `SDL3.dll` then `SDL2.dll`, the "Wireless Controller" device name). The ALSA driver choice, the Wayland fix and `dl` are all Linux-only.
- **Toolchain on this PC:** only **VS2019 Enterprise 16.5** is installed (no VS2022). Also Windows SDK 10.0.18362, Git for Windows 2.43, and the bundled `premake5.exe` (5.0.0-beta8). The solution is generated with `premake5 vs2019 --with-librw --glfwdir64=vendor/glfw-3.4.bin.WIN64`. Upstream's Windows CI uses vs2019 too. VS 16.5 is from 2020: update it to 16.11, or install VS2022 with "Desktop development with C++", if the old compiler causes trouble.
- **Dependencies (local only, listed in `.git/info/exclude`, not committed):**
  - `vendor/glfw-3.4.bin.WIN64`: GLFW 3.4 has both `lib-vc2019` and `lib-vc2022`, and premake picks `lib-vc20xx` from the action. GLFW 3.3.x has no `lib-vc2022`.
  - `vendor/SDL3-3.4.2-win32-x64/SDL3.dll` (the same SDL version as on Linux).
  - `OpenAL32.dll` and `libmpg123-0.dll` come from `vendor/openal-soft/dist/Win64` and `vendor/mpg123/dist/Win64`.
- **Git on Windows:**
  - `core.autocrlf false` and `core.filemode false`, in the repo and in all four submodules.
  - `safe.directory` entries for `F:/reVC` and its four submodules. Git for Windows reports "dubious ownership" on the drive shared with Linux.
  - The checkout keeps LF line endings; MSVC is fine with that.
- **Helper script `Claude outputs\phase7-win.cmd`** (CRLF, not in the repo). Run it from `F:\reVC`:
  - `check`: lists VS instances, MSBuild, the Windows SDK and Git, sets the git settings above, checks the dependencies, the pad's PnP devices, and Steam/DS4Windows/DSX/HidHide/ViGEm.
  - `fetch`: downloads GLFW 3.4 and SDL3 3.4.2 from GitHub releases. It unpacks with `tar -xmf`; plain `-xf` fails with "Can't restore time" on this drive.
  - `gen`: premake for VS2022 if it has the C++ x64 tools, else VS2019. `set REVC_VS=2019` (or `2022`) forces one.
  - `build [Debug|Release]`: msbuild. The full log goes to `build\win-<cfg>.log`.
  - `deploy "<gamedir>" [cfg]`: copies the exe, pdb, SDL3/OpenAL/mpg123 DLLs and the newer files from `gamefiles\`. It stops if `reVC.exe` is running.
  - `run "<gamedir>"`: sets `REVC_DUALSENSE_DEBUG=1`, sends stdout to `<gamedir>\reVC-ds.log`, and prints the `[DualSenseFX]` lines when the game exits.
- **Logs:** `reVC.exe` is a WindowedApp with no console. Either redirect stdout (what `run` does), or start it with `-console` (non-`MASTER` builds only).
- **Build result:** Debug builds with warnings only, mostly upstream and librw ones.
  - `LNK4098 defaultlib 'MSVCRT' conflicts`: the prebuilt GLFW uses the release C runtime, our Debug build uses the debug one. Harmless, because GLFW passes no CRT objects across.
  - `PlayerPed.cpp(838): unreferenced label 'spentAmmoCheck'`: to tidy up.
- **Code changes for Windows** (log hints only; committed later as "Windows: log hints …"):
  - `DualSenseAudio.cpp` (`WarnStereo`): if the pad's speaker gives fewer than 4 channels, set it to Quadraphonic in the Sound control panel (Configure; 48000 Hz under Advanced).
  - `DualSenseFX.cpp`: if sending effects fails, DS4Windows/HidHide or Steam Input is probably holding the pad.
- **Game folder `D:\Program Files (x86)\Rockstar Games\reVC`:**
  - Its game files are **read-only**, so `xcopy` failed with "Access denied" even as administrator. `deploy` now uses `xcopy /R` and clears the flag on `reVC.exe`.
  - Program Files isn't writable for normal users, and an x64 exe gets no UAC VirtualStore redirect, so `reVC.ini` (all DualSense and pad settings) and saves can't be written. The fix is `icacls "<gamedir>" /grant "%USERNAME%":(OI)(CI)M /T` from an admin prompt, or a copy of the game outside Program Files. **Check that settings changes are still there after a restart.**
- **The pad on Windows 10 (USB):** it shows up as "Speakers (DualSense Wireless Controller)" and "Headset Microphone (DualSense Wireless Controller)" (audio), plus HID game controller, MEDIA and USB composite devices. The name check matches it. Steam, DS4Windows, HidHide and ViGEm were not running. Windows may make the pad the default output when it's plugged in; keep the PC speakers as default, or the game's OpenAL sound goes to the pad.

**Test plan (Windows):**
1. **Startup log:** SDL3 is loaded, the pad is found, and `haptics: using "Speakers (DualSense Wireless Controller)" (4 ch, 48000 Hz)` appears. If it shows 2 channels, switch the speaker to Quadraphonic.
2. **Lightbar and player LEDs:** menu cycle, health, wanted stars.
3. **Triggers:** weapon feel, two-stage throttle.
4. **Rumble:** with "Rumble through haptics" off, then on again (HID release).
5. **Haptics:** test cues (left/right/sweep), guns, punches, engine buzz.
6. **Speaker:** "Speaker: test tone", then a phone call and the ringing on the pad.
7. **Unplug and replug** USB mid-game.
8. **Pad input through GLFW on Windows** (DirectInput + `gamecontrollerdb.txt`): sticks, analog triggers, modern layout, lock-on, auto-follow.

## Phase 8: macOS on Apple Silicon (started 11 Dec 2026)

**Status:** builds and runs on the Mac mini M4 (Debug, gmake). Everything on the test list works in game after the controller-database fix below: lightbar/LEDs, triggers, rumble, haptics, phone call on the pad speaker, unplug/replug, sniper L2 release.

**Answers to the open macOS questions:**
- **CoreAudio exposes the pad with 4 channels** without any Audio MIDI Setup change: `haptics: using "DualSense Wireless Controller" (4 ch, 48000 Hz, 512-frame buffer)`, driver `coreaudio`. Haptics on 3–4 and speaker on 1–2, as elsewhere.
- **Apple's controller support didn't get in the way.** The PS button raised a macOS prompt to let the app override it; once accepted, PS opens our debug menu. `SDL_JOYSTICK_MFI=0` wasn't needed. GLFW and SDL share the pad fine (SDL's HIDAPI opens it non-exclusively on macOS).
- **No Input Monitoring permission** was asked for.
- SDL is loaded from the app bundle (`@executable_path/../Frameworks/libSDL3.0.dylib`), so the app runs without Homebrew's SDL3.

- **Build:** upstream's gmake path, platform `macosx-arm64-librw_gl3_glfw-oal`, with GLFW, OpenAL Soft and mpg123 from Homebrew. Use Homebrew's `premake5` (5.0.0); the `premake5` in the repo root is a Linux binary. The build makes `bin/macosx-arm64-librw_gl3_glfw-oal/<Cfg>/reVC.app` and copies `gamefiles/` into its Resources, so `ps5btns.txd` comes along. Settings and saves go to `~/Library/Application Support/reVC/`.
- **SDL3:** Homebrew `sdl3`, loaded with dlopen. The loader now tries `@executable_path/../Frameworks/libSDL3.0.dylib` first, and the helper script copies Homebrew's dylib there and re-signs the app (ad hoc), so the bundle works without Homebrew.
- **CoreAudio channel check (fixed before the first build):** SDL3's CoreAudio backend reads the device's real channel count from its stream configuration, but opens an AudioQueue with the requested 4 channels (Quadraphonic layout) and lets CoreAudio convert. So "open it and check", which is right for ALSA and WASAPI, would always pass on a Mac and could downmix the haptics into the speaker. `ServerMixes()` now trusts the pre-open count for `coreaudio`, like PipeWire/PulseAudio. A 2-channel pad gets a log hint for Audio MIDI Setup (Output Format 4 ch 48 kHz, Configure Speakers → Quadraphonic).
- **SDL's HIDAPI on macOS opens devices non-exclusively**, so GLFW should keep getting pad input. To confirm in game.
- **Apple's GameController framework:** SDL3's MFi driver is on by default. If the lightbar fights us or the pad shows up twice, start with `SDL_JOYSTICK_MFI=0` (an SDL hint read from the environment). The PS button may open Launchpad/Games instead of the debug menu (System Settings → Game Controllers); Ctrl-M still opens it.
- **First run (11 Dec 2026):** builds and runs. Lightbar, debug menu and haptics work. The PS button triggered a macOS "override" request; after accepting it, PS opens our debug menu.
- **Right stick stuck "up" (fixed):** the bundled `gamefiles/gamecontrollerdb.txt` had an old macOS entry for the USB DualSense GUID `030000004c050000e60c000000010000` ("Sony DualSense") with `righty:a3`, which is the L2 axis (−1 at rest). The camera pointed at the sky and bikes did wheelies; cars ignore that axis. Replaced with the current SDL_GameControllerDB line (`righty:a5`). GLFW on macOS orders axes by HID usage: X, Y, Z, Rx, Ry, Rz = LX, LY, RX, L2, R2, RY.
- **Premake:** Homebrew's premake 5.0.0 (stable) dropped `flags {}`, which upstream's `premake5.lua` still uses. `phase8-mac.sh fetch` puts 5.0.0-beta8 into `vendor/premake-5.0.0-beta8-macosx/` (local only, in `.git/info/exclude`).
- **Xcode builds (not tried):** upstream's Xcode Release config enables the hardened runtime, whose library validation would likely refuse to `dlopen` an SDL3 dylib signed by someone else. Embed and sign SDL3 with the app there, or add the `com.apple.security.cs.disable-library-validation` entitlement. The gmake build is ad-hoc signed without the hardened runtime, so it's unaffected.
- **Helper script `Claude outputs/phase8-mac.sh`:** `check`, `deps`, `gen`, `build [debug|release]` (log in `build/mac-<cfg>.log`), `run [cfg] [gamedir]` (starts the built app from the game folder, default `~/Desktop/reVC`; stdout to `build/mac-run.log`, then the `[DualSenseFX]` lines), `install [cfg] [gamedir]` (copies `reVC.app` into the game folder for Finder), `pad` (USB and CoreAudio channel count). `build` also syncs `gamefiles/` into the app and re-signs it, because premake only copies them when the binary is relinked. Nothing needs to be copied into the game folder: the app finds the game beside itself, in the current folder, from `reVC.ini`, or with a folder picker, and reads `gamefiles/` from inside the bundle. Note for zsh: don't paste `# comments` after commands (interactive comments are off by default).

## Wrap-up fixes after Windows + macOS (11 Dec 2026)

- **Sniper / scope L2 release:** the camera now continues from where the scope looked (heading and pitch). `CPad::ApplyPadAimMode` leaves the scope camera alone and only remembers its look direction (`CPad::bScopeExitPending` …), and `Process_FollowPedWithMouse` starts from it on its first frame. Writing into the scope camera did not work: if the switch back happened a frame later, `Process_Sniper` ran once more with `ResetStatics` and reset to level. "Log auto-follow" also prints `[ScopeExit]` lines.
- **Malibu Club:** 105 BPM (an 80s groove, was ~125). The player LEDs take one step per beat (was 60 ms) and change pattern every 2 bars: centre→edges, sweep L→R, edges→centre, sweep R→L, ping-pong, fill/empty, alternate (`gLedPatterns`). The end-of-phrase strobe is ~143 ms on/off. The preview runs 16 s.
- **ABS:** the brake trigger no longer rattles whenever the wheels lock. Only on a (nearly) full press (`ABS_FULL_PRESS` 0.92) with locked wheels, a faint buzz in the last part of the travel (zone 7, strength 1, 8 Hz). The pumping is rumble / haptic pulses (60 ms on/off, growing with speed). Partial-press wheel scrub is 30 % softer.
- **Menus (`PAD_TUNING`):** Circle on the pause menu resumes the game. The map's left stick is analog (speed ∝ deflection², full tilt = 2/3 of the D-pad step; stock moved a full step for any tilt).
- **Startup log** prints the running build's git hash (`[DualSenseFX] reVC build …`), to tell builds apart across machines.
- **Windows / macOS code changes** committed (log hints, bundled SDL3 path, CoreAudio channel check, the macOS `gamecontrollerdb.txt` fix) (pad held by another app; how to give the pad 4 audio channels: Windows Quadraphonic, macOS Audio MIDI Setup 4 ch 48 kHz). On macOS, SDL3 is loaded from `reVC.app/Contents/Frameworks` first, and the `coreaudio` driver gets the same channel check as PipeWire.
- **Moving the folder between machines** (whole-folder copies via a shared drive): `build/` holds the last machine's project files, so run that platform's premake step after each copy. premake now skips macOS `._*` metadata files (`removefiles { "src/**/._*" }`).

## Wrap-up: in-game menu and docs (11 Dec 2026)

- **Options → Controls → DualSense** (`DUALSENSE_MENU` = `DUALSENSE_FX` + `CUSTOM_FRONTEND_OPTIONS`): a read-only connection line (not connected / Bluetooth / USB / USB with haptics), then effects on/off, lightbar off/10–100 %, player LEDs, trigger effects off/25–200 %, rumble off/25–200 % (0 % = off, no separate switch), haptics off/25–200 % (plays `HC_PICKUP_ITEM`), engine buzz off/10–100 %, sounds on controller (was "calls on controller"), police scanner on controller, speaker volume 25–200 % (plays the test tone), restore defaults (`DualSenseFX::RestoreDefaults`, all saved settings), back.
- CFO "dynamic" entries: one draw/press function per item through `DualSenseMenuDraw<I>` / `DualSenseMenuPress<I>` templates. Left/right step, Cross steps up and wraps to off. Off-grid values from the debug menu (engine 35 %) show as they are and snap to the next grid step in the pressed direction. Each change calls `SettingsChanged()` and saves `reVC.ini`. Items grey out when the master switch is off; engine buzz when haptics are off; speaker volume when calls are off.
- Texts come from the `Text.cpp` fallback table (`FDS_*` keys). Avoided `+` in texts in case the font lacks the glyph; `%` is used for values.
- **Not yet seen in game:** the page's layout and the `%` glyph.
- `README.md` got a DualSense section; `docs/DualSenseFX.md` is the user guide (features, per-platform build, settings, ini keys, environment variables, troubleshooting).

## Version 1.0 and after

- **`dualsense-v1.0`** tags `9560cf01`: everything up to the in-game menu and the docs. The branch is now just `dualsense` (formerly `dualsense-rebased`); the user's original history is the tag `backup/dualsense-original`.
- Decided against Phase 9 (a mod for the original game): too much complexity. If anyone wants it, ship reVC prebuilts to unpack over an original install. Bluetooth will be its own topic later (possibly a Pico 2 W bridge).

### Gyro aiming + touchpad map (11 Dec 2026, not yet tested on hardware)

- **Input path:** GLFW still reads the buttons and sticks; motion and the touchpad come from the SDL gamepad the module already has open (HIDAPI), because GLFW doesn't see them. On Linux the touchpad is a separate evdev device anyway. New optional SDL symbols: `SDL_SetGamepadSensorEnabled`, `SDL_GetGamepadSensorData`, `SDL_GetGamepadButton`, `SDL_GetGamepadTouchpadFinger` (SDL2: the `SDL_GameController…` versions, 2.0.14+). `SDL_SENSOR_GYRO` = 2 and the touchpad button = 20 in both.
- **`DualSenseFX::PollInput()`** runs every frame from `CPad::UpdatePads` (hook `DualSenseGame_PollInput`, before the camera and the menu read input). It calls `SDL_UpdateGamepads` itself, independent of the 30 Hz effects tick, and times frames with `steady_clock`.
- **Gyro:** rad/s × frame time × sensitivity. SDL axes: +y turns left (yaw), +x tilts up (pitch); roll is ignored. Bias tracking: when the reading stays within 1.7°/s of the bias for 1 s, the bias follows with τ = 3 s (τ = 0.5 s, and a wider window, until the first calibration). Then a 0.3°/s deadzone with a soft ramp to 0.6°/s. "Moving" = above 14°/s, which pauses auto-follow (`CPad::nLastLookInputTime`). A dt above 100 ms counts as 0 (hitches, pauses).
- **Camera hooks (`Cam.cpp`):** `Process_Sniper`, `Process_Rocket` and `Process_M16_1stPerson` add the gyro to Beta/Alpha before wrapping (`DualSenseGame_GyroLook(true, …)`). `Process_FollowPedWithMouse` adds it to BetaOffset/AlphaOffset in "on foot" mode. Only for the player, never with the menu open or player controls disabled. The console camera used while L2 is held gets no gyro.
- **Touchpad map (`Frontend.cpp`):** a click in game calls `FrontEndOpenMapFromTouchpad()`. It sets a request flag and calls `RequestFrontEndStartUp()`, and `SwitchMenuOnAndOff` opens on `MENUPAGE_MAP` right after `Initialise()`, so the menu background takes the map's shape. On a touchpad-opened map, going back (Circle/Triangle), Start or another click shuts the menu down instead of showing the pause menu. A click also resumes from a map opened through the pause menu. Drag: map centre += pan × screen size. Pinch: size × distance ratio, clamped like the stock zoom, keeping the point under the fingers fixed. The request flag is cleared each `SwitchMenuOnAndOff`, so a blocked request (widescreen cutscene) can't fire later.
- **Settings:** `GyroAim` (default scopes), `GyroSensitivity` (100), `GyroInvertX/Y`, `TouchpadMap` (on). In-game page: 3 new rows (layout now 22 px per line from y = 70). Debug menu: aim mode, sensitivity, both inversions, touchpad map. "Print status" shows the gyro state and bias.
- **Offline test** (fake `libSDL3.so` with scripted gyro/touch, real module): bias removed after calibration (1 s still → 0.000000 rad); a 1 rad/s turn for 0.5 s gives 0.499 rad; a slow 0.1 rad/s tilt survives calibration; 200 % + inverted gives −0.500; drag 0.3 → pan 0.300; pinch 0.2 → 0.4 → zoom 2.000; click edge 1 then 0.
- **Feedback:** gyro in the sniper scope is great (stays on by default, Options → Controls → DualSense → Gyro aiming).
- **Map shaking at full zoom-out (fixed):** the stock clamps compare `m_fMapSize` (MENU_Y units) with `MENU_X(MAP_MIN_SIZE)`. On widescreen the allowed range is negative at minimum size (1080p: 390 − 486), and `Clamp(v, lo, hi)` with lo > hi flips between lo and hi on every call. The touch block clamped every frame, so the map jumped about 95 px back and forth. Now `ClampMapCentre()` uses `max(0, range)` per axis, and the touch, stick and trigger code only clamp after moving the map. The stock mouse/keyboard paths are unchanged.
- **Map zoom on the triggers (`PAD_TUNING`):** R2 in, L2 out, instead of R1/R2. Analog: size × 4^(depth × dt), so a full press doubles or halves it in about 0.5 s, centred on the screen. GLFW builds read `CPad::fTriggerDepth` (the pad state only has 0/255); other builds read `NewState` L2/R2. Mouse wheel and Page Up/Down keep the stock zoom.
- **To check in game:** gyro direction (inversion toggles exist just in case), whether 100 % feels right in scopes, drift over a long session, the map gestures, and that a click on the map during a fade-in is ignored (handled only at full fade).

### Pay'n'Spray flash (11 Dec 2026)

- Hook `DualSenseGame_Respray(FindPlayerVehicle())` in `CGarage::Update`, case `GS_FULLYCLOSED` → `GS_OPENING` (the door starts opening, same moment as the "New engine and paint job" message). It also fires when the paint doesn't change (`bFixedColour` vehicles): "serviced" feedback.
- Colour: `CVehicleModelInfo::ms_vehicleColourTable[m_currentColour1]` (main colour only), through `PaintToLed()`. First version sent the paint values as they are: blue looked white and some reds pink (hardware feedback). The table is sRGB for the screen, but LEDs add light linearly, so the small channels shone far too bright. Now: gamma 2.2 off, hue normalised (brightest channel = 1), 60 % of the weakest channel removed, brightness 0.55 + 0.45 × the paint's brightest sRGB channel. Greys (saturation < 0.15), black and white: white at 0.3 + 0.7 × brightness. Examples: police blue 42,119,161 → 5,106,213; dull red 165,42,42 → 215,4,4; taxi yellow 215,142,16 → 237,95,0 (may read orange: check); black → 80 white.
- Effect: 5 × (320 ms on, 180 ms off) over everything except wasted/busted, then back to normal. Player LEDs: one dot per blink, moving across the 5 LEDs (bit 0 = left), alternating direction.
- Setting `ResprayFlash` (default on), debug menu "Pay'n'Spray flash" and "Preview Pay'n'Spray" (the current car's paint, or a table colour on foot).
- Offline packet capture: navy 20,30,70 → 44,66,153; black → 115,115,115; red unchanged; LED dot sweeps both ways; health colour returns at 2.5 s.

## Publishing (11 Dec 2026)

- **Repo:** the user's fork https://github.com/1094767056/reVC (credits to mrxenginner and the re3 team kept everywhere). Only `dualsense` and the `dualsense-v*` tags are pushed; `backup/dualsense-original`, `firetruck-notes` and `miami` stay local.
- **Commit messages:** the user doesn't want the session link in them. A filter-branch removed the `Claude-Session:` line from all 26 commits (trees identical; Co-Authored-By kept), which re-pointed `dualsense-v1.0`. `dualsense-v1.1` was moved to the first public release commit (packaging on top of the tested features).
- **Upstream workflows** (Android, Switch, MSVC x86/amd64, conan+cmake): first only disabled in the fork's Actions settings, but they still showed up running. They trigger on every push (any branch/tag) and on every published release, and GitHub's fork-wide disable/re-enable (it switched the fork's Actions off on 12 Dec "to reduce wasted compute") can bring them back. Deleted from the `dualsense` branch instead; upstream's `miami` keeps them. A merge from upstream that touches them gives a modify/delete conflict: keep the deletion.
- **`dualsense-release.yml`:**
  - Linux: Ubuntu 22.04, SDL3 3.4.2 built from source as a console build (`SDL_UNIX_CONSOLE_BUILD`, no X11/Wayland/KMSDRM: SDL 3.4 otherwise fails without the X11 extension dev packages, and reVC only uses its gamepad + audio parts; joystick drivers hidapi + linux, audio alsa(dynamic) with libasound2-dev), premake beta8 bootstrapped from source (the repo's `premake5Linux` and the official beta8 binary both need glibc 2.38; bootstrap takes ~30 s, needs uuid-dev, and generates an identical Makefile), `lib/` + RUNPATH (tested locally: `dlopen("libSDL3.so.0")` from the executable finds the bundled copy from any working directory). GLFW, OpenAL and mpg123 come from the user's distribution.
  - Windows: VS2022, GLFW 3.4 and SDL3 3.4.2 downloaded (the versions tested there).
  - macOS: macos-15 (macos-14 was retired on 2 Nov 2026), Homebrew deps, premake beta8. Homebrew's bottles there make the app need macOS 15+ (the job logs each binary's minos). All dylibs get `@rpath` IDs, the rpath is added if missing, and the job fails on any Homebrew path left. Ad-hoc signed.
  - Each archive is meant to be unpacked into the game folder and has `README-DualSense.txt` (`docs/RELEASE-README.txt`).
- **Release flow:** GitHub's macOS arm64 runners were repeatedly unavailable ("job was not acquired by Runner of type hosted"), so the release job needs only Linux + Windows. The macOS job uploads its zip to the existing release by itself (waiting up to 30 min for the release to exist), also when it's re-run later. `.github/release-notes.sh` writes the release text from the release's current assets, with a "macOS will follow" line until the Mac zip is there. Both jobs call it after uploading.
- **Tests on GitHub:** Linux and Windows built green; the Linux download was tested on hardware ("works as a charm", bundled SDL3, no sudo). macOS had not run yet at v1.1.
- **GLFW 3.3 headers vs 3.4 at runtime:** the Linux release is built against GLFW 3.3 (Ubuntu 22.04), but Fedora and Arch ship 3.4, which would bring back the Wayland crash/keyboard problem, because the X11 hint only compiled with 3.4 headers. Now `glfwPlatformSupported` is looked up with `dlsym` and the hint uses the 3.4 constants (0x00050003, 0x00060004). Tested: with 3.3.10 the lookup is absent and skipped; with a GLFW 3.4 build it's found, X11 is supported and the hint is accepted. This also makes source builds against 3.3 headers safe.

### Engine buzz default 50 % (11 Dec 2026)

- After longer play with the release build, 20 % felt too weak in cars, so the default (`DefaultSettings`, and the menu's "turn on again" value) is now 50 %. Existing `reVC.ini` files keep their saved value; "Restore defaults" gives 50 %. The relative feel per vehicle (bikes stronger, the Freeway/Angel lope) is unchanged.

## Bluetooth input (13 Dec 2026)

- **Report:** on the Mac over Bluetooth the lightbar went coral (effects reached the pad), but no button did anything.
- **Cause:** a Bluetooth DualSense starts in the simple HID report (0x01). To send effects, SDL's HIDAPI driver switches it to the full report (0x31), which the OS HID gamepad parsers that GLFW uses on macOS/Windows can't read. USB is unaffected. Linux has its own kernel driver, which already uses the full report.
- **Fix:** `DualSenseFX::GetGamepadState()` gives the open SDL pad as a `GLFWgamepadstate` (15 buttons in GLFW order, sticks −1..1, triggers −1..1), and `CapturePad` uses it for pad 1 when it answers, even with no GLFW joystick at all. Setting `PadInput`: auto (SDL when the pad is on Bluetooth, or when GLFW doesn't see a mapped gamepad), SDL, GLFW. Debug menu "Buttons & sticks from". New optional symbols: `SDL_GetGamepadAxis` / `SDL_GameControllerGetAxis`. SDL2 has no connection-state call, so there auto only switches when GLFW sees no gamepad.
- Raw button copy in `CapturePad` now copies at most `numButtons` bytes (it used to copy the whole array from GLFW's shorter one).
- **Offline test** (fake SDL3 on Bluetooth): all 15 buttons map to the right GLFW slots; axes 1.00/−1.00/0.00/0.50, triggers −1 released / 1 pressed; forced GLFW honoured; USB with a GLFW gamepad stays on GLFW; USB without one switches to SDL.
- **To test:** Mac over Bluetooth (buttons, sticks, triggers, analog pedals, menus), then Windows over Bluetooth.

## HD haptics over Bluetooth (13 Dec 2026, not yet in the game on hardware)

- **Why:** over Bluetooth there's no USB sound card. The PS5 sends haptics as HID output reports instead, which no desktop OS implements. The Pico 2 W bridges (DS5Dongle and others) solve it in hardware; the goal here is software only, for every reVC player.
- **Protocol** (after SAxense by Sdore/egormanga, MPL-2.0): report 0x32, 142 bytes on the wire; sub-packet 0x11 (7 bytes `FE 00 00 00 00 FF counter`) and 0x12 (64 bytes: u8 stereo interleaved at 3000 Hz = 32 frames); one report per 10.667 ms; CRC-32 over 0xA2 + bytes 0..137 at 138 (LE). Sub-packet header byte = id | 0x80 ("sized"), then the length.
- **Probe** `tools/ds5bt-probe/ds5bt-probe.c`: opens the pad through SDL's gamepad API (full Bluetooth mode), then a second handle through `SDL_hid_open_path`, and sends test patterns. On macOS (SDL 3.4.22) the second handle opens while SDL holds the pad, and 750 writes went through with 0 failures. The user felt the sweep and the knocks, strong at full level, and the quiet 25 % buzz too. Left/right feel similar in the hand (the shell couples them, as over USB), but sound different on the desk.
- **In reVC** (`DualSenseAudio`): `TryOpenBluetooth(serial)` (SDL3 only) picks the Bluetooth DualSense whose HID serial matches `SDL_GetGamepadSerial`, opens it and starts a sender thread. Each report: render 512 frames of the normal mixer at 48 kHz, take channels 3–4, low-pass (255-tap Blackman windowed sinc at 1.2 kHz), keep every 16th sample, u8 (128 ± 127). Timing uses absolute deadlines with `SDL_DelayPrecise`, and if it falls far behind it resyncs instead of bursting. 50 failed writes in a row (~0.5 s) mark the output dead: `CheckAlive` closes it, with a 10 s back-off before retrying on Bluetooth. The thread is a heap pointer plus an `atexit` stop, because a joinable `std::thread` destroyed at exit aborts the process.
- `SpeakerAvailable()` is false on Bluetooth, so phone calls stay on the PC. Menu status: "BLUETOOTH WITH HAPTICS".
- **Offline test** (fake SDL3 with HID functions, real module): two Bluetooth pads, the one with the matching serial picked; 112 reports at 10.666 ms each; 0 CRC errors, 0 header errors, 0 counter gaps; the left test cue only on the left channel (peak 121/127, ~159 Hz), the right only on the right; silence exactly 128; failing writes → closed.
- **First game test (Mac):** (superseded: see "the real cause" below) it works, but feels much coarser than USB, "almost like the default vibration", and the car engine is audible. Over USB the controller damps the haptics signal internally; over Bluetooth our full scale reaches the actuators undamped, so they act as loudspeakers. New settings: **"Bluetooth haptics level %"** (default 50, saved as `BluetoothHapticsLevel`, on top of the haptics volume) and **"Bluetooth haptics packet byte"** (debug, not saved: byte 5 of sub-packet 0x11, 0xFF as captured; it may be a volume). Both apply live, to tune against USB by plugging the cable in and out.
- **Verdict after tuning on hardware:** no combination of level and packet byte made game effects feel like USB ("always hard"), yet the test sweep "sweeps sweetly like on USB". So the transport is right. The hardness comes from the effects' sharp edges (2–5 ms attacks, noise, cue gain with soft clipping), which 3 kHz/8-bit turns into coarse steps. Accepted as is; the packet byte had no noticeable effect. Possible later work: a Bluetooth-specific effect style (softer attacks, less noise, lower cue gain, maybe a lower low-pass). Defaults kept: level 50 %, byte 0xFF.
- **Speaker over Bluetooth:** a later step. The audio is compressed (the kernel maintainers: Bluetooth audio is non-standard and not PCM). The DualShock 4 used SBC 32 kHz, dual channel, 16 blocks, 8 subbands, SNR allocation, bitpool 25. The DualSense report layout isn't documented in what I've found; the open Pico 2 W dongle firmwares implement it.

## Bluetooth haptics, the real cause of "hard" (13 Dec 2026)

- **Found in DS5Dongle** (awalol, Pico 2 W firmware; `src/audio.cpp`, MPL-2.0 header, MIT repo): the haptics samples are **signed** 8-bit (`int8_t`, `clamp(x * 127, -128, 127)`). SAxense's PipeWire setup produced unsigned u8, and our first version copied that: silence was 128, which the pad reads as −128. So every zero crossing of every effect was a full-scale jump (0x7F → 0x80), and silence itself was full negative. That's the "hard af at every level" and the audible engine. The test sweep hid it because its large swings make the clipping look like a strong square-ish wave.
- **Their haptics-only report** (`audio_send_haptics_only`), now ours exactly: `32`, `seq << 4`, `91 04 66 <buflen> <buflen> <frame counter>`, `92` (or `D2` with two frames) `40`, then 64 or 128 bytes of samples, zero padding, CRC. In sub-packet 0x11 the flag byte says which value bytes follow (bit 6 takes no byte; bit 0 would add the mic). `buflen` is the pad's audio buffer length, 48 by default (16..128). Bit 6 of the 0x12 header means two frames in one report (the length byte stays 64); DS5Dongle sends two by default, so one report every 21.3 ms.
- **Changes:** signed samples; the layout above; two frames per report (debug: "Bluetooth haptics: 2 frames/report"); "Bluetooth haptics buffer" (debug, 48) replaces the packet-byte experiment; the level default is 100 %, saved under a new key `BluetoothHapticsGain` so the 50 % tuned for the broken format isn't picked up from old ini files. The probe uses the same layout.
- **Test** (`bt_report_test`, real module): header bytes as DS5Dongle for one and two frames, CRC matches a reference, silence 0x00, ±1.0 → 0x7F/0x81, a 2 % sine moves at most 2 steps (was a 255 step at each crossing).
- **Hardware (Mac, 13 Dec):** the fix works ("we are going places"). One difference left: the engine buzz at 50 % on USB feels like 130 % on Bluetooth, so on Bluetooth the engine layer comes out weaker than the rest. Not changed yet.
- **Speaker over Bluetooth is Opus**, per DS5Dongle: report 0x36 (398 bytes, one haptics frame + one speaker frame) or 0x39 (547 bytes, two of each). Speaker sub-packet 0x13 (0x16 for the headset jack), 200 bytes per frame: Opus CELT, 48 kHz stereo, 10 ms (480 frames), CBR 160 kbit/s, complexity 0. The 0x11 block grows to 7 value bytes. So phone calls on the pad over Bluetooth are possible in software, but need libopus (bundled or loaded at runtime).

## Speaker over Bluetooth (13 Dec 2026)

- **Linux over Bluetooth** (ThinkStation, USB dongle, build a3b12b12): works.
- **What it does:** with libopus found and "Calls on controller" on, the Bluetooth sender switches from report 0x32 to DS5Dongle's speaker reports: **0x39** (547 bytes, two haptics + two speaker frames every 21.3 ms, the default) or **0x36** (398 bytes, one of each every 10.7 ms, with "2 frames/report" off). Layout exactly as DS5Dongle's `audio_send_double` / `audio_send_single` (see the comment block in `DualSenseAudio.cpp`): sub-packet 0x11 with flags 0x7E (4 buffer-length bytes + counter) or 0xFE (5 + counter), and for 0x39 the counter is written *after* adding the report's two frames, as DS5Dongle does. Speaker sub-packet 0x13, or 0x16 (headset jack) when the debug "speaker path" is one of the headphone paths. No mic bit.
- **Audio:** each haptics frame renders 512 mixer frames (10.67 ms); channel 1 (the speaker mix, same as on USB) is squeezed to 480 samples (cubic Hermite, two samples late so it needs no look-ahead) and encoded as one 10 ms Opus frame. The pad plays one speaker frame per haptics frame, so the 480 samples last 10.67 ms and the pitch comes out right. DS5Dongle does the same ("512 → 480 fixes the noise").
- **Opus:** stereo (L = R), 48 kHz, 10 ms, CBR 160 kbit/s (= exactly 200 bytes), complexity 0. `OPUS_APPLICATION_RESTRICTED_CELT` (2053, libopus 1.6+, what DS5Dongle uses); older libopus refuses it, so then `RESTRICTED_LOWDELAY` (2051), also CELT only. Both give TOC 0xF4 (CELT fullband 10 ms stereo). The encoder is reset whenever the speaker reports start again.
- **libopus is loaded at runtime** (like SDL): `REVC_OPUS_LIB`, then `libopus.so.0` / `libopus.0.dylib` (app Frameworks first, then Homebrew) / `opus.dll` or `libopus-0.dll`. New bridge `detail::LibOpen/LibSym/LibClose` in DualSenseFX.cpp. Without libopus, or if encoding ever fails, it stays (or goes back to) 0x32 and `SpeakerAvailable()` turns false, so calls play on the PC as before. Turning "Calls on controller" off also goes back to 0x32 on the next report.
- `SpeakerAvailable()` = haptics live && calls on && (USB || `Audio::BluetoothSpeakerReady()`).
- **Bandwidth:** 0x39 every 21.3 ms is about 205 kbit/s, against 53 kbit/s for 0x32. Speaker reports are sent all the time while calls are on (silence between calls), as DS5Dongle and the PS5 do. If that ever causes trouble (hiss, link drops), the alternative is to send them only while something plays.
- **Releases:** the workflow builds libopus 1.6.1 from source for Linux (`lib/libopus.so.0`, found through the RUNPATH) and Windows (`opus.dll`), and bundles Homebrew's `libopus.0.dylib` in the Mac app. Each package gets `LICENSE-opus.txt` (BSD).
- **Offline test** (fake SDL3 HID, real module, real libopus decoder; libopus 1.4, 1.6.1 and master; one and two frames): report sizes and every header byte as DS5Dongle, CRC, seq and counter continuous through the 0x39 → 0x32 switch; TOC 0xF4 in every frame; a 1 kHz tone fed at 32 kHz decodes at exactly 1066.7 Hz at 48 kHz (= 1000 Hz when played at the pad's pace), level 0.48 of 0.48, noise + distortion 31–36 dB below (CELT at complexity 0); silence after the call decodes as silence; switching the setting off sends 0x32 from the next report. Builds with `DUALSENSE_FX` on and off.
- **Side note:** `SpeakerFeed`'s linear resampler steps a `float` position, so one very long feed (tens of thousands of frames in one call) drifts by about 0.1 %. The game feeds small chunks, where it doesn't matter.
- **Hardware (Linux, 13 Dec):** phone calls, ringing and the volume beep come from the pad over Bluetooth, haptics unchanged: "absolute perfection". Released in **v1.2**. Still to try: Mac and Windows over Bluetooth.

## v1.3: game sounds and the police scanner on the speaker (13 Dec 2026)

- **Agreed:** only the game's own sounds, moved; nothing new. The police radio gets its own menu switch ("Police scanner on controller", ini `PoliceScanner`, default on), because some players may find it intrusive. Everything else shares the calls switch, renamed **"Sounds on controller"** (ini key still `SpeakerPhone`, so old ini files keep their choice).
- **What moves:**
  - "Sounds": the pickups (`SOUND_PICKUP_*`: weapon, weapon bought, health, adrenaline, armour, bonus, money, hidden package, pacman pill/package, float package; all front-end 2D sounds, so only ever the player's) and the **player's** reload (`SOUND_WEAPON_RELOAD` when `ped->IsPlayer()`).
  - "Scanner": `CHANNEL_POLICE_RADIO` (the dispatch words, one sample after another) and its crackle (`DoPoliceRadioCrackle`, a looping queued sample).
  - Looked for but not in Vice City: a dry-fire click (`SFX_EMPTY` is never played), camera shutter and detonator sounds (`SOUND_WEAPON_SHOT_FIRED` has no case for those weapons, so they're silent), a scope-zoom sound.
- **How:** `tSound::m_nPadRoute` (PAD_ROUTE_SOUNDS / PAD_ROUTE_SCANNER) is set just before `AddSampleToRequestedQueue`, which takes it for that one sound and clears it (on every path, early returns included). Tagged sounds get no reflections. `ProcessActiveQueues` passes the tag with `SampleManager.SetChannelPadRoute(k, route, panWeight)` right after `InitialiseChannel`; the police radio does the same for its channel.
- **Sample manager (OpenAL):** a routed channel whose setting is on still plays in OpenAL, **at volume 0**, so `GetChannelUsedFlag`, the radio's word-by-word timing and the queue logic are untouched. At `StartChannel` the same PCM (16-bit mono from the in-memory bank, at the channel's frequency, with its loop points for loop count 0) goes to `DualSenseFX::SpeakerSfxPlay(channel, …)`. Every volume OpenAL would have got (`fade × channel volume × SFX volume`) goes to the controller copy instead (`SpeakerSfxGain`), so the SFX slider, fades and the cutscene ducking apply. `StopChannel` and a new `InitialiseChannel` fade the copy out. `Service()` hands channels back to OpenAL (volume restored) if the setting goes off or the speaker goes away mid-sound. Channels with a set number of repeats (> 1) aren't mirrored.
- **Stereo:** the front-end pickups are stereo pairs (left sample hard left, right sample hard right, some with a centre sample). The controller speaker is mono, so a 2D sound counts `1 − |pan − 63| / 127` (≈ 0.5 for a hard-panned half, 1 at the centre).
- **Mixer (`DualSenseAudio`):** up to 12 short-sound voices, keyed by the game's channel (a new sound on a channel replaces its voice; else a free voice; else the oldest), resampled to 48 kHz on the game thread, mixed into the speaker channel on top of the routed call, then "Speaker volume". Stop = 5 ms fade. Same path over USB and Bluetooth.
- **Menu:** Options → Controls → DualSense now has "Sounds on controller" and "Police scanner on controller" (both play the test beep when turned on). "Speaker volume" greys out only when both are off. Bluetooth sends speaker reports while either is on. Debug menu: "Sounds on pad speaker (calls, pickups, reload)", "Police scanner on pad speaker".
- **Offline test** `tools/bt-speaker-test/sfx_mix_test.cpp` (mixer, no device): one-shot pitch, level and length exact (22.05 kHz source), silence after; loop holds until stopped, live gain change, 5 ms fade; the same channel replaces its sound (radio words); a stereo pair at 0.5 + 0.5 = one full sound; 20 sounds on 12 voices; speaker volume applies. The game side builds with `DUALSENSE_FX` on and off; it needs the game to test.
- **Hardware (Linux, 13 Dec):** pickups, reload, the scanner and both switches work as described.
- **Radio stations stay on the PC (decided):** police vehicles also have a car-radio station of police chatter (`STREAMED_SOUND_RADIO_POLICE`, `AUDIO\POLICE.MP3`), and Kaufman cabs get a taxi dispatch station (`STREAMED_SOUND_RADIO_TAXI`, once `bPlayerHasMetDebbieHarry`). Both are radio stations on the music stream (music volume, with quiet gaps), not the scanner channel, so they're left as they are. The scanner channel itself only talks with a wanted level (`ReportCrime` and the "last seen" reports need one).
- **Not ours:** "THIS SHOULDN@T HAPPEN TOO OFTEN" in the console is the original game's debug line in `CPed::WanderPath()` (a pedestrian without a next path node goes idle).

## Windows over Bluetooth (13 Dec 2026)

- **Pairing:** Windows found nothing, not even a mouse: the "Bluetooth Support Service" was disabled (Settings still said Bluetooth on). Adapter: UGREEN BT 6.0 (Barrot chipset), fine on Linux. Dual boot with one adapter: the pad keeps one pairing key, so the last OS to pair wins (sharing the key between Windows and Linux is possible later).
- **R2 didn't fire on foot** (it drove fine): the Windows game folder's controls file had nothing bound to Fire. Bound to JOY 6, it works. Not a code issue; troubleshooting line added.
- **First run after re-pairing:** lightbar stayed blue (no effects); after a restart everything works. Probably Windows still installing the new HID device when the game opened it. Watch for it again.
- **Speaker audio stutters a little over Bluetooth on Windows** (Linux and Mac are clean). Likely uneven `SDL_hid_write` completion on Windows' Bluetooth HID stack, so reports arrive late and the pad's buffer runs dry. Changes:
  - The sender logs a timing report every 10 s when writes were slow (longer than one report period), reports went out over half a period late, it had to resync, or writes failed (with `REVC_DUALSENSE_DEBUG=1`, always): `bluetooth: N reports in 10 s; write avg/max; slow; late (worst); resyncs; failed`. Offline check with a fake HID that takes 40 ms every 25th write: reported exactly, and the catch-up kept 470 reports per 10 s.
  - Windows only: the sender thread asks SDL for `SDL_THREAD_PRIORITY_TIME_CRITICAL`, like SDL's own audio threads.
  - **Hardware (Windows, 13 Dec):** "Bluetooth haptics buffer" 96 almost cured the stutter, 128 near perfect (about 2 tiny ones in 40 sounds). So the cause is uneven delivery, which a bigger pad buffer rides out.
- **v1.3.1:** the buffer setting is now saved (`BluetoothHapticsBuffer`). Default **128 on Windows**, 48 elsewhere (clean there, and less delay). The debug range goes to 255 (it's one byte) to try more on Windows; DS5Dongle stops at 128, so above that is untested on the pad.

## Phase 4 plan (agreed)

The goal is HD haptics through the controller's voice-coil actuators, plus selected sounds through the controller speaker.

- **Audio device over USB:** the DualSense appears as a USB audio card. `aplay -l` here shows *card 2: DualSense Wireless Controller USB Audio*. It is 4 channels at 48 kHz: channels 1–2 are the speaker/headset and 3–4 drive the left/right haptic actuators. This only works over USB; Bluetooth haptics use a different, undocumented path.
- **Haptics ideas:** short waveforms per event (gunshots per weapon class, footsteps or landings, engine rumble following RPM, collisions, explosions). They would be generated or picked in the module and written to channels 3–4.
  - Open question: whether to keep the classic rumble (motor emulation) as a fallback when the audio device is missing, or run both.
- **Speaker ideas:** police radio or scanner chatter when wanted, pedestrians very close to the player, phone calls (Circle answers the phone). This needs hooks in the audio code (OpenAL, `AUDIO_OAL`) to route chosen sounds to a second output.
- **Approach to decide first:**
  1. Open a separate output on the DualSense card: SDL audio (already loaded), ALSA, or a second OpenAL device.
  2. Find it by name.
  3. Keep the latency low.
  4. Fail gracefully (no device means no Phase 4 effects).
  5. Add settings for haptics volume and speaker routing, in the same ini and debug menu pattern.
