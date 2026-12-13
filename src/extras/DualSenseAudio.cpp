// DualSenseFX Phase 4: HD haptics through the DualSense's USB audio device.
// See DualSenseAudio.h. No game headers on purpose.

#include "DualSenseAudio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <atomic>
#include <mutex>
#include <thread>
#include <chrono>
#include <wchar.h>

namespace DualSenseFX
{
namespace Audio
{

#define DALOG(...) do { printf("[DualSenseFX] " __VA_ARGS__); printf("\n"); fflush(stdout); } while(0)

// =====================================================================
// SDL audio bindings (resolved through the DualSenseFX loader)
// =====================================================================

static const uint32_t INIT_AUDIO = 0x00000010u;   // SDL_INIT_AUDIO (same in SDL2 and SDL3)
static const int RATE = 48000;
static const int CHANNELS = 4;
static const int FRAME_BYTES = CHANNELS * (int)sizeof(float);
static const int BLOCK_FRAMES = 256;               // internal render block
static const int DEFAULT_DEVICE_FRAMES = 512;      // device buffer, ~10.7 ms. 256 underran on direct ALSA
static int gDeviceFrames = DEFAULT_DEVICE_FRAMES;  // REVC_DUALSENSE_AUDIO_FRAMES=<n> overrides

// SDL3
struct Spec3 { int32_t format; int channels; int freq; };      // SDL_AudioSpec
static const int32_t SDL3_AUDIO_F32 = 0x8120;                 // SDL_AUDIO_F32LE
typedef void (*Callback3)(void *userdata, void *stream, int additional, int total);
typedef bool (*PFN3_InitSubSystem)(uint32_t);
typedef void (*PFN_QuitSubSystem)(uint32_t);
typedef void (*PFN_free)(void *);
typedef uint32_t *(*PFN3_GetAudioPlaybackDevices)(int *);
typedef const char *(*PFN3_GetAudioDeviceName)(uint32_t);
typedef bool (*PFN3_GetAudioDeviceFormat)(uint32_t, Spec3 *, int *);
typedef void *(*PFN3_OpenAudioDeviceStream)(uint32_t, const Spec3 *, Callback3, void *);
typedef bool (*PFN3_ResumeAudioStreamDevice)(void *);
typedef bool (*PFN3_PutAudioStreamData)(void *, const void *, int);
typedef void (*PFN3_DestroyAudioStream)(void *);
typedef uint32_t (*PFN3_GetAudioStreamDevice)(void *);
typedef const char *(*PFN_GetCurrentAudioDriver)(void);       // same in SDL2 and SDL3

// SDL2
struct Spec2
{
	int freq;
	uint16_t format;
	uint8_t channels;
	uint8_t silence;
	uint16_t samples;
	uint16_t padding;
	uint32_t size;
	void (*callback)(void *userdata, uint8_t *stream, int len);
	void *userdata;
};
static const uint16_t SDL2_AUDIO_F32 = 0x8120;                // AUDIO_F32LSB
typedef int (*PFN2_InitSubSystem)(uint32_t);
typedef int (*PFN2_GetNumAudioDevices)(int);
typedef const char *(*PFN2_GetAudioDeviceName)(int, int);
typedef int (*PFN2_GetAudioDeviceSpec)(int, int, Spec2 *);    // 2.0.16+
typedef uint32_t (*PFN2_OpenAudioDevice)(const char *, int, const Spec2 *, Spec2 *, int);
typedef void (*PFN2_PauseAudioDevice)(uint32_t, int);
typedef void (*PFN2_CloseAudioDevice)(uint32_t);
typedef int (*PFN2_GetAudioDeviceStatus)(uint32_t);

static bool gBound = false;
static bool gInitDone = false;
static bool gInitFailed = false;

static PFN_QuitSubSystem QuitSubSystem;
static PFN_free Free;
static PFN3_InitSubSystem Init3;
static PFN3_GetAudioPlaybackDevices GetPlaybackDevices3;
static PFN3_GetAudioDeviceName GetDeviceName3;
static PFN3_GetAudioDeviceFormat GetDeviceFormat3;
static PFN3_OpenAudioDeviceStream OpenDeviceStream3;
static PFN3_ResumeAudioStreamDevice ResumeStreamDevice3;
static PFN3_PutAudioStreamData PutStreamData3;
static PFN3_DestroyAudioStream DestroyStream3;
static PFN3_GetAudioStreamDevice GetStreamDevice3;
static PFN_GetCurrentAudioDriver GetCurrentDriver;
static PFN2_InitSubSystem Init2;
static PFN2_GetNumAudioDevices GetNumDevices2;
static PFN2_GetAudioDeviceName GetDeviceName2;
static PFN2_GetAudioDeviceSpec GetDeviceSpec2;
static PFN2_OpenAudioDevice OpenDevice2;
static PFN2_PauseAudioDevice PauseDevice2;
static PFN2_CloseAudioDevice CloseDevice2;
static PFN2_GetAudioDeviceStatus GetDeviceStatus2;

#define ASYM(var, name) var = (decltype(var))detail::SdlSym(name)

static bool
Bind()
{
	if(gBound) return true;
	int major = detail::SdlMajor();
	if(major == 0) return false;
	ASYM(QuitSubSystem, "SDL_QuitSubSystem");
	ASYM(Free, "SDL_free");
	ASYM(GetCurrentDriver, "SDL_GetCurrentAudioDriver");   // optional, for logs and probing
	if(major == 3) {
		ASYM(GetStreamDevice3, "SDL_GetAudioStreamDevice"); // optional
		ASYM(Init3, "SDL_InitSubSystem");
		ASYM(GetPlaybackDevices3, "SDL_GetAudioPlaybackDevices");
		ASYM(GetDeviceName3, "SDL_GetAudioDeviceName");
		ASYM(GetDeviceFormat3, "SDL_GetAudioDeviceFormat");
		ASYM(OpenDeviceStream3, "SDL_OpenAudioDeviceStream");
		ASYM(ResumeStreamDevice3, "SDL_ResumeAudioStreamDevice");
		ASYM(PutStreamData3, "SDL_PutAudioStreamData");
		ASYM(DestroyStream3, "SDL_DestroyAudioStream");
		gBound = QuitSubSystem && Free && Init3 && GetPlaybackDevices3 && GetDeviceName3 && GetDeviceFormat3 &&
		         OpenDeviceStream3 && ResumeStreamDevice3 && PutStreamData3 && DestroyStream3;
	} else {
		ASYM(Init2, "SDL_InitSubSystem");
		ASYM(GetNumDevices2, "SDL_GetNumAudioDevices");
		ASYM(GetDeviceName2, "SDL_GetAudioDeviceName");
		ASYM(GetDeviceSpec2, "SDL_GetAudioDeviceSpec");   // optional (2.0.16+)
		ASYM(OpenDevice2, "SDL_OpenAudioDevice");
		ASYM(PauseDevice2, "SDL_PauseAudioDevice");
		ASYM(CloseDevice2, "SDL_CloseAudioDevice");
		ASYM(GetDeviceStatus2, "SDL_GetAudioDeviceStatus");
		gBound = QuitSubSystem && Init2 && GetNumDevices2 && GetDeviceName2 && OpenDevice2 && PauseDevice2 &&
		         CloseDevice2 && GetDeviceStatus2;
	}
	if(!gBound) DALOG("haptics: this SDL has no usable audio API");
	return gBound;
}

static bool
InitAudio()
{
	if(gInitDone) return true;
	if(gInitFailed || !Bind()) return false;
	// Small device buffer: haptics are felt, so latency matters more than for sound. Too small
	// underruns (ALSA "underrun occurred" spam) when the game is busy; 512 is a safe default.
	const char *envFrames = getenv("REVC_DUALSENSE_AUDIO_FRAMES");
	if(envFrames && atoi(envFrames) >= 64 && atoi(envFrames) <= 8192) gDeviceFrames = atoi(envFrames);
	char frames[16];
	snprintf(frames, sizeof(frames), "%d", gDeviceFrames);
	detail::SdlSetHint("SDL_AUDIO_DEVICE_SAMPLE_FRAMES", frames);
	detail::SdlSetHint("SDL_AUDIO_DEVICE_STREAM_NAME", "DualSense haptics");
	detail::SdlSetHint("SDL_AUDIO_DEVICE_APP_NAME", "reVC");
#if defined(__linux__)
	// Talk to the pad's sound card directly through ALSA. PipeWire/PulseAudio usually only
	// expose it as stereo (or not at all with the "off" profile), which loses the haptic
	// channels. This driver choice only affects this SDL audio stream, not the game's
	// OpenAL output. Tested and working: 4 channels, haptics + speaker. As root (sudo) SDL
	// ended up on ALSA by accident, which is why it worked there first.
	// SDL_AUDIO_DRIVER in the environment still wins; REVC_DUALSENSE_AUDIO_DRIVER overrides us.
	{
		const char *drv = getenv("REVC_DUALSENSE_AUDIO_DRIVER");
		if(!drv || !*drv) drv = "alsa";
		detail::SdlSetHint("SDL_AUDIO_DRIVER", drv);   // SDL3
		detail::SdlSetHint("SDL_AUDIODRIVER", drv);    // SDL2
	}
#endif
	bool ok = detail::SdlMajor() == 3 ? Init3(INIT_AUDIO) : Init2(INIT_AUDIO) == 0;
	if(!ok) {
		gInitFailed = true;
		DALOG("haptics: SDL audio init failed: %s", detail::SdlError());
		return false;
	}
	gInitDone = true;
	const char *drv = GetCurrentDriver ? GetCurrentDriver() : nullptr;
	DALOG("haptics: SDL audio driver \"%s\"", drv ? drv : "?");
	return true;
}

// With a sound server (PipeWire, PulseAudio) the device's channel count is reported
// before opening, and opening always "succeeds" with 4 channels because the server
// downmixes. CoreAudio behaves the same way: SDL reads the real count from the device's
// stream configuration, but opens an AudioQueue with whatever we ask for and lets
// CoreAudio convert. Direct backends (ALSA, WASAPI) are the other way round: the count
// may just be a default until the device is opened, and opening tells the truth.
static bool
ServerMixes()
{
	const char *drv = GetCurrentDriver ? GetCurrentDriver() : nullptr;
	return drv && (strcmp(drv, "pipewire") == 0 || strcmp(drv, "pulseaudio") == 0 ||
	               strcmp(drv, "coreaudio") == 0);
}

// =====================================================================
// Mixer (runs on SDL's audio thread)
// =====================================================================

static const int MAX_VOICES = 24;
static const int MAX_PENDING = 48;
static const float TWO_PI = 6.28318531f;
static const float FADE_S = 0.004f;          // fade at the hard end of a cue
static const float CUE_GAIN = 1.6f;          // one-shot cues only; continuous layers stay at 1.0 (numb hands)

struct Voice
{
	bool on;
	float t, dur;          // t < 0: still waiting for its delay
	float freq, fmul;      // current Hz, per-sample multiplier (exponential sweep)
	float phase;
	float amp, attack, decay, noise;
	float gl, gr;
	float lp;              // noise low-pass state
};

struct Pending
{
	Shape s;
	float strength, pan, delay;
};

static Voice gVoices[MAX_VOICES];
static uint32_t gRng = 0x12345678u;

// game thread -> audio thread
static std::mutex gPendingLock;
static Pending gPending[MAX_PENDING];
static int gPendingCount = 0;
static std::atomic<float> gVolume(1.0f);
static std::atomic<float> gRumbleLow(0.0f), gRumbleHigh(0.0f);
static std::atomic<bool> gStopAll(false);

// motor emulation state (audio thread only)
static float gRumLowSm = 0.0f, gRumHighSm = 0.0f;
static float gRumLowPh = 0.0f, gRumHighPh = 0.0f;

// Motor emulation tuning. The actuators are voice coils: below ~40 Hz they do
// little, around 80-250 Hz they're strongest. Eccentric motors speed up (and
// get higher-pitched) with power, so pitch follows the level a little.
static const float RUMBLE_LOW_HZ_MIN = 45.0f, RUMBLE_LOW_HZ_MAX = 70.0f;
static const float RUMBLE_HIGH_HZ_MIN = 140.0f, RUMBLE_HIGH_HZ_MAX = 200.0f;
static const float RUMBLE_GAIN = 0.75f;
static const float RUMBLE_CROSS = 0.3f;     // how much of each motor the other side feels
static const float RUMBLE_SMOOTH_S = 0.015f;

// engine layer: target (game thread, under gPendingLock) and smoothed state (audio thread)
static Engine gEngineTarget = { 0, 50, 0, 10, 0.5f, 0 };
static float gEngAmp = 0.0f, gEngHz = 50.0f;
static float gEngPh = 0.0f, gEngLopePh = 0.0f, gEngLp = 0.0f;
static const float ENGINE_AMP_SMOOTH_S = 0.06f;
static const float ENGINE_HZ_SMOOTH_S = 0.08f;

// ---- controller speaker ----
// Mono ring buffer at 48 kHz. Producer (streaming thread or main thread) and the
// audio thread both lock gSpkLock; copies are short.
static const int SPK_RING = RATE * 20;      // 20 s: streams decode well ahead of playback
static std::mutex gSpkLock;
static float *gSpkRing = nullptr;
static int gSpkRead = 0, gSpkCount = 0;
static const void *gSpkOwner = nullptr;
static uint32_t gSpkGen = 1;
static bool gSpkPlaying = false;
static float gSpkGain = 1.0f;               // the source's own volume (game mission-audio volume)
static float gSpkResPos = 0.0f;             // resampler: fractional read position
static float gSpkResLast = 0.0f;            // resampler: last input sample of the previous feed
static bool gSpkWarnedFull = false;
static std::atomic<float> gSpkVolume(1.0f); // master speaker gain (setting)
static std::atomic<int> gSpkTestLeft(0);    // samples of test tone still to play
static float gSpkTestPh = 0.0f;
static float gSpkVibrate = 0.0f;            // 0..1: also buzz the actuators with this source's loudness (ringing)
static float gSpkEnv = 0.0f, gSpkVibPh = 0.0f;   // audio thread: envelope follower + vibration phase
static const float RING_VIB_HZ = 170.0f;    // phone-motor feel
static const float RING_VIB_GAIN = 0.6f;

// Short game sounds (pickups, reload, the police radio) mixed on top of the routed stream.
// Each mirrors one of the game's sound channels (id). Under gSpkLock. Buffers are made and
// freed only on the game thread; the audio thread just reads them under the lock.
struct SfxVoice
{
	int id;
	float *buf;        // mono, 48 kHz
	int len, pos;
	int loopStart, loopEnd;   // in buf; used while 'loop'
	bool loop;
	bool on;
	float gain;
	int fadeLeft;      // > 0: stopping, samples of fade-out left
};
static const int MAX_SFX = 12;
static const int SFX_FADE = RATE / 200;     // 5 ms
static const int SFX_MAX_LEN = RATE * 12;   // longest sound we take (12 s)
static SfxVoice gSfx[MAX_SFX];
static uint32_t gSfxAge[MAX_SFX];
static uint32_t gSfxClock = 0;

static float
Noise()
{
	gRng ^= gRng << 13;
	gRng ^= gRng >> 17;
	gRng ^= gRng << 5;
	return (float)(int32_t)gRng * (1.0f / 2147483648.0f);
}

static void
StartVoice(const Pending &p)
{
	int slot = -1;
	float quietest = 1e9f;
	for(int i = 0; i < MAX_VOICES; i++) {
		if(!gVoices[i].on) { slot = i; break; }
		// steal the voice that's furthest into its decay (waiting voices count as loud)
		float tt = gVoices[i].t > 0.0f ? gVoices[i].t : 0.0f;
		float left = gVoices[i].amp * expf(-tt / (gVoices[i].decay > 0.0f ? gVoices[i].decay : 0.01f));
		if(left < quietest) { quietest = left; slot = i; }
	}
	if(slot < 0) return;
	const Shape &s = p.s;
	Voice &v = gVoices[slot];
	float dur = s.dur > 0.005f ? s.dur : 0.005f;
	float f0 = s.f0 > 1.0f ? s.f0 : 1.0f;
	float f1 = s.f1 > 1.0f ? s.f1 : f0;
	v.on = true;
	v.t = p.delay > 0.0f ? -p.delay : 0.0f;
	v.dur = dur;
	v.freq = f0;
	v.fmul = expf(logf(f1 / f0) / (dur * (float)RATE));
	v.phase = 0.0f;
	v.amp = s.amp * p.strength;
	v.attack = s.attack;
	v.decay = s.decay > 0.0f ? s.decay : dur;
	v.noise = s.noise < 0.0f ? 0.0f : (s.noise > 1.0f ? 1.0f : s.noise);
	float pan = s.pan + p.pan;
	pan = pan < -1.0f ? -1.0f : (pan > 1.0f ? 1.0f : pan);
	// keep the near side at full strength, fade the far side
	v.gl = pan > 0.0f ? 1.0f - pan : 1.0f;
	v.gr = pan < 0.0f ? 1.0f + pan : 1.0f;
	v.lp = 0.0f;
}

static Engine gEngineNow = { 0, 50, 0, 10, 0.5f, 0 };   // audio thread copy

static void
TakePending()
{
	if(gStopAll.exchange(false)) {
		for(int i = 0; i < MAX_VOICES; i++) gVoices[i].on = false;
		gRumLowSm = gRumHighSm = 0.0f;
		gEngAmp = 0.0f;
	}
	// never block the audio thread; anything missed waits for the next block
	std::unique_lock<std::mutex> lock(gPendingLock, std::try_to_lock);
	if(!lock.owns_lock()) return;
	for(int i = 0; i < gPendingCount; i++) StartVoice(gPending[i]);
	gPendingCount = 0;
	gEngineNow = gEngineTarget;
}

// Smooth limiter: linear-ish up to ~0.5, reaches exactly 1 at |x| = 1.5.
static float
SoftClip(float x)
{
	if(x >= 1.5f) return 1.0f;
	if(x <= -1.5f) return -1.0f;
	return x - x * x * x * (1.0f / 6.75f);
}

// Short pulse shape for the engine's firing events (x = phase since the pulse, 0..1)
static float
FiringPulse(float x)
{
	if(x < 0.0f) x += 1.0f;
	return expf(-x * 9.0f);
}

// Pull up to 'frames' speaker samples (48 kHz mono) into out[0..frames); the rest is silence.
static void
RenderSpeaker(float *spk, float *vib, int frames)
{
	for(int i = 0; i < frames; i++) spk[i] = vib[i] = 0.0f;
	float master = gSpkVolume.load(std::memory_order_relaxed);
	{
		std::lock_guard<std::mutex> lock(gSpkLock);
		if(gSpkRing && gSpkPlaying && gSpkCount > 0) {
			int n = frames < gSpkCount ? frames : gSpkCount;
			float g = gSpkGain * master;
			float gv = gSpkGain * gSpkVibrate;   // vibration follows the source, not the speaker volume
			for(int i = 0; i < n; i++) {
				float x = gSpkRing[gSpkRead];
				spk[i] = x * g;
				vib[i] = x * gv;
				if(++gSpkRead >= SPK_RING) gSpkRead = 0;
			}
			gSpkCount -= n;
		}
		// game sounds on top (the ringing vibration follows the call only)
		for(int v = 0; v < MAX_SFX; v++) {
			SfxVoice &s = gSfx[v];
			if(!s.on) continue;
			float g = s.gain * master;
			for(int i = 0; i < frames; i++) {
				if(s.pos >= (s.loop ? s.loopEnd : s.len)) {
					if(!s.loop) { s.on = false; break; }
					s.pos = s.loopStart;
				}
				float x = s.buf[s.pos++] * g;
				if(s.fadeLeft > 0) {
					x *= (float)s.fadeLeft / (float)SFX_FADE;
					if(--s.fadeLeft == 0) { s.on = false; spk[i] += x; break; }
				}
				spk[i] += x;
			}
		}
	}
	int test = gSpkTestLeft.load(std::memory_order_relaxed);
	if(test > 0) {
		int n = frames < test ? frames : test;
		for(int i = 0; i < n; i++) {
			gSpkTestPh += TWO_PI * 660.0f / (float)RATE;
			if(gSpkTestPh > TWO_PI) gSpkTestPh -= TWO_PI;
			float env = (float)(test - i) < 480.0f ? (float)(test - i) / 480.0f : 1.0f; // 10 ms fade-out
			spk[i] += sinf(gSpkTestPh) * 0.35f * env * master;
		}
		gSpkTestLeft.fetch_sub(n);
	}
}

// Render interleaved 4-channel float frames.
static void
Render(float *out, int frames)
{
	TakePending();
	const float dt = 1.0f / (float)RATE;
	const float vol = gVolume.load(std::memory_order_relaxed);
	const float rumLowTarget = gRumbleLow.load(std::memory_order_relaxed);
	const float rumHighTarget = gRumbleHigh.load(std::memory_order_relaxed);
	const float smooth = 1.0f - expf(-dt / RUMBLE_SMOOTH_S);
	const float engAmpK = 1.0f - expf(-dt / ENGINE_AMP_SMOOTH_S);
	const float engHzK = 1.0f - expf(-dt / ENGINE_HZ_SMOOTH_S);
	const float lpk = 1.0f - expf(-TWO_PI * 220.0f * dt);   // noise low-pass ~220 Hz
	const Engine eng = gEngineNow;

	float spk[BLOCK_FRAMES], vib[BLOCK_FRAMES];
	int spkBase = 0, spkEnd = 0;   // spk[]/vib[] hold samples for frames [spkBase, spkEnd)
	const float envAtk = 1.0f - expf(-dt / 0.005f), envRel = 1.0f - expf(-dt / 0.06f);

	// keep decaying states out of the (very slow) denormal float range
	if(fabsf(gRumLowSm) < 1e-6f) gRumLowSm = 0.0f;
	if(fabsf(gRumHighSm) < 1e-6f) gRumHighSm = 0.0f;
	if(fabsf(gEngAmp) < 1e-6f) gEngAmp = 0.0f;
	if(fabsf(gEngLp) < 1e-6f) gEngLp = 0.0f;
	if(gSpkEnv < 1e-6f) gSpkEnv = 0.0f;

	for(int n = 0; n < frames; n++) {
		if(n == spkEnd) {
			int chunk = frames - n < BLOCK_FRAMES ? frames - n : BLOCK_FRAMES;
			RenderSpeaker(spk, vib, chunk);
			spkBase = n;
			spkEnd = n + chunk;
		}
		float l = 0.0f, r = 0.0f;     // continuous layers (gain 1.0)
		float cl = 0.0f, cr = 0.0f;   // one-shot cues (CUE_GAIN)

		// --- ringing: buzz with the loudness of the routed source ---
		{
			float a = fabsf(vib[n - spkBase]);
			gSpkEnv += (a - gSpkEnv) * (a > gSpkEnv ? envAtk : envRel);
			if(gSpkEnv > 0.001f) {
				gSpkVibPh += TWO_PI * RING_VIB_HZ * dt;
				if(gSpkVibPh > TWO_PI) gSpkVibPh -= TWO_PI;
				float k = gSpkEnv * 5.0f;
				if(k > 1.0f) k = 1.0f;
				float x = sinf(gSpkVibPh) * k * RING_VIB_GAIN;
				l += x;
				r += x;
			}
		}

		// --- motor emulation ---
		gRumLowSm += (rumLowTarget - gRumLowSm) * smooth;
		gRumHighSm += (rumHighTarget - gRumHighSm) * smooth;
		if(gRumLowSm > 0.0005f || gRumHighSm > 0.0005f) {
			float fl = RUMBLE_LOW_HZ_MIN + (RUMBLE_LOW_HZ_MAX - RUMBLE_LOW_HZ_MIN) * gRumLowSm;
			float fh = RUMBLE_HIGH_HZ_MIN + (RUMBLE_HIGH_HZ_MAX - RUMBLE_HIGH_HZ_MIN) * gRumHighSm;
			gRumLowPh += TWO_PI * fl * dt;
			gRumHighPh += TWO_PI * fh * dt;
			if(gRumLowPh > TWO_PI) gRumLowPh -= TWO_PI;
			if(gRumHighPh > TWO_PI) gRumHighPh -= TWO_PI;
			float lo = sinf(gRumLowPh) * gRumLowSm * RUMBLE_GAIN;
			float hi = sinf(gRumHighPh) * gRumHighSm * RUMBLE_GAIN;
			// left grip = big motor, right grip = small motor, like the real pad
			l += lo + hi * RUMBLE_CROSS;
			r += hi + lo * RUMBLE_CROSS;
		}

		// --- engine ---
		gEngAmp += (eng.amp - gEngAmp) * engAmpK;
		gEngHz += (eng.hz - gEngHz) * engHzK;
		if(gEngAmp > 0.0005f) {
			gEngPh += TWO_PI * gEngHz * dt;
			if(gEngPh > TWO_PI) gEngPh -= TWO_PI;
			float mod = 1.0f;
			if(eng.lope > 0.0f) {
				gEngLopePh += eng.lopeHz * dt;
				if(gEngLopePh >= 1.0f) gEngLopePh -= 1.0f;
				float env = FiringPulse(gEngLopePh) + FiringPulse(gEngLopePh - eng.lopeSkew);
				if(env > 1.0f) env = 1.0f;
				mod = (1.0f - eng.lope) + eng.lope * env;
			}
			gEngLp += (Noise() - gEngLp) * lpk;
			float x = sinf(gEngPh) * (1.0f - eng.noise) + gEngLp * 3.0f * eng.noise;
			x *= gEngAmp * mod;
			l += x;
			r += x;
		}

		// --- cues ---
		for(int i = 0; i < MAX_VOICES; i++) {
			Voice &v = gVoices[i];
			if(!v.on) continue;
			if(v.t < 0.0f) {          // delayed start
				v.t += dt;
				if(v.t > 0.0f) v.t = 0.0f;
				continue;
			}
			float env = v.attack > 0.0f && v.t < v.attack ? v.t / v.attack : expf(-(v.t - v.attack) / v.decay);
			float rest = v.dur - v.t;
			if(rest < FADE_S) env *= rest > 0.0f ? rest / FADE_S : 0.0f;
			v.lp += (Noise() - v.lp) * lpk;
			float x = sinf(v.phase) * (1.0f - v.noise) + v.lp * 3.0f * v.noise;
			x *= v.amp * env;
			cl += x * v.gl;
			cr += x * v.gr;
			v.phase += TWO_PI * v.freq * dt;
			if(v.phase > TWO_PI) v.phase -= TWO_PI;
			v.freq *= v.fmul;
			v.t += dt;
			if(v.t >= v.dur) v.on = false;
		}

		float sp = SoftClip(spk[n - spkBase]);
		out[0] = sp;                    // speaker L
		out[1] = sp;                    // speaker R (the pad's mono speaker uses one of them)
		out[2] = SoftClip((l + cl * CUE_GAIN) * vol);   // left actuator
		out[3] = SoftClip((r + cr * CUE_GAIN) * vol);   // right actuator
		out += CHANNELS;
	}
}

static void
Callback3Fn(void *, void *stream, int additional, int)
{
	float buf[BLOCK_FRAMES * CHANNELS];
	int frames = (additional + FRAME_BYTES - 1) / FRAME_BYTES;
	while(frames > 0) {
		int n = frames < BLOCK_FRAMES ? frames : BLOCK_FRAMES;
		Render(buf, n);
		PutStreamData3(stream, buf, n * FRAME_BYTES);
		frames -= n;
	}
}

static void
Callback2Fn(void *, uint8_t *stream, int len)
{
	Render((float *)stream, len / FRAME_BYTES);
}

// =====================================================================
// Device management
// =====================================================================

static void *gStream3 = nullptr;       // SDL3: SDL_AudioStream bound to the device
static uint32_t gDevice3 = 0;          // SDL3: physical device id
static uint32_t gDevice2 = 0;          // SDL2: opened device id
static char gDeviceName[160] = "";
static int gDeviceChannels = 0;
static bool gWarnedStereo = false;
static bool gWarnedMissing = false;

static bool
ContainsNoCase(const char *hay, const char *needle)
{
	if(!hay || !needle || !*needle) return false;
	size_t n = strlen(needle);
	for(; *hay; hay++) {
		size_t i = 0;
		while(i < n && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
		if(i == n) return true;
	}
	return false;
}

// Which device names count as the controller. REVC_DUALSENSE_AUDIO=<substring> overrides.
static bool
LooksLikeDualSense(const char *name)
{
	const char *env = getenv("REVC_DUALSENSE_AUDIO");
	if(env && *env) return ContainsNoCase(name, env);
	// Linux / macOS: "DualSense Wireless Controller ...", Windows: "Speakers (Wireless Controller)"
	return ContainsNoCase(name, "DualSense") || ContainsNoCase(name, "Wireless Controller");
}

static void
WarnStereo(const char *name, int channels)
{
	if(gWarnedStereo) return;
	gWarnedStereo = true;
	const char *drv = GetCurrentDriver ? GetCurrentDriver() : nullptr;
	DALOG("haptics: \"%s\" gives %d channel(s) through SDL's \"%s\" driver; haptics need 4 (channels 3-4).",
	      name, channels, drv ? drv : "?");
#if defined(__linux__)
	if(ServerMixes())
		DALOG("haptics: give the controller a 4-channel card profile (pavucontrol -> Configuration: "
		      "\"Pro Audio\" or an analog surround 4.0 profile).");
	else
		DALOG("haptics: SDL opens the device directly. Try SDL_AUDIO_DRIVER=pipewire (or pulseaudio) so the "
		      "card profile applies, or close whatever else holds the device.");
#elif defined(_WIN32)
	DALOG("haptics: set the controller's speaker to 4 channels: Control Panel -> Sound -> Playback -> "
	      "\"Speakers (... Wireless Controller)\" -> Configure -> Quadraphonic (and Advanced -> 48000 Hz).");
#elif defined(__APPLE__)
	DALOG("haptics: open Audio MIDI Setup, select \"DualSense Wireless Controller\", set Output Format to "
	      "4 ch 48.0 kHz, then Configure Speakers -> Quadraphonic. Replug the pad if it still shows 2 channels.");
#endif
}

struct Candidate
{
	uint32_t id;       // SDL3 device id, or SDL2 device index
	int reported;      // channel count SDL reports before opening (-1 = unknown)
	char name[160];
};
static const int MAX_CANDIDATES = 8;

// Every device whose name looks like the controller, most channels first.
static int
FindCandidates(Candidate *out)
{
	int n = 0;
	if(detail::SdlMajor() == 3) {
		int count = 0;
		uint32_t *ids = GetPlaybackDevices3(&count);
		if(!ids) return 0;
		for(int i = 0; i < count && n < MAX_CANDIDATES; i++) {
			const char *name = GetDeviceName3(ids[i]);
			if(!LooksLikeDualSense(name)) continue;
			Spec3 spec = { 0, 0, 0 };
			int frames = 0;
			out[n].id = ids[i];
			out[n].reported = GetDeviceFormat3(ids[i], &spec, &frames) ? spec.channels : -1;
			snprintf(out[n].name, sizeof(out[n].name), "%s", name);
			n++;
		}
		Free(ids);
	} else {
		int count = GetNumDevices2(0);
		for(int i = 0; i < count && n < MAX_CANDIDATES; i++) {
			const char *name = GetDeviceName2(i, 0);
			if(!LooksLikeDualSense(name)) continue;
			Spec2 spec;
			memset(&spec, 0, sizeof(spec));
			out[n].id = (uint32_t)i;
			out[n].reported = GetDeviceSpec2 && GetDeviceSpec2(i, 0, &spec) == 0 && spec.channels > 0 ? spec.channels : -1;
			snprintf(out[n].name, sizeof(out[n].name), "%s", name);
			n++;
		}
	}
	// insertion sort, most channels first
	for(int i = 1; i < n; i++)
		for(int j = i; j > 0 && out[j].reported > out[j - 1].reported; j--) {
			Candidate tmp = out[j];
			out[j] = out[j - 1];
			out[j - 1] = tmp;
		}
	return n;
}

// Open one candidate paused, check the real channel count, keep it only with >= 4.
// Returns the channel count seen (0 = could not open).
static int
TryCandidate3(const Candidate &c, bool serverMixes)
{
	Spec3 want = { SDL3_AUDIO_F32, CHANNELS, RATE };
	void *stream = OpenDeviceStream3(c.id, &want, Callback3Fn, nullptr);   // opens paused
	if(!stream) {
		DALOG("haptics: could not open \"%s\": %s", c.name, detail::SdlError());
		return 0;
	}
	int ch = c.reported;
	if(!serverMixes) {
		// the physical device is open now, so its format is the real one
		uint32_t logical = GetStreamDevice3 ? GetStreamDevice3(stream) : 0;
		Spec3 got = { 0, 0, 0 };
		int frames = 0;
		if(logical && GetDeviceFormat3(logical, &got, &frames)) ch = got.channels;
	}
	if(ch < CHANNELS) {
		DestroyStream3(stream);
		return ch > 0 ? ch : 1;
	}
	gStream3 = stream;
	gDevice3 = c.id;
	gDeviceChannels = ch;
	snprintf(gDeviceName, sizeof(gDeviceName), "%s", c.name);
	ResumeStreamDevice3(stream);
	return ch;
}

static int
TryCandidate2(const Candidate &c, bool serverMixes)
{
	Spec2 want;
	memset(&want, 0, sizeof(want));
	want.freq = RATE;
	want.format = SDL2_AUDIO_F32;
	want.channels = CHANNELS;
	want.samples = (uint16_t)gDeviceFrames;
	want.callback = Callback2Fn;
	Spec2 got;
	memset(&got, 0, sizeof(got));
	// direct backends: let SDL report the channels it really got (0x04 = SDL_AUDIO_ALLOW_CHANNELS_CHANGE)
	uint32_t dev = OpenDevice2(c.name, 0, &want, &got, serverMixes ? 0 : 0x04);
	if(!dev) {
		DALOG("haptics: could not open \"%s\": %s", c.name, detail::SdlError());
		return 0;
	}
	int ch = serverMixes ? c.reported : got.channels;
	if(ch < 0) ch = CHANNELS;   // server backend that doesn't report: trust it
	if(ch < CHANNELS || (!serverMixes && got.channels != CHANNELS)) {
		CloseDevice2(dev);
		return ch > 0 ? ch : 1;
	}
	gDevice2 = dev;
	gDeviceChannels = ch;
	snprintf(gDeviceName, sizeof(gDeviceName), "%s", c.name);
	PauseDevice2(dev, 0);
	return ch;
}

static bool
OpenBest()
{
	Candidate cands[MAX_CANDIDATES];
	int n = FindCandidates(cands);
	if(n == 0) return false;
	bool serverMixes = ServerMixes();
	int seenCh = 0;
	const char *seenName = cands[0].name;
	for(int i = 0; i < n; i++) {
		const Candidate &c = cands[i];
		// a sound server's count is reliable; opening a 2-channel sink would only downmix
		if(serverMixes && c.reported >= 0 && c.reported < CHANNELS) {
			if(c.reported > seenCh) { seenCh = c.reported; seenName = c.name; }
			continue;
		}
		int ch = detail::SdlMajor() == 3 ? TryCandidate3(c, serverMixes) : TryCandidate2(c, serverMixes);
		if(ch >= CHANNELS) return true;
		if(ch > seenCh) { seenCh = ch; seenName = c.name; }
	}
	if(seenCh > 0) WarnStereo(seenName, seenCh);
	return false;
}

// =====================================================================
// Bluetooth output: haptics reports 0x32 through a second HID handle
// =====================================================================
//
// Format, as in DS5Dongle by awalol (MPL-2.0/MIT, src/audio.cpp "haptics only"), which first
// came from SAxense by Sdore:
//   report 0x32, 142 bytes on the wire: id, seq << 4, sub-packets, zero padding, CRC-32
//   sub-packet header: id (6 bits) | "two frames" (bit 6) | "sized" (bit 7), then a length byte
//   0x11, 4 bytes: flags 0x66, audio buffer length (48), the same again, frame counter
//     (the flags tell which value bytes follow; bit 6 takes no byte)
//   0x12: haptics, SIGNED 8-bit, stereo interleaved, 3000 Hz; 64 bytes (32 frames) per frame,
//     one or two frames per report (bit 6 set = two, the length byte stays 64)
//   CRC-32 (reflected, 0xEDB88320) over 0xA2 then bytes 0..137, little endian at 138
// The first version sent unsigned samples centred on 128 (from SAxense's PipeWire setup): the
// pad read them as signed, so every zero crossing jumped full scale ("hard", audible).
//
// With the speaker (DS5Dongle's audio_send_single / audio_send_double), the report carries one
// Opus frame per haptics frame:
//   0x36, 398 bytes, one frame of each:
//     0x11, 7 bytes: flags 0xFE, buffer length x5, frame counter (before counting this report)
//     0x12 at byte 11: haptics, 64 bytes
//     0x13 (speaker) or 0x16 (headset jack) at byte 77, length 200: one Opus frame
//   0x39, 547 bytes, two frames of each:
//     0x11, 6 bytes: flags 0x7E, buffer length x4, frame counter (AFTER adding this report's 2)
//     0x12 | two frames at byte 10: haptics, 2 x 64 bytes
//     0x13/0x16 | two frames at byte 140, length byte 200: 2 x 200 bytes Opus
//   CRC as above, over 0xA2 + all bytes but the last 4, stored in the last 4.
// Opus: CELT only, 48 kHz stereo, 10 ms (480 frames), CBR 160 kbit/s (= exactly 200 bytes),
// complexity 0. A haptics frame is 512 frames at 48 kHz (10.67 ms), and the pad plays one Opus
// frame per haptics frame, so DS5Dongle squeezes each 512-frame block into 480 before encoding
// ("resample 512 frames to 480 to fix the noise"). We do the same.

struct HidInfo3   // SDL3's SDL_hid_device_info
{
	char *path;
	unsigned short vendor_id;
	unsigned short product_id;
	wchar_t *serial_number;
	unsigned short release_number;
	wchar_t *manufacturer_string;
	wchar_t *product_string;
	unsigned short usage_page;
	unsigned short usage;
	int interface_number;
	int interface_class;
	int interface_subclass;
	int interface_protocol;
	int bus_type;     // SDL_HID_API_BUS_BLUETOOTH = 2
	HidInfo3 *next;
};
typedef int (*PFN_hid_init)(void);
typedef HidInfo3 *(*PFN_hid_enumerate)(unsigned short, unsigned short);
typedef void (*PFN_hid_free_enumeration)(HidInfo3 *);
typedef void *(*PFN_hid_open_path)(const char *);
typedef int (*PFN_hid_write)(void *, const unsigned char *, size_t);
typedef void (*PFN_hid_close)(void *);
typedef void (*PFN_DelayPrecise)(uint64_t);
static PFN_hid_write HidWrite;
static PFN_hid_close HidClose;
static PFN_DelayPrecise DelayPrecise;

static const int BT_RATE = 3000;
static const int BT_FRAMES = 32;                       // per report
static const int BT_DECIM = RATE / BT_RATE;            // 16
static const int BT_IN_FRAMES = BT_FRAMES * BT_DECIM;  // 512 frames at 48 kHz per report
static const int BT_REPORT_LEN = 142;                  // 0x32, haptics only
static const int BT_REPORT_LEN_SPK1 = 398;             // 0x36, one haptics + one speaker frame
static const int BT_REPORT_LEN_SPK2 = 547;             // 0x39, two of each
static const int BT_REPORT_MAX = BT_REPORT_LEN_SPK2;
static const int BT_OPUS_BYTES = 200;                  // one speaker frame: 160 kbit/s CBR, 10 ms
static const int BT_OPUS_FRAMES = 480;                 // 10 ms at 48 kHz
static const int BT_TAPS = 255;                       // decimation low-pass, odd length
static const int BT_MAX_FAILS = 50;                    // ~0.5 s of failed writes = gone
static const double BT_PI = 3.14159265358979323846;    // (M_PI isn't standard: MSVC)

static void *gBtDev = nullptr;
static std::thread *gBtThread = nullptr;   // a pointer: a joinable std::thread destroyed at exit aborts
static std::atomic<bool> gBtRun(false);
static std::atomic<bool> gBtFailed(false);
static float gBtFir[BT_TAPS];
static float gBtHist[2][BT_TAPS - 1 + BT_IN_FRAMES];   // per actuator: filter history + this block
static uint32_t gBtCrcTable[256];
static std::atomic<float> gBtLevel(1.0f);
static std::atomic<int> gBtBufferLength(48);   // the pad's audio buffer length (DS5Dongle: default 48, 16..128)
static std::atomic<bool> gBtTwoFrames(true);   // two frames per report (DS5Dongle's default): half the reports

// ---- Bluetooth speaker: libopus, loaded at runtime like SDL ----
// Only the encoder is used. The constants are libopus's own (opus_defines.h).
static const int OPUS_OK_ = 0;
static const int OPUS_APP_RESTRICTED_LOWDELAY = 2051;
static const int OPUS_APP_RESTRICTED_CELT = 2053;      // libopus 1.6+; older ones refuse it
static const int OPUS_SET_BITRATE_REQ = 4002;
static const int OPUS_SET_VBR_REQ = 4006;
static const int OPUS_SET_COMPLEXITY_REQ = 4010;
static const int OPUS_RESET_STATE_REQ = 4028;
static const int OPUS_SET_EXPERT_FRAME_DURATION_REQ = 4040;
static const int OPUS_FRAMESIZE_10_MS_ = 5003;
typedef void *(*PFN_opus_encoder_create)(int32_t fs, int channels, int application, int *error);
typedef int (*PFN_opus_encoder_ctl)(void *st, int request, ...);
typedef int32_t (*PFN_opus_encode_float)(void *st, const float *pcm, int frames, unsigned char *data, int32_t maxBytes);
typedef void (*PFN_opus_encoder_destroy)(void *st);
typedef const char *(*PFN_opus_get_version_string)(void);
static PFN_opus_encoder_create OpusEncoderCreate;
static PFN_opus_encoder_ctl OpusEncoderCtl;
static PFN_opus_encode_float OpusEncodeFloat;
static PFN_opus_encoder_destroy OpusEncoderDestroy;
static void *gOpusLib = nullptr;
static bool gOpusTried = false;

static void *gOpusEnc = nullptr;                       // sender thread only (created/destroyed around it)
static std::atomic<bool> gBtSpeakerWanted(true);       // "phone calls on controller" setting
static std::atomic<bool> gBtSpeakerHeadset(false);     // send as headset-jack audio (0x16) instead of speaker (0x13)
static std::atomic<bool> gBtSpeakerOk(false);          // the sender is sending speaker reports
static float gBtSpk[BT_IN_FRAMES];                     // this frame's speaker samples (48 kHz mono)
static float gBtSpkHist[3];                            // the previous frame's last 3 samples (resampler)

// Finds libopus. REVC_OPUS_LIB=/path/to/libopus overrides. False = no Bluetooth speaker.
static bool
LoadOpus()
{
	if(gOpusLib) return true;
	if(gOpusTried) return false;
	gOpusTried = true;
	static const char *const names[] = {
#if defined(_WIN32)
		"opus.dll", "libopus-0.dll",
#elif defined(__APPLE__)
		"@executable_path/../Frameworks/libopus.0.dylib",   // bundled in reVC.app
		"libopus.0.dylib", "/opt/homebrew/lib/libopus.0.dylib", "/usr/local/lib/libopus.0.dylib",
#else
		"libopus.so.0", "libopus.so",
#endif
	};
	const char *env = getenv("REVC_OPUS_LIB");
	const char *used = nullptr;
	if(env && *env) {
		gOpusLib = detail::LibOpen(env);
		if(gOpusLib) used = env;
		else DALOG("speaker: REVC_OPUS_LIB=%s could not be loaded, trying the usual names", env);
	}
	for(size_t i = 0; !gOpusLib && i < sizeof(names) / sizeof(names[0]); i++) {
		gOpusLib = detail::LibOpen(names[i]);
		if(gOpusLib) used = names[i];
	}
	if(!gOpusLib) {
		DALOG("speaker: libopus not found, so the speaker stays off on Bluetooth (calls play on your "
		      "speakers). Install libopus (Linux: package libopus0; macOS: brew install opus) or set REVC_OPUS_LIB.");
		return false;
	}
	OpusEncoderCreate = (PFN_opus_encoder_create)detail::LibSym(gOpusLib, "opus_encoder_create");
	OpusEncoderCtl = (PFN_opus_encoder_ctl)detail::LibSym(gOpusLib, "opus_encoder_ctl");
	OpusEncodeFloat = (PFN_opus_encode_float)detail::LibSym(gOpusLib, "opus_encode_float");
	OpusEncoderDestroy = (PFN_opus_encoder_destroy)detail::LibSym(gOpusLib, "opus_encoder_destroy");
	PFN_opus_get_version_string version = (PFN_opus_get_version_string)detail::LibSym(gOpusLib, "opus_get_version_string");
	if(!OpusEncoderCreate || !OpusEncoderCtl || !OpusEncodeFloat || !OpusEncoderDestroy) {
		DALOG("speaker: %s has no Opus encoder functions; the speaker stays off on Bluetooth.", used);
		detail::LibClose(gOpusLib);
		gOpusLib = nullptr;
		return false;
	}
	DALOG("speaker: loaded %s (%s)", used, version ? version() : "libopus");
	return true;
}

// DS5Dongle's encoder: CELT only, 48 kHz stereo, 10 ms frames, CBR 160 kbit/s, complexity 0.
static void *
CreateOpusEncoder()
{
	int err = 0;
	void *enc = OpusEncoderCreate(48000, 2, OPUS_APP_RESTRICTED_CELT, &err);
	const char *mode = "CELT";
	if(!enc || err != OPUS_OK_) {   // libopus before 1.6: its CELT-only mode is "restricted low delay"
		enc = OpusEncoderCreate(48000, 2, OPUS_APP_RESTRICTED_LOWDELAY, &err);
		mode = "CELT, low delay";
	}
	if(!enc || err != OPUS_OK_) {
		DALOG("speaker: can't create the Opus encoder (error %d); the speaker stays off on Bluetooth.", err);
		return nullptr;
	}
	bool ok = OpusEncoderCtl(enc, OPUS_SET_EXPERT_FRAME_DURATION_REQ, (int32_t)OPUS_FRAMESIZE_10_MS_) == OPUS_OK_ &&
	          OpusEncoderCtl(enc, OPUS_SET_BITRATE_REQ, (int32_t)(BT_OPUS_BYTES * 8 * 100)) == OPUS_OK_ &&
	          OpusEncoderCtl(enc, OPUS_SET_VBR_REQ, (int32_t)0) == OPUS_OK_ &&
	          OpusEncoderCtl(enc, OPUS_SET_COMPLEXITY_REQ, (int32_t)0) == OPUS_OK_;
	if(!ok) {
		DALOG("speaker: the Opus encoder refused the DualSense settings; the speaker stays off on Bluetooth.");
		OpusEncoderDestroy(enc);
		return nullptr;
	}
	DALOG("speaker: Opus encoder ready (%s, 48 kHz stereo, 10 ms, %d kbit/s CBR)", mode, BT_OPUS_BYTES * 8 * 100 / 1000);
	return enc;
}

// 512 speaker samples (one haptics frame, 10.67 ms) -> 480 (one 10 ms Opus frame), stereo L = R.
// Cubic Hermite, two samples late so every point it needs is already here.
static void
BtSqueezeSpeaker(float *out /* 480 x 2 */)
{
	float y[3 + BT_IN_FRAMES];
	y[0] = gBtSpkHist[0]; y[1] = gBtSpkHist[1]; y[2] = gBtSpkHist[2];
	memcpy(y + 3, gBtSpk, sizeof(gBtSpk));
	for(int k = 0; k < BT_OPUS_FRAMES; k++) {
		int num = k * BT_IN_FRAMES;                 // position = k * 512 / 480, in y: + 1
		int i = num / BT_OPUS_FRAMES + 1;
		float t = (float)(num % BT_OPUS_FRAMES) / (float)BT_OPUS_FRAMES;
		float p0 = y[i - 1], p1 = y[i], p2 = y[i + 1], p3 = y[i + 2];
		float a = -0.5f * p0 + 1.5f * p1 - 1.5f * p2 + 0.5f * p3;
		float b = p0 - 2.5f * p1 + 2.0f * p2 - 0.5f * p3;
		float c = -0.5f * p0 + 0.5f * p2;
		float v = ((a * t + b) * t + c) * t + p1;
		v = v < -1.0f ? -1.0f : v > 1.0f ? 1.0f : v;
		out[2 * k] = out[2 * k + 1] = v;
	}
	memcpy(gBtSpkHist, &gBtSpk[BT_IN_FRAMES - 3], sizeof(gBtSpkHist));
}

// This frame's speaker audio as one Opus frame. False on an encoder error.
static bool
BtEncodeSpeaker(uint8_t *out /* BT_OPUS_BYTES */)
{
	float pcm[BT_OPUS_FRAMES * 2];
	BtSqueezeSpeaker(pcm);
	int32_t n = OpusEncodeFloat(gOpusEnc, pcm, BT_OPUS_FRAMES, out, BT_OPUS_BYTES);
	if(n <= 0) return false;
	if(n < BT_OPUS_BYTES) memset(out + n, 0, BT_OPUS_BYTES - n);
	return true;
}

static void
BtInitTables()
{
	// windowed-sinc low-pass at 1.2 kHz (output Nyquist is 1.5 kHz), Blackman window, unity DC gain
	const double fc = 1200.0 / RATE;
	double sum = 0.0;
	for(int i = 0; i < BT_TAPS; i++) {
		double m = i - (BT_TAPS - 1) / 2.0;
		double sinc = m == 0.0 ? 2.0 * fc : sin(2.0 * BT_PI * fc * m) / (BT_PI * m);
		double w = 0.42 - 0.5 * cos(2.0 * BT_PI * i / (BT_TAPS - 1)) + 0.08 * cos(4.0 * BT_PI * i / (BT_TAPS - 1));
		gBtFir[i] = (float)(sinc * w);
		sum += gBtFir[i];
	}
	for(int i = 0; i < BT_TAPS; i++) gBtFir[i] = (float)(gBtFir[i] / sum);
	for(uint32_t n = 0; n < 256; n++) {
		uint32_t c = n;
		for(int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
		gBtCrcTable[n] = c;
	}
	memset(gBtHist, 0, sizeof(gBtHist));
}

static uint32_t
BtCrc(const uint8_t *data, int len)
{
	uint32_t crc = 0xFFFFFFFFu;
	crc = gBtCrcTable[(crc ^ 0xA2) & 0xFF] ^ (crc >> 8);   // output-report seed byte
	for(int i = 0; i < len; i++) crc = gBtCrcTable[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
	return ~crc;
}

static uint8_t
BtSample(float x)
{
	int v = (int)lrintf(127.0f * x);
	return (uint8_t)(int8_t)(v < -128 ? -128 : v > 127 ? 127 : v);   // signed 8-bit
}

// One 3 kHz frame (32 stereo samples = 64 bytes): render 512 frames of the mixer, keep the
// actuator channels, low-pass + take every 16th. The speaker channel goes to gBtSpk.
static void
BtBuildFrame(uint8_t *out)
{
	const int H = BT_TAPS - 1;
	float buf[BLOCK_FRAMES * CHANNELS];
	for(int done = 0; done < BT_IN_FRAMES; ) {
		int n = BT_IN_FRAMES - done < BLOCK_FRAMES ? BT_IN_FRAMES - done : BLOCK_FRAMES;
		Render(buf, n);
		for(int i = 0; i < n; i++) {
			gBtSpk[done + i] = buf[i * CHANNELS + 0];   // speaker (channels 1 and 2 are the same)
			gBtHist[0][H + done + i] = buf[i * CHANNELS + 2];
			gBtHist[1][H + done + i] = buf[i * CHANNELS + 3];
		}
		done += n;
	}
	const float level = gBtLevel.load(std::memory_order_relaxed);
	for(int f = 0; f < BT_FRAMES; f++) {
		int end = H + (f + 1) * BT_DECIM - 1;   // newest input sample for this output
		float acc[2] = { 0.0f, 0.0f };
		for(int ch = 0; ch < 2; ch++) {
			const float *x = &gBtHist[ch][end - H];
			float a = 0.0f;
			for(int k = 0; k < BT_TAPS; k++) a += gBtFir[k] * x[k];
			acc[ch] = a * level;
		}
		out[2 * f] = BtSample(acc[0]);       // left actuator
		out[2 * f + 1] = BtSample(acc[1]);   // right actuator
	}
	// keep the last H input samples as history for the next block
	for(int ch = 0; ch < 2; ch++) memmove(gBtHist[ch], &gBtHist[ch][BT_IN_FRAMES], H * sizeof(float));
}

// One report with 1 or 2 frames: haptics only (0x32), or haptics + speaker (0x36 / 0x39).
// counter counts frames, seq counts reports. *speaker: in = send speaker audio, out = false if
// the encoder failed (the report is then haptics only). Returns the report's length.
static int
BtBuildReport(uint8_t *rep, uint8_t seq, uint8_t counter, int frames, bool *speaker)
{
	uint8_t hap[2][2 * BT_FRAMES];
	uint8_t opus[2][BT_OPUS_BYTES];
	for(int i = 0; i < frames; i++) {
		BtBuildFrame(hap[i]);
		if(*speaker && !BtEncodeSpeaker(opus[i])) *speaker = false;
	}
	const uint8_t bufLen = (uint8_t)gBtBufferLength.load(std::memory_order_relaxed);
	const uint8_t spkPacket = gBtSpeakerHeadset.load(std::memory_order_relaxed) ? 0x16 : 0x13;
	int len;
	if(!*speaker) {
		len = BT_REPORT_LEN;
		memset(rep, 0, len);
		rep[0] = 0x32;
		rep[1] = (uint8_t)((seq & 0x0F) << 4);
		rep[2] = 0x11 | 0x80; rep[3] = 4;            // packet 0x11, sized, 4 bytes
		rep[4] = 0x66;                               // flags: two buffer-length bytes + counter (no mic)
		rep[5] = bufLen; rep[6] = bufLen;
		rep[7] = counter;
		rep[8] = 0x12 | (frames == 2 ? 0x40 : 0) | 0x80;   // packet 0x12, sized, maybe two frames
		rep[9] = 2 * BT_FRAMES;                      // 64: one frame's bytes even with two frames
		memcpy(rep + 10, hap, frames * 2 * BT_FRAMES);
	} else if(frames == 1) {
		len = BT_REPORT_LEN_SPK1;
		memset(rep, 0, len);
		rep[0] = 0x36;
		rep[1] = (uint8_t)((seq & 0x0F) << 4);
		rep[2] = 0x11 | 0x80; rep[3] = 7;            // packet 0x11, sized, 7 bytes
		rep[4] = 0xFE;                               // flags: five buffer-length bytes + counter (no mic)
		for(int i = 5; i <= 9; i++) rep[i] = bufLen;
		rep[10] = counter;
		rep[11] = 0x12 | 0x80;                       // haptics, one frame
		rep[12] = 2 * BT_FRAMES;
		memcpy(rep + 13, hap[0], 2 * BT_FRAMES);
		rep[77] = spkPacket | 0x80;                  // speaker / headset, one frame
		rep[78] = BT_OPUS_BYTES;
		memcpy(rep + 79, opus[0], BT_OPUS_BYTES);
	} else {
		len = BT_REPORT_LEN_SPK2;
		memset(rep, 0, len);
		rep[0] = 0x39;
		rep[1] = (uint8_t)((seq & 0x0F) << 4);
		rep[2] = 0x11 | 0x80; rep[3] = 6;            // packet 0x11, sized, 6 bytes
		rep[4] = 0x7E;                               // flags: four buffer-length bytes + counter (no mic)
		for(int i = 5; i <= 8; i++) rep[i] = bufLen;
		rep[9] = (uint8_t)(counter + 2);             // DS5Dongle counts this report first here
		rep[10] = 0x12 | 0x40 | 0x80;                // haptics, two frames
		rep[11] = 2 * BT_FRAMES;
		memcpy(rep + 12, hap, 2 * 2 * BT_FRAMES);
		rep[140] = spkPacket | 0x40 | 0x80;          // speaker / headset, two frames
		rep[141] = BT_OPUS_BYTES;                    // one frame's bytes, as with haptics
		memcpy(rep + 142, opus, 2 * BT_OPUS_BYTES);
	}
	uint32_t crc = BtCrc(rep, len - 4);
	rep[len - 4] = crc & 0xFF;
	rep[len - 3] = (crc >> 8) & 0xFF;
	rep[len - 2] = (crc >> 16) & 0xFF;
	rep[len - 1] = (crc >> 24) & 0xFF;
	return len;
}

static void
BtThreadFn()
{
	using clock = std::chrono::steady_clock;
	typedef std::chrono::duration<double, std::milli> ms;
#ifdef _WIN32
	// Windows: the sender must not wait behind the game's own threads (SDL gives its audio
	// threads the same priority). SDL_THREAD_PRIORITY_TIME_CRITICAL = 3.
	typedef bool (*PFN_SetCurrentThreadPriority)(int);
	if(PFN_SetCurrentThreadPriority setPrio = (PFN_SetCurrentThreadPriority)detail::SdlSym("SDL_SetCurrentThreadPriority"))
		if(!setPrio(3)) DALOG("bluetooth: couldn't raise the sender's priority (%s)", detail::SdlError());
#endif
	const auto frameTime = std::chrono::nanoseconds(1000000000LL * BT_FRAMES / BT_RATE);
	auto next = clock::now();
	uint8_t rep[BT_REPORT_MAX];
	uint8_t counter = 0, seq = 0;
	int fails = 0;
	bool spkBroken = false, spkWas = false;
	// timing report: every 10 s when something went wrong (always with REVC_DUALSENSE_DEBUG=1)
	const char *dbg = getenv("REVC_DUALSENSE_DEBUG");
	const bool verbose = dbg && *dbg && *dbg != '0';
	auto statStart = clock::now();
	int stReports = 0, stSlow = 0, stLate = 0, stResync = 0, stFailed = 0;
	double stWriteSum = 0.0, stWriteMax = 0.0, stLateMax = 0.0;
	while(gBtRun.load()) {
		int frames = gBtTwoFrames.load(std::memory_order_relaxed) ? 2 : 1;
		const auto period = frameTime * frames;
		bool spk = gOpusEnc && !spkBroken && gBtSpeakerWanted.load(std::memory_order_relaxed);
		if(spk && !spkWas) {   // (re)starting: a fresh encoder state, the resampler from silence
			OpusEncoderCtl(gOpusEnc, OPUS_RESET_STATE_REQ);
			memset(gBtSpkHist, 0, sizeof(gBtSpkHist));
		}
		spkWas = spk;
		gBtSpeakerOk = spk;
		int len = BtBuildReport(rep, seq++, counter, frames, &spk);
		if(spkWas && !spk) {
			spkBroken = true;
			spkWas = false;
			gBtSpeakerOk = false;   // calls go back to the normal speakers
			DALOG("speaker: Opus encoding failed; the speaker is off on Bluetooth until the controller reconnects.");
		}
		counter += (uint8_t)frames;
		auto w0 = clock::now();
		int wr = HidWrite(gBtDev, rep, len);
		double writeMs = ms(clock::now() - w0).count();
		stReports++;
		stWriteSum += writeMs;
		if(writeMs > stWriteMax) stWriteMax = writeMs;
		if(writeMs > ms(period).count()) stSlow++;
		if(wr < 0) {
			stFailed++;
			if(++fails >= BT_MAX_FAILS) {
				gBtFailed = true;   // the pad went away; CheckAlive() closes us
				break;
			}
		} else
			fails = 0;
		next += period;
		auto now = clock::now();
		if(now > next) {   // behind schedule: the next report goes out at once
			double lateMs = ms(now - next).count();
			if(lateMs > ms(period).count() * 0.5) stLate++;
			if(lateMs > stLateMax) stLateMax = lateMs;
		}
		if(now - next > period * 4) { next = now; stResync++; }   // fell far behind (a hitch): don't burst to catch up
		if(now - statStart >= std::chrono::seconds(10)) {
			if(verbose || stSlow || stResync || stFailed || stLate > stReports / 50)
				DALOG("bluetooth: %d reports in 10 s; write %.1f ms avg, %.1f ms max; %d writes longer than a report (%.1f ms), "
				      "%d late by over half a report (worst %.1f ms), %d resyncs, %d failed",
				      stReports, stReports ? stWriteSum / stReports : 0.0, stWriteMax, stSlow, ms(period).count(),
				      stLate, stLateMax, stResync, stFailed);
			statStart = now;
			stReports = stSlow = stLate = stResync = stFailed = 0;
			stWriteSum = stWriteMax = stLateMax = 0.0;
		}
		if(next > now) {
			if(DelayPrecise)
				DelayPrecise((uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(next - now).count());
			else
				std::this_thread::sleep_until(next);
		}
	}
}

// "a0:5a:5c:..." / L"A05A5C..." -> "a05a5c..." for comparing serials
static void
NormSerial(const char *in, const wchar_t *win, char *out, int size)
{
	int n = 0;
	for(int i = 0; n < size - 1; i++) {
		int c = in ? (unsigned char)in[i] : win ? (int)win[i] : 0;
		if(!c) break;
		if(c < 128 && isxdigit(c)) out[n++] = (char)tolower(c);
	}
	out[n] = '\0';
}

static void
CloseBluetooth()
{
	if(!gBtDev) return;
	gBtRun = false;
	if(gBtThread) {
		if(gBtThread->joinable()) gBtThread->join();
		delete gBtThread;
		gBtThread = nullptr;
	}
	HidClose(gBtDev);
	gBtDev = nullptr;
	gBtSpeakerOk = false;
	if(gOpusEnc) {
		OpusEncoderDestroy(gOpusEnc);
		gOpusEnc = nullptr;
	}
}

static void
CloseBluetoothAtExit()
{
	CloseBluetooth();
}

bool
TryOpenBluetooth(const char *serial)
{
	if(IsOpen()) return true;
	if(detail::SdlMajor() != 3) {
		if(!gWarnedMissing) {
			gWarnedMissing = true;
			DALOG("haptics: Bluetooth haptics need SDL3 (this is SDL %d); classic rumble is used.", detail::SdlMajor());
		}
		return false;
	}
	PFN_hid_init hidInit = (PFN_hid_init)detail::SdlSym("SDL_hid_init");
	PFN_hid_enumerate hidEnum = (PFN_hid_enumerate)detail::SdlSym("SDL_hid_enumerate");
	PFN_hid_free_enumeration hidFree = (PFN_hid_free_enumeration)detail::SdlSym("SDL_hid_free_enumeration");
	PFN_hid_open_path hidOpen = (PFN_hid_open_path)detail::SdlSym("SDL_hid_open_path");
	HidWrite = (PFN_hid_write)detail::SdlSym("SDL_hid_write");
	HidClose = (PFN_hid_close)detail::SdlSym("SDL_hid_close");
	DelayPrecise = (PFN_DelayPrecise)detail::SdlSym("SDL_DelayPrecise");
	if(!hidInit || !hidEnum || !hidFree || !hidOpen || !HidWrite || !HidClose) {
		if(!gWarnedMissing) {
			gWarnedMissing = true;
			DALOG("haptics: this SDL has no HID API; classic rumble is used over Bluetooth.");
		}
		return false;
	}
	static bool hidInited = false;
	if(!hidInited) {
		if(hidInit() != 0) return false;
		hidInited = true;
	}

	char want[64] = "";
	NormSerial(serial, nullptr, want, sizeof(want));
	HidInfo3 *list = hidEnum(0x054C, 0), *pick = nullptr;
	int found = 0;
	for(HidInfo3 *d = list; d; d = d->next) {
		if(d->bus_type != 2 || (d->product_id != 0x0CE6 && d->product_id != 0x0DF2)) continue;
		found++;
		char have[64];
		NormSerial(nullptr, d->serial_number, have, sizeof(have));
		if(!pick || (want[0] && !strcmp(want, have))) pick = d;
	}
	if(!pick) {
		hidFree(list);
		if(!gWarnedMissing) {
			gWarnedMissing = true;
			DALOG("haptics: no DualSense on Bluetooth in the HID list; classic rumble is used.");
		}
		return false;
	}
	gBtDev = hidOpen(pick->path);
	if(!gBtDev) {
		DALOG("haptics: can't open the controller's Bluetooth HID handle (%s); classic rumble is used.", detail::SdlError());
		hidFree(list);
		gWarnedMissing = true;
		return false;
	}
	snprintf(gDeviceName, sizeof(gDeviceName), "Bluetooth haptics (%d Hz)", BT_RATE);
	gDeviceChannels = 2;
	if(found > 1) DALOG("haptics: %d DualSense controllers on Bluetooth; using the one matching serial \"%s\"", found, serial ? serial : "?");
	hidFree(list);

	DALOG("haptics: using %s, %s", gDeviceName, gBtTwoFrames.load() ? "two frames per report (every 21.3 ms)" : "one frame per report (every 10.7 ms)");
	BtInitTables();
	// the speaker needs libopus; without it this stays haptics only (report 0x32)
	gOpusEnc = LoadOpus() ? CreateOpusEncoder() : nullptr;
	memset(gBtSpkHist, 0, sizeof(gBtSpkHist));
	gBtSpeakerOk = gOpusEnc && gBtSpeakerWanted.load();
	gBtFailed = false;
	gBtRun = true;
	gBtThread = new std::thread(BtThreadFn);
	static bool atExitSet = false;
	if(!atExitSet) {
		atExitSet = true;
		atexit(CloseBluetoothAtExit);   // any exit path: stop the sender before SDL goes away
	}
	gWarnedMissing = false;
	return true;
}

void SetBluetoothLevel(float v) { gBtLevel = v < 0.0f ? 0.0f : v > 2.0f ? 2.0f : v; }
void SetBluetoothBufferLength(int v) { gBtBufferLength = v < 16 ? 16 : v > 255 ? 255 : v; }   // one byte; DS5Dongle stops at 128
void SetBluetoothTwoFrames(bool on) { gBtTwoFrames = on; }

void
SetBluetoothSpeaker(bool on, bool headset)
{
	gBtSpeakerWanted = on;
	gBtSpeakerHeadset = headset;
	if(!on) gBtSpeakerOk = false;   // at once: the sender only notices at its next report
}

bool
BluetoothSpeakerReady()
{
	return gBtDev != nullptr && gBtSpeakerOk.load();
}

bool
IsBluetooth()
{
	return gBtDev != nullptr;
}


bool
IsOpen()
{
	return gStream3 != nullptr || gDevice2 != 0 || gBtDev != nullptr;
}

bool
TryOpen()
{
	if(IsOpen()) return true;
	if(!InitAudio()) return false;
	bool ok = OpenBest();
	if(ok) {
		gWarnedMissing = false;
		gWarnedStereo = false;
		DALOG("haptics: using \"%s\" (%d ch, %d Hz, %d-frame buffer)", gDeviceName, gDeviceChannels, RATE, gDeviceFrames);
	} else if(!gWarnedMissing && !gWarnedStereo) {
		gWarnedMissing = true;
		DALOG("haptics: no DualSense audio device found (USB only). Haptics off; classic rumble is used.");
	}
	return ok;
}

void
Close()
{
	CloseBluetooth();
	if(gStream3) {
		DestroyStream3(gStream3);   // also closes the device
		gStream3 = nullptr;
		gDevice3 = 0;
	}
	if(gDevice2) {
		CloseDevice2(gDevice2);
		gDevice2 = 0;
	}
	gDeviceName[0] = '\0';
	gDeviceChannels = 0;
	// the audio thread is gone now; reset the mixer directly
	for(int i = 0; i < MAX_VOICES; i++) gVoices[i].on = false;
	gRumLowSm = gRumHighSm = 0.0f;
	gRumbleLow = 0.0f;
	gRumbleHigh = 0.0f;
	gEngAmp = 0.0f;
	gSpkTestLeft = 0;
	{
		std::lock_guard<std::mutex> lock(gPendingLock);
		gPendingCount = 0;
		gEngineTarget.amp = 0.0f;
		gEngineNow.amp = 0.0f;
	}
	// a routed speaker source keeps its owner (the game may still feed it), but
	// whatever was buffered is dropped; the game side un-routes on its next update
	std::lock_guard<std::mutex> lock(gSpkLock);
	gSpkRead = gSpkCount = 0;
}

bool
CheckAlive()
{
	if(!IsOpen()) return false;
	bool alive = true;
	if(gBtDev) {
		alive = !gBtFailed.load();
	} else if(gStream3) {
		// SDL3 doesn't move a stream opened on a specific device; check it's still listed
		int count = 0;
		uint32_t *ids = GetPlaybackDevices3(&count);
		alive = false;
		if(ids) {
			for(int i = 0; i < count; i++)
				if(ids[i] == gDevice3) alive = true;
			Free(ids);
		}
	} else if(gDevice2) {
		alive = GetDeviceStatus2(gDevice2) != 0;   // SDL_AUDIO_STOPPED once the device is removed
	}
	if(!alive) {
		DALOG("haptics: \"%s\" went away", gDeviceName);
		Close();
	}
	return alive;
}

void
Shutdown()
{
	Close();
	if(gInitDone) {
		QuitSubSystem(INIT_AUDIO);
		gInitDone = false;
	}
}

void
ListDevices()
{
	if(!InitAudio()) {
		DALOG("haptics: SDL audio is not available");
		return;
	}
	if(detail::SdlMajor() == 3) {
		int count = 0;
		uint32_t *ids = GetPlaybackDevices3(&count);
		DALOG("audio playback devices (SDL3, driver \"%s\"): %d", GetCurrentDriver ? GetCurrentDriver() : "?", count);
		for(int i = 0; ids && i < count; i++) {
			Spec3 spec = { 0, 0, 0 };
			int frames = 0;
			bool ok = GetDeviceFormat3(ids[i], &spec, &frames);
			const char *name = GetDeviceName3(ids[i]);
			DALOG("  [%u] \"%s\": %d ch, %d Hz, %d frames%s", ids[i], name ? name : "?", ok ? spec.channels : 0,
			      ok ? spec.freq : 0, frames, LooksLikeDualSense(name) ? "  <- DualSense" : "");
		}
		if(ids) Free(ids);
	} else {
		int n = GetNumDevices2(0);
		DALOG("audio playback devices (SDL2, driver \"%s\"): %d", GetCurrentDriver ? GetCurrentDriver() : "?", n);
		for(int i = 0; i < n; i++) {
			const char *name = GetDeviceName2(i, 0);
			Spec2 spec;
			memset(&spec, 0, sizeof(spec));
			bool ok = GetDeviceSpec2 && GetDeviceSpec2(i, 0, &spec) == 0;
			DALOG("  [%d] \"%s\": %d ch, %d Hz%s", i, name ? name : "?", ok ? spec.channels : -1, ok ? spec.freq : 0,
			      LooksLikeDualSense(name) ? "  <- DualSense" : "");
		}
	}
	if(IsOpen()) DALOG("haptics output: \"%s\"", gDeviceName);
	else DALOG("haptics output: none");
}

const char *DeviceName() { return gDeviceName; }
int DeviceChannels() { return gDeviceChannels; }

void
SetVolume(float v)
{
	gVolume = v < 0.0f ? 0.0f : (v > 2.0f ? 2.0f : v);
}

void
SetRumble(float low, float high)
{
	gRumbleLow = low < 0.0f ? 0.0f : (low > 1.0f ? 1.0f : low);
	gRumbleHigh = high < 0.0f ? 0.0f : (high > 1.0f ? 1.0f : high);
}

void
Play(const Shape &s, float strength, float pan, float delay)
{
	if(!IsOpen() || strength <= 0.0f) return;
	std::lock_guard<std::mutex> lock(gPendingLock);
	if(gPendingCount >= MAX_PENDING) return;
	Pending &p = gPending[gPendingCount++];
	p.s = s;
	p.strength = strength > 2.0f ? 2.0f : strength;
	p.pan = pan;
	p.delay = delay;
}

void
StopAll()
{
	gRumbleLow = 0.0f;
	gRumbleHigh = 0.0f;
	gStopAll = true;
	std::lock_guard<std::mutex> lock(gPendingLock);
	gPendingCount = 0;
	gEngineTarget.amp = 0.0f;
}

void
SetEngine(const Engine &e)
{
	std::lock_guard<std::mutex> lock(gPendingLock);
	gEngineTarget = e;
	if(gEngineTarget.amp < 0.0f) gEngineTarget.amp = 0.0f;
	if(gEngineTarget.amp > 1.0f) gEngineTarget.amp = 1.0f;
	if(gEngineTarget.hz < 5.0f) gEngineTarget.hz = 5.0f;
}

// ---- speaker ----

uint32_t
SpeakerBegin(const void *owner)
{
	std::lock_guard<std::mutex> lock(gSpkLock);
	if(!gSpkRing) gSpkRing = new float[SPK_RING];
	gSpkOwner = owner;
	gSpkGen++;
	gSpkRead = gSpkCount = 0;
	gSpkPlaying = false;
	gSpkGain = 1.0f;
	gSpkVibrate = 0.0f;
	gSpkResPos = 0.0f;
	gSpkResLast = 0.0f;
	gSpkWarnedFull = false;
	return gSpkGen;
}

uint32_t
SpeakerFlush(const void *owner)
{
	std::lock_guard<std::mutex> lock(gSpkLock);
	if(owner != gSpkOwner) return 0;
	gSpkGen++;
	gSpkRead = gSpkCount = 0;
	gSpkResPos = 0.0f;
	gSpkResLast = 0.0f;
	return gSpkGen;
}

void
SpeakerFeed(const void *owner, uint32_t gen, const int16_t *left, const int16_t *right, int frames, int rate)
{
	if(frames <= 0 || rate <= 0 || !left) return;
	if(!right) right = left;
	std::lock_guard<std::mutex> lock(gSpkLock);
	if(owner != gSpkOwner || gen != gSpkGen || !gSpkRing) return;   // stale (seeked or replaced)
	// linear resampling to 48 kHz; e[0] = last sample of the previous feed, e[k+1] = input k
	const float step = (float)rate / (float)RATE;
	float pos = gSpkResPos;
	float prev = gSpkResLast;
	int write = gSpkRead + gSpkCount;
	if(write >= SPK_RING) write -= SPK_RING;
	while(pos < (float)frames) {
		int i = (int)pos;
		float f = pos - (float)i;
		float a = i == 0 ? prev : ((float)left[i - 1] + (float)right[i - 1]) * (0.5f / 32768.0f);
		float b = ((float)left[i] + (float)right[i]) * (0.5f / 32768.0f);
		if(gSpkCount >= SPK_RING) {
			if(!gSpkWarnedFull) { gSpkWarnedFull = true; DALOG("speaker: buffer full, dropping audio"); }
			break;
		}
		gSpkRing[write] = a + (b - a) * f;
		if(++write >= SPK_RING) write = 0;
		gSpkCount++;
		pos += step;
	}
	gSpkResPos = pos - (float)frames;
	if(gSpkResPos < 0.0f) gSpkResPos = 0.0f;
	gSpkResLast = ((float)left[frames - 1] + (float)right[frames - 1]) * (0.5f / 32768.0f);
}

void
SpeakerPlay(const void *owner, bool playing)
{
	std::lock_guard<std::mutex> lock(gSpkLock);
	if(owner == gSpkOwner) gSpkPlaying = playing;
}

void
SpeakerSetGain(const void *owner, float gain)
{
	std::lock_guard<std::mutex> lock(gSpkLock);
	if(owner == gSpkOwner) gSpkGain = gain < 0.0f ? 0.0f : (gain > 2.0f ? 2.0f : gain);
}

void
SpeakerSetVibrate(const void *owner, float amount)
{
	std::lock_guard<std::mutex> lock(gSpkLock);
	if(owner == gSpkOwner) gSpkVibrate = amount < 0.0f ? 0.0f : (amount > 1.0f ? 1.0f : amount);
}

void
SpeakerEnd(const void *owner)
{
	std::lock_guard<std::mutex> lock(gSpkLock);
	if(owner != gSpkOwner) return;
	gSpkOwner = nullptr;
	gSpkVibrate = 0.0f;
	gSpkGen++;
	gSpkRead = gSpkCount = 0;
	gSpkPlaying = false;
}

void
SpeakerTestTone()
{
	gSpkTestLeft = RATE / 2;
}

void
SetSpeakerVolume(float v)
{
	gSpkVolume = v < 0.0f ? 0.0f : (v > 2.0f ? 2.0f : v);
}

// ---- game sounds on the speaker ----

void
SfxPlay(int id, const int16_t *pcm, int frames, int rate, bool loop, int loopStart, int loopEnd, float gain)
{
	if(!pcm || frames <= 0 || rate <= 0) return;
	// to 48 kHz, linear (these are 22-32 kHz effects for a small speaker)
	double step = (double)rate / RATE;
	int len = (int)((double)frames / step);
	if(len > SFX_MAX_LEN) len = SFX_MAX_LEN;
	if(len < 1) return;
	float *buf = new float[len];
	for(int i = 0; i < len; i++) {
		double p = i * step;
		int a = (int)p;
		float f = (float)(p - a);
		float x0 = pcm[a] * (1.0f / 32768.0f);
		float x1 = a + 1 < frames ? pcm[a + 1] * (1.0f / 32768.0f) : x0;
		buf[i] = x0 + (x1 - x0) * f;
	}
	int ls = 0, le = len;
	if(loop) {
		ls = (int)(loopStart / step);
		le = loopEnd < 0 ? len : (int)(loopEnd / step);
		if(le > len) le = len;
		if(ls < 0 || ls >= le) { ls = 0; le = len; }
	}
	float *old = nullptr;
	{
		std::lock_guard<std::mutex> lock(gSpkLock);
		// same channel again, else a free voice, else the oldest one
		int slot = -1;
		for(int v = 0; v < MAX_SFX && slot < 0; v++)
			if(gSfx[v].buf && gSfx[v].id == id) slot = v;
		for(int v = 0; v < MAX_SFX && slot < 0; v++)
			if(!gSfx[v].on) slot = v;
		if(slot < 0) {
			slot = 0;
			for(int v = 1; v < MAX_SFX; v++)
				if(gSfxAge[v] < gSfxAge[slot]) slot = v;
		}
		SfxVoice &s = gSfx[slot];
		old = s.buf;
		s.id = id;
		s.buf = buf;
		s.len = len;
		s.pos = 0;
		s.loop = loop;
		s.loopStart = ls;
		s.loopEnd = le;
		s.gain = gain < 0.0f ? 0.0f : gain > 2.0f ? 2.0f : gain;
		s.fadeLeft = 0;
		s.on = true;
		gSfxAge[slot] = ++gSfxClock;
	}
	delete[] old;
}

void
SfxGain(int id, float gain)
{
	std::lock_guard<std::mutex> lock(gSpkLock);
	for(int v = 0; v < MAX_SFX; v++)
		if(gSfx[v].on && gSfx[v].id == id) gSfx[v].gain = gain < 0.0f ? 0.0f : gain > 2.0f ? 2.0f : gain;
}

void
SfxStop(int id)
{
	std::lock_guard<std::mutex> lock(gSpkLock);
	for(int v = 0; v < MAX_SFX; v++)
		if(gSfx[v].on && gSfx[v].id == id && gSfx[v].fadeLeft == 0) gSfx[v].fadeLeft = SFX_FADE;
}

void
SfxStopAll()
{
	std::lock_guard<std::mutex> lock(gSpkLock);
	for(int v = 0; v < MAX_SFX; v++) gSfx[v].on = false;
}

#ifdef DUALSENSE_AUDIO_SELFTEST
// Offline render for tests (no device): writes 'frames' interleaved 4-ch frames.
void SelfTestRender(float *out, int frames) { Render(out, frames); }
void SelfTestQueue(const Shape &s, float strength, float pan, float delay)
{
	Pending p = { s, strength, pan, delay };
	std::lock_guard<std::mutex> lock(gPendingLock);
	gPending[gPendingCount++] = p;
}
#endif

} // namespace Audio
} // namespace DualSenseFX
