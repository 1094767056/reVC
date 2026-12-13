#pragma once

// DualSenseAudio - internal to DualSenseFX (Phase 4: HD haptics over USB audio).
//
// Over USB the DualSense is also a 4-channel 48 kHz sound card:
//   ch 1-2 = speaker / headset, ch 3-4 = left / right haptic actuators.
// This part opens that device through the SDL already loaded by DualSenseFX
// (SDL3 audio streams, or SDL2 audio devices), and fills it from a callback
// with a small synthesiser: one-shot haptic cues plus a "motor emulation"
// layer that turns classic rumble values into actuator waveforms.
//
// No game headers. Everything is a silent no-op if the device is missing.

#include <stdint.h>

namespace DualSenseFX
{

// Provided by DualSenseFX.cpp (its SDL loader)
namespace detail
{
void *SdlSym(const char *name);
int SdlMajor();                       // 3, 2, or 0 = not loaded
void SdlSetHint(const char *k, const char *v);
const char *SdlError();
void *LibOpen(const char *name);              // dlopen / LoadLibrary (also used for libopus)
void *LibSym(void *lib, const char *name);
void LibClose(void *lib);
}

namespace Audio
{

// One haptic burst: a sine sweep from f0 to f1 (exponential), mixed with
// low-passed noise, under an attack / exponential-decay envelope.
struct Shape
{
	float f0, f1;     // Hz
	float amp;        // 0..1 before volume
	float attack;     // s
	float decay;      // s, exponential time constant
	float dur;        // s, hard end (with a short fade)
	float noise;      // 0..1 share of noise
	float pan;        // -1 left actuator .. +1 right actuator (added to the caller's pan)
};

bool TryOpen();                // find + open the device (inits SDL audio on first use); false if none
// Bluetooth: no sound card there. Open a second HID handle to the pad (SDL3's HID API) and
// send the haptics channels as Bluetooth haptics reports (0x32: 3 kHz, 8-bit stereo). With
// libopus (loaded at runtime) the speaker channel goes along as Opus (reports 0x36 / 0x39).
// serial: the pad's serial (SDL_GetGamepadSerial) to pick the right controller, or null.
bool TryOpenBluetooth(const char *serial);
bool IsBluetooth();            // open, and it's the Bluetooth output
bool BluetoothSpeakerReady();  // Bluetooth, and the speaker audio is being sent (needs libopus)
void Close();
bool IsOpen();
bool CheckAlive();             // false if the open device went away (it is closed then)
void Shutdown();               // close + quit the SDL audio subsystem

void ListDevices();            // log every playback device with its channel count
const char *DeviceName();
int DeviceChannels();

void SetVolume(float v);              // master haptics gain, 0..2
void SetBluetoothLevel(float v);      // extra gain for the Bluetooth output, 0..2 (1 = same as USB)
void SetBluetoothSpeaker(bool on, bool headset);  // send the speaker over Bluetooth; headset = to the jack
void SetBluetoothBufferLength(int v); // debug: the pad's audio buffer length sent over Bluetooth (16..128, 48)
void SetBluetoothTwoFrames(bool on);  // debug: two 10.7 ms frames per Bluetooth report (default) or one
void SetRumble(float low, float high); // motor emulation, 0..1 each (0 = off)
void Play(const Shape &s, float strength, float pan, float delay = 0.0f); // delay in s
void StopAll();                       // drop all cues and rumble

// Continuous engine layer (both actuators). amp 0 = off. Changes are smoothed.
struct Engine
{
	float amp;        // 0..1
	float hz;         // carrier frequency
	float lope;       // 0..1 depth of the firing-pulse amplitude modulation
	float lopeHz;     // firing cycles per second
	float lopeSkew;   // 0..1 position of the second pulse in the cycle (0.5 = even, ~0.3 = V-twin)
	float noise;      // 0..1 share of rough noise
};
void SetEngine(const Engine &e);

// Controller speaker (channels 1-2). One routed source at a time, identified by an
// opaque owner pointer. Fed with 16-bit PCM at any rate, resampled to 48 kHz.
// Thread-safe: feeds may come from a streaming thread.
uint32_t SpeakerBegin(const void *owner);   // new source; returns its generation
uint32_t SpeakerFlush(const void *owner);   // drop buffered audio (seek); returns the new generation
void SpeakerFeed(const void *owner, uint32_t gen, const int16_t *left, const int16_t *right, int frames, int rate);
void SpeakerPlay(const void *owner, bool playing);
void SpeakerSetGain(const void *owner, float gain);
void SpeakerSetVibrate(const void *owner, float amount); // 0..1: actuators follow the source's loudness
void SpeakerEnd(const void *owner);
void SpeakerTestTone();                    // 0.5 s beep on the speaker
void SetSpeakerVolume(float v);            // master speaker gain, 0..2

// The game's own short sounds mirrored on the speaker, mixed on top of the routed stream:
// pickups, the player's reload, the police radio. id = the game's sound channel (a new play
// on the same id replaces the old one). pcm: 16-bit mono at 'rate'. With loop, the part
// [loopStart, loopEnd) (frames; loopEnd -1 = to the end) repeats until SfxStop. Game thread.
void SfxPlay(int id, const int16_t *pcm, int frames, int rate, bool loop, int loopStart, int loopEnd, float gain);
void SfxGain(int id, float gain);   // 0..2, follows the game's channel volume
void SfxStop(int id);               // 5 ms fade-out
void SfxStopAll();

} // namespace Audio
} // namespace DualSenseFX
