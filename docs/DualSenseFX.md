# DualSense support in reVC

This build of reVC makes full use of the PS5 DualSense controller: the lightbar, the
player LEDs, adaptive triggers, rumble, HD haptics, the built-in speaker, gyro aiming
and the touchpad, plus modern pad controls and a few camera and menu improvements.

It runs on **Linux**, **Windows 10/11** and **macOS** (tested on Apple Silicon). With the
DualSense on **USB** you get everything. On **Bluetooth** you get everything too (with
SDL3): lightbar, player LEDs, adaptive triggers, gyro, touchpad, HD haptics, and the
speaker (which also needs libopus, included in the downloads). Bluetooth haptics feel a
bit coarser than over USB.

Nothing here touches your save games. Without a DualSense, or without SDL, the game
runs exactly like stock reVC.

- [What you get](#what-you-get)
- [Requirements](#requirements)
- [Building and installing](#building-and-installing)
- [Settings](#settings)
- [Troubleshooting](#troubleshooting)
- [For developers](#for-developers)

---

## What you get

### Lightbar

| Situation | Colour |
|---|---|
| Menus | A slow Vice City neon cycle: pink, coral, magenta, violet |
| Health | Green, then amber, then red. It pulses below 25 HP. Extra max health (200 HP) still reads as full. |
| Armour | An optional cyan glint that sweeps over the health colour now and then |
| Wanted level 2+ | A red/blue police flash that gets faster with more stars. Six stars: a strobe. |
| Siren on | Red/blue in police cars, red/white in ambulances, red/yellow in fire trucks |
| Taxi | Yellow |
| Wasted / Busted / Mission passed | A red fade / a blue fade / gold flashes |
| Malibu Club | Disco lights at 105 BPM. Low health and police lights still take priority. |
| Pay'n'Spray | As the garage door opens, the lightbar blinks 5 times in the car's new paint colour. Dark paint is brightened but keeps its hue; black and grey show as a dim white. |

### Player LEDs

- **Wanted stars:** the five LEDs fill from the centre outwards.
- **Pay'n'Spray:** a "spray gun" dot passes across the LEDs with each blink, left to
  right, then back.
- **Malibu Club:** with no stars, the LEDs dance to the beat. They take one step per
  beat and change pattern every two bars: centre to edges, sweep left to right, edges to
  centre, sweep right to left, ping-pong, fill and empty, and alternate. Each phrase
  ends with a short strobe.

### Adaptive triggers: weapons

Every weapon class has its own trigger feel. Effects react to real events: a shot is
detected when ammo drops, a melee hit when it lands.

| Class | Feel |
|---|---|
| Pistol, revolver | A crisp click (the revolver's is heavier) |
| Shotgun, auto shotgun | A hard, deep click and a strong kick |
| Sniper, rocket launcher | A heavy click. The rocket launcher has the strongest kick. |
| SMG, rifle, machine gun | A vibrating trigger while firing, with per-shot pulses |
| Minigun | Vibration that follows the barrel spin-up |
| Flamethrower | A soft, steady vibration |
| Chainsaw | A revving vibration |
| Melee | A short snap on each hit, also unarmed (punches and kicks) |
| Thrown, detonator, camera | A light resistance or click |

- **Fire at click:** the game fires at the trigger's click point, not at the first
  millimetre of travel.
- **Empty clip:** the trigger goes limp.

### Adaptive triggers: vehicles

- **Two-stage throttle (R2):** a light zone for gentle driving, then a wall, then full
  throttle past it. Throttle and brake are fully analog.
- **ABS (L2):** only when you brake fully and the wheels lock. You feel a faint buzz in
  the last part of the trigger travel, and the pumping comes through the grips.

### Rumble and HD haptics

On USB the DualSense's voice-coil actuators are driven directly, through its audio
device. This gives much finer feedback than classic rumble motors. Without the audio
device (Bluetooth, or the device can't be opened) everything falls back to classic
rumble automatically.

- **Over Bluetooth** the same effects are sent in the controller's Bluetooth haptics
  format (3 kHz, 8-bit, the format the PS5 uses). Smooth effects feel like USB, sharp ones
  a bit harder. "Bluetooth haptics level %" in the debug menu sets their strength (100 % = as on USB).
  The speaker sound goes along in the same reports, compressed with Opus as the PS5 does.
- **Gunshots:** a per-weapon "kick" waveform, panned toward the hand that fired.
  Automatic weapons keep a light buzz under the individual shots.
- **Fighting:** punches, kicks and melee weapons, with strength that follows the
  damage dealt.
- **Getting hurt:** a hit whose strength follows the damage. Burning comes through as
  pulses.
- **Explosions:** strength depends on the size of the blast (molotov, grenade, car,
  helicopter…) and falls off with distance. The feedback is panned left or right
  relative to the camera.
- **Engine buzz:** a continuous feel of the engine that follows the revs inside the
  current gear, so it drops on upshifts. Each vehicle type feels different: cars,
  heavy diesels, sport bikes, the scooter, boats, helicopters, planes. The **Freeway and
  Angel** have a big V-twin "potato" lope. Electric vehicles (RC toys, golf carts) are
  silent. The buzz fades a little while you cruise, so your hands don't go numb, and
  comes back on throttle and gear changes.
- **Vehicle events:** hard landings, skids, wheelspin, a burning car, the siren tick.
- **The game's own shake** (crashes, nearby gunfire) is played as well. Stock PC builds
  never played it on GLFW.
- **Menus:** light ticks when you move, select and go back.
- **Pickups:** weapons, money, health, packages, checkpoints and the race countdown.

### Controller speaker

- **Phone calls** in missions play from the controller's speaker instead of your PC
  speakers, at the game's volume. Pausing pauses the call. If you unplug the controller
  mid-call, the call carries on through your speakers.
- **Phone and pager ringing** also comes from the controller, and the controller
  vibrates in time with the ring.
- **Pickups** (weapons, health, armour, money, the hidden packages) and **your own
  reload** play from the controller too. These are the game's own sounds, just moved.
- **Police scanner:** the game's police radio (the dispatch calls when you're wanted, and
  in police vehicles) plays from the controller, crackle included. It has its own
  switch, so you can keep the other sounds on the controller and the scanner on your
  speakers.
- All of these follow the game's sound effects volume, and "Speaker volume" sets the
  controller's level. Whatever the controller doesn't play stays on your speakers.

### Gyro aiming

Turn the controller to aim. Turning it by 10° turns the view by 10° at 100 %
sensitivity, so you can steer a sniper scope precisely with small wrist movements and
use the right stick for big turns.

- **Scopes** (the default): sniper rifle, rocket launcher, M4, Ruger, camera, and the
  helicopter gun.
- **On foot:** the normal camera follows the controller too, which also moves the
  hip-fire crosshair. While you're turning the controller, the camera doesn't swing
  back behind Tommy.
- The gyro calibrates itself: whenever the controller is held still or put down for
  about a second, its drift is measured and removed. It does nothing in menus,
  cutscenes and vehicles.

### Touchpad

- **Click the touchpad** in game to open the map, like in the console GTAs. Click it
  again, or press Circle, Triangle or Start, to go straight back to the game.
- On the map, **drag one finger** to move the map under it, and **pinch** with two
  fingers to zoom in or out around them.
- With any pad, **R2 zooms the map in and L2 zooms it out**, faster the deeper you
  press. The mouse wheel and Page Up/Down still work.
- On a map opened from the pause menu, the touchpad works the same way, and clicking it
  resumes the game.

### Pad controls

These work with any controller, not just a DualSense.

- **Modern layout.**
  - On foot: R2 fire, L2 lock-on, R1/L1 next/previous weapon, Square jump, Cross
    sprint, Circle phone/pick-up, Triangle enter/exit, L3 crouch, R3 look behind.
  - In a car: R2 gas, L2 brake, Square radio, Cross handbrake, Circle drive-by, L3 horn
    (double-click it for the siren), R3 sub-missions.
- **Console-style lock-on while L2 is held.** The D-pad switches targets. Cops are
  skipped while you have no wanted level, so you don't get stars by accident.
- **Tommy turns toward the left stick** instead of strafing, and the camera eases back
  behind him after about a second without right-stick input. While you fire, and
  briefly after, you get PC strafing back so hip-fire goes where the crosshair is.
- **Right-stick aiming** for the sniper rifle, rocket launcher, M4, Ruger and camera.
  When you let go of L2, the camera stays where the scope was aiming.
- **Stick tuning:** look and aim sensitivity, response curve, radial deadzone, optional
  L3 sprint and sprint toggle.
- **PS5 button prompts and icons:** Options → Controls → Controller type → DualSense.

### Menus

- Circle goes back in menus. On the pause menu it resumes the game.
- On the map, the left stick scrolls with analog speed (a small tilt moves slowly),
  and the D-pad still steps. R2/L2 zoom in and out, analog.

---

## Requirements

- A copy of GTA Vice City (the game data).
- A DualSense controller, on USB or Bluetooth.
- For the speaker over Bluetooth: libopus. The downloads include it. When building
  yourself, install it (Linux: `libopus0`, usually already there; macOS: `brew install opus`;
  Windows: put `opus.dll` next to `reVC.exe`).
- **SDL3** (or SDL2 2.0.16 or newer) available at runtime. reVC loads it by itself and
  doesn't link against it. GLFW still reads the controller input.

---

## Building and installing

### Ready-made downloads

The [Releases page](https://github.com/1094767056/reVC/releases) has builds for Linux x64,
Windows x64 and macOS (Apple Silicon). Unpack the one for your system into your Vice
City folder. The `README-DualSense.txt` inside lists the few extra steps, such as the
libraries to install on Linux and the first-start prompt on macOS.

The rest of this section is for building it yourself.

Clone with submodules and use the GL3 + GLFW + OpenAL backend (`librw_gl3_glfw-oal`)
on all three platforms. After building, copy the executable **and the contents of
`gamefiles/`** into your Vice City folder. `gamefiles/` includes the DualSense button
icons (`models/ps5btns.txd`) and an updated controller database.

### Linux

Packages (names vary by distribution): GLFW 3.3+, OpenAL Soft, mpg123, SDL3 (or SDL2),
and the usual build tools.

```
./premake5Linux --with-librw gmake2
cd build
make -j$(nproc) config=release_linux-amd64-librw_gl3_glfw-oal
```

The binary is in `bin/linux-amd64-librw_gl3_glfw-oal/Release/reVC`. Run it as your
normal user; sudo isn't needed.

**One-time setup for haptics:** PipeWire only offers the controller as a stereo device,
so reVC talks to it through ALSA directly. In your sound settings (or `pavucontrol` →
Configuration), set the **DualSense card profile to "Off"**, so PipeWire doesn't hold the
device. Game sound still goes through PipeWire as usual.

USB needs no udev rule. For Bluetooth, if effects don't reach the controller, install
`utils/linux/70-dualsense.rules` into `/etc/udev/rules.d/` and reconnect the controller.

### Windows

Visual Studio 2019 or 2022 with the C++ x64 tools, Windows SDK, Git.

1. Put the GLFW 3.4 Windows binaries in `vendor/glfw-3.4.bin.WIN64` (GLFW 3.4 has
   both the `lib-vc2019` and the `lib-vc2022` folders), and `SDL3.dll` from the SDL3
   release for Windows x64 anywhere handy.
2. Generate the solution from the repo root:
   `premake5.exe vs2022 --with-librw --glfwdir64=vendor\glfw-3.4.bin.WIN64` (or `vs2019`).
3. Open `build\reVC.sln` and build **Release | win-amd64-librw_gl3_glfw-oal** (or use
   msbuild).
4. Copy `reVC.exe`, **`SDL3.dll`**, `OpenAL32.dll` (from `vendor/openal-soft/dist/Win64`),
   `libmpg123-0.dll` (from `vendor/mpg123/dist/Win64`) and `gamefiles/` into the game
   folder.

Notes:
- If the game is in Program Files, `reVC.ini` and saves can't be written there. Install
  the game somewhere writable, or run it as administrator.
- If the log reports the controller speaker with only 2 channels, open Sound settings
  → "Speakers (DualSense Wireless Controller)" → Configure, choose **Quadraphonic**, and
  set the format to 48000 Hz.
- Close Steam Input and DS4Windows/HidHide if effects don't reach the controller,
  because they hold it.
- `reVC.exe` has no console window. Start it with `-console`, or redirect its output,
  to see the `[DualSenseFX]` log.

### macOS (Apple Silicon)

Homebrew: `glfw`, `openal-soft`, `mpg123`, `sdl3`. Use premake 5.0.0-beta8, because
Homebrew's 5.0.0 stable rejects reVC's `premake5.lua`.

```
premake5 --with-librw gmake2
cd build
make -j$(sysctl -n hw.ncpu) config=release_macosx-arm64-librw_gl3_glfw-oal
```

- The build makes `bin/macosx-arm64-librw_gl3_glfw-oal/Release/reVC.app`, with
  `gamefiles/` already inside. Put the app in your Vice City folder.
- Copy Homebrew's `libSDL3.0.dylib` into `reVC.app/Contents/Frameworks/` and re-sign:
  `codesign --force --sign - reVC.app`. reVC looks there first, so the game doesn't
  depend on Homebrew at runtime. Without it, reVC falls back to Homebrew's SDL3.
- Settings and saves are in `~/Library/Application Support/reVC/`.
- CoreAudio shows the controller with 4 channels by default, so no audio setup is
  needed.
- The first press of the PS button asks whether the app may use it. Allow it.

---

## Settings

### In the game: Options → Controls → DualSense

| Option | Values | What it does |
|---|---|---|
| Controller | read-only | How the controller is connected: not connected, Bluetooth, USB, or USB with haptics |
| DualSense effects | On / Off | Master switch for everything on this page |
| Lightbar | Off, 10–100 % | Lightbar on or off, and its brightness |
| Player LEDs | On / Off | Wanted stars and the club lights on the five LEDs |
| Trigger effects | Off, 25–200 % | Adaptive triggers for weapons and vehicles, and their strength |
| Rumble | Off, 25–200 % | Strength of all rumble: weapons, vehicles, the game's shake |
| Haptics | Off, 25–200 % | HD haptics over USB and their volume. Plays a sample when you change it. |
| Engine buzz | Off, 10–100 % | The engine feel in vehicles. Default 50 %. Needs haptics on. |
| Sounds on controller | On / Off | Phone calls, ringing, pickups and your reload on the controller speaker |
| Police scanner on controller | On / Off | The game's police radio on the controller speaker |
| Speaker volume | 25–200 % | Volume of the controller speaker. Plays a beep when you change it. |
| Gyro aiming | Off / Scopes / On foot | Where turning the controller aims (see above) |
| Gyro sensitivity | 25–400 % | 100 % = the view turns as far as the controller |
| Touchpad opens map | On / Off | Touchpad click opens the map; drag pans, pinch zooms |
| Restore defaults | | Every DualSense setting back to its default, including the debug-menu-only ones |

The effects master switch doesn't affect the gyro and touchpad options, because those
are input. Left and right change a value. Cross steps it up and wraps round. Changes take effect
straight away and are saved to `reVC.ini`.

### Debug menu: every knob

Open it with **Ctrl+M** on the keyboard or the **PS button** on the controller. On the
controller, the D-pad moves, L1/R1 change page, Cross selects and Circle goes back.

- **DualSense page:** each effect on its own (lightbar effects, armour glint, Malibu
  Club lights, Pay'n'Spray flash, weapon/vehicle triggers, weapon/vehicle rumble, game shake, fire at
  click and the click offset, rumble through haptics, damage/menu/pickup buzz, ring
  buzz) and every strength, plus gyro inversion (left/right, up/down). It also has tests (haptic test cues, explosion, speaker
  tone, weapon simulation, wanted/armour overrides, previews of the mission-passed,
  wasted, busted, club and Pay'n'Spray animations) and diagnostics ("Print status", "Haptics: list
  audio devices").
- **Pad controls page:** look/aim sensitivity, look curve, right-stick deadzone,
  auto-aim and skipping cops, siren double-click, auto-follow (on/off, delay, speed),
  L3 sprint, sprint toggle, analog pedals, two-stage throttle and the light-throttle
  level.

### reVC.ini

Everything is stored in `reVC.ini` next to the game (on macOS:
`~/Library/Application Support/reVC/`).

- **`[DualSense]`:** `Enabled`, `Intensity`, `Lightbar`, `PlayerLEDs`, `ArmourGlint`,
  `ClubLights`, `ResprayFlash`, `Triggers`, `TriggerStrength`, `Rumble`, `RumbleStrength`,
  `VehicleTriggers`, `VehicleRumble`, `GameShake`, `FireAtClick`, `ClickOffset`,
  `Haptics`, `HapticsVolume`, `HapticRumble`, `EngineBuzz`, `EngineStrength`,
  `DamageBuzz`, `MenuBuzz`, `PickupBuzz`, `SpeakerPhone` (Sounds on controller), `PoliceScanner`, `RingBuzz`, `SpeakerVolume`,
  `GyroAim` (0 off, 1 scopes, 2 on foot), `GyroSensitivity`, `GyroInvertX`,
  `GyroInvertY`, `TouchpadMap`, `PadInput` (0 auto: SDL on Bluetooth, 1 SDL, 2 GLFW), `BluetoothHapticsGain`, `BluetoothHapticsBuffer` (the controller's audio buffer over Bluetooth: 48, on Windows 128)
- **`[PadTuning]`:** `LookSensitivity`, `AimSensitivity`, `LookCurve`, `RightDeadzone`,
  `L3Sprint`, `SprintToggle`, `AutoAim`, `AutoAimSkipCops`, `SirenDoubleClick`,
  `CamAutoFollow`, `CamFollowDelay`, `CamFollowSpeed`, `AnalogPedals`,
  `TwoStageThrottle`, `LightThrottle`
- **`[Controller]`:** `Type` (6 = DualSense)

### Environment variables

| Variable | Effect |
|---|---|
| `REVC_DUALSENSE_DEBUG=1` | More detailed `[DualSenseFX]` log |
| `REVC_SDL_LIB=/path/to/libSDL3.so` | Use this SDL library instead of searching for one |
| `REVC_OPUS_LIB=/path/to/libopus.so.0` | Use this libopus (Bluetooth speaker) instead of searching for one |
| `REVC_DUALSENSE_AUDIO=<text>` | Pick the haptics audio device whose name contains this text |
| `REVC_DUALSENSE_AUDIO_DRIVER=<name>` | SDL audio driver for the controller (Linux default: `alsa`) |
| `REVC_DUALSENSE_AUDIO_FRAMES=<64..8192>` | Audio buffer size for haptics (default 512, about 11 ms) |

---

## Troubleshooting

Start the game from a terminal and look at the `[DualSenseFX]` lines. The first one
shows the build's git hash.

| Symptom | What to do |
|---|---|
| No effects at all | Check the log for "SDL3/SDL2 not found". Install SDL3, or point `REVC_SDL_LIB` at it. |
| Effects stop or never start (Windows) | Steam Input, DS4Windows or HidHide is holding the controller. Close them. |
| Plain rumble instead of HD haptics | Haptics need USB. Check that the log says `haptics: using "…" (4 ch, 48000 Hz)`. With 2 channels, see your platform's setup above. |
| Linux: "device busy" | Set the DualSense card profile in PipeWire to "Off". |
| Linux: ALSA underrun messages | Raise `REVC_DUALSENSE_AUDIO_FRAMES`, e.g. to 1024. |
| Calls or other sounds still come from the PC | "Sounds on controller" (or "Police scanner on controller") must be on, and haptics must be active. Over Bluetooth the log should also say `speaker: Opus encoder ready`; if it says `libopus not found`, install libopus or point `REVC_OPUS_LIB` at it. |
| macOS: camera looks at the sky | Copy the updated `gamefiles/gamecontrollerdb.txt` into the game folder. |
| Xbox button prompts | Options → Controls → Controller type → DualSense |
| R2 drives but doesn't fire on foot | A controls file from an older setup has nothing on Fire. Options → Controls → controller setup: put Fire on R2 (JOY 6). |
| Bluetooth: the speaker or haptics stutter | Debug menu → DualSense → raise "Bluetooth haptics buffer" (saved; 48 by default, 128 on Windows, where 48 stutters). The log's `bluetooth:` lines show late or slow reports. |
| Engine buzz too strong or weak | Options → Controls → DualSense → Engine buzz |
| Bluetooth: haptics feel like plain rumble | The log should say `haptics: using Bluetooth haptics (3000 Hz)`. That needs SDL3. Without it, effects fall back to classic rumble. |
| Bluetooth: lightbar works but buttons don't | Effects switch the controller to its full Bluetooth mode, which only SDL can read, so reVC then takes buttons and sticks from SDL. The log should say `controller input: SDL (Bluetooth)`. If it doesn't, set debug menu → DualSense → "Buttons & sticks from" to SDL. |
| Gyro or touchpad does nothing | The log should say `gyro: on`. Both need SDL3 (or SDL2 2.0.14+) and the controller seen as a PS5 pad, the same as the effects. |
| The view creeps slowly with gyro on | Put the controller down for a second so it recalibrates. "Print status" in the debug menu shows the measured drift. |
| Gyro turns the wrong way | Debug menu → DualSense → Gyro invert left/right or up/down |

---

## For developers

- **Code:**
  - `src/extras/DualSenseFX.*`: the core module. It has no game headers, loads SDL at
    runtime, merges all effects into one controller state, and sends it at about
    30 Hz.
  - `src/extras/DualSenseAudio.*`: the haptics synthesiser and the speaker output on
    the controller's 4-channel USB audio device (channels 1–2 speaker, 3–4 actuators), or
    over Bluetooth as HID reports (0x32 haptics only; 0x36/0x39 haptics + Opus speaker).
  - `src/extras/DualSenseGame.*`: the game glue. It collects facts each frame, handles
    `reVC.ini`, and builds the debug menu pages and this page in the game menu.
  - The game hooks are one line each, in `PedFight.cpp`, `Explosion.cpp`, `DMAudio.cpp`,
    `sampman_oal.cpp`, `oal/stream.cpp` and `Pad.cpp` (gyro and touchpad poll). The
    gyro is added to the camera angles in `Cam.cpp`; the map's touch handling is in
    `Frontend.cpp`.
- **Switches in `src/core/config.h`:**
  - `DUALSENSE_FX`: controller effects.
  - `DUALSENSE_MENU`: the in-game page. It needs `DUALSENSE_FX` and
    `CUSTOM_FRONTEND_OPTIONS`.
  - `PAD_TUNING`: stick tuning, lock-on, auto-follow, the analog map and Circle to
    resume.
  - `MODERN_GAMEPAD_LAYOUT`, `RIGHT_STICK_SNIPER_AIM`, `VICE_TARGET_COLOURS` (coral and
    violet lock-on marker), `CONTROLLER_TYPE_SETTING`, `TRIANGLE_AND_CIRCLE_BACK_BUTTON`.
  - With all of them off, the build behaves like stock reVC.
- **Releases:** `.github/workflows/dualsense-release.yml` builds all three platforms on
  GitHub. Pushing a `dualsense-v*` tag publishes a release; "Run workflow" builds any branch
  for testing (the downloads are under the run's Artifacts). The Linux build is made on
  Ubuntu 22.04 with SDL3 bundled in `lib/` (RUNPATH `$ORIGIN/lib`). The macOS app bundles
  GLFW, OpenAL, mpg123 and SDL3, and the build fails if any Homebrew path is left in it.
- **History and design notes:** `docs/DualSenseFX-notes.md` has every phase, decision,
  gotcha and test result.
