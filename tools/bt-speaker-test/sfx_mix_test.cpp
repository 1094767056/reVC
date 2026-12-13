// Offline test for the game sounds mixed on the controller speaker (Audio::SfxPlay & co.).
// Renders the mixer without a device and checks the speaker channel.
//
// build (from the repo root):
//   g++ -O2 -std=c++17 -DDUALSENSE_AUDIO_SELFTEST -Isrc/extras tools/bt-speaker-test/sfx_mix_test.cpp
//       src/extras/DualSenseAudio.cpp -ldl -lpthread -o sfx_mix_test

#include "DualSenseAudio.h"
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vector>

using namespace DualSenseFX;

namespace DualSenseFX { namespace detail {
void *SdlSym(const char *) { return nullptr; }
int SdlMajor() { return 3; }
void SdlSetHint(const char *, const char *) {}
const char *SdlError() { return "none"; }
void *LibOpen(const char *n) { return dlopen(n, RTLD_NOW | RTLD_LOCAL); }
void *LibSym(void *l, const char *n) { return dlsym(l, n); }
void LibClose(void *l) { dlclose(l); }
}}
namespace DualSenseFX { namespace Audio { void SelfTestRender(float *out, int frames); }}

static int gFail = 0;
#define CHECK(c, ...) do { if(!(c)) { gFail++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while(0)

// render n frames, return the speaker channel
static std::vector<float> Run(int n)
{
	std::vector<float> all(n * 4), spk(n);
	for(int done = 0; done < n; done += 256) {
		int k = n - done < 256 ? n - done : 256;
		Audio::SelfTestRender(&all[done * 4], k);
	}
	for(int i = 0; i < n; i++) spk[i] = all[i * 4];
	return spk;
}
static double Peak(const std::vector<float> &x, int a, int b)
{
	double p = 0;
	for(int i = a; i < b && i < (int)x.size(); i++) p = fmax(p, fabs(x[i]));
	return p;
}
static double Freq(const std::vector<float> &x, int a, int b)
{
	double first = -1, last = -1; int n = 0;
	for(int i = a + 1; i < b; i++) if(x[i - 1] < 0 && x[i] >= 0) {
		double t = i - 1 + x[i - 1] / (x[i - 1] - x[i]);
		if(first < 0) first = t;
		last = t;
		n++;
	}
	return n > 1 ? (n - 1) * 48000.0 / (last - first) : 0;
}
static std::vector<int16_t> Sine(double hz, int rate, double sec, double amp)
{
	std::vector<int16_t> v((int)(rate * sec));
	for(size_t i = 0; i < v.size(); i++) v[i] = (int16_t)lrint(amp * 32767 * sin(2 * M_PI * hz * i / rate));
	return v;
}

int main()
{
	Audio::SetSpeakerVolume(1.0f);
	const double clip = 0.5 - 0.125 / 6.75;   // SoftClip(0.5)

	// 1. one-shot: a 1 kHz pickup-like sound at 22050 Hz, 0.25 s
	std::vector<int16_t> a = Sine(1000, 22050, 0.25, 0.5);
	Audio::SfxPlay(3, a.data(), (int)a.size(), 22050, false, 0, -1, 1.0f);
	std::vector<float> o = Run(48000 / 2);
	int len = 0;
	for(int i = 0; i < (int)o.size(); i++) if(fabs(o[i]) > 1e-4) len = i + 1;
	printf("one-shot: %.1f Hz, peak %.3f (expect %.3f), %d samples (expect ~%d), then %.5f\n",
	       Freq(o, 1000, 11000), Peak(o, 0, 12000), clip, len, 12000, Peak(o, 12100, 24000));
	CHECK(fabs(Freq(o, 1000, 11000) - 1000) < 2, "one-shot pitch");
	CHECK(fabs(Peak(o, 0, 12000) - clip) < 0.01, "one-shot level");
	CHECK(abs(len - 12000) < 10, "one-shot length");
	CHECK(Peak(o, 12100, 24000) == 0, "silence after the one-shot");

	// 2. loop until stopped, with a live volume change: a 500 Hz crackle-like loop of 0.1 s
	std::vector<int16_t> b = Sine(500, 22050, 0.1, 0.5);
	Audio::SfxPlay(7, b.data(), (int)b.size(), 22050, true, 0, -1, 1.0f);
	o = Run(24000);   // 0.5 s: five times the buffer
	printf("loop: %.1f Hz over 0.5 s, peak in the last 0.1 s %.3f\n", Freq(o, 100, 24000), Peak(o, 19200, 24000));
	CHECK(Peak(o, 19200, 24000) > 0.45, "loop stopped by itself");
	Audio::SfxGain(7, 0.25f);
	o = Run(4800);
	double g = Peak(o, 0, 4800);
	printf("loop at gain 0.25: peak %.3f (expect %.3f)\n", g, 0.125 - 0.125 * 0.125 * 0.125 / 6.75);
	CHECK(fabs(g - 0.125) < 0.005, "live gain");
	Audio::SfxStop(7);
	o = Run(4800);
	int stopAt = 0;
	for(int i = 0; i < 4800; i++) if(fabs(o[i]) > 1e-5) stopAt = i + 1;
	printf("stop: silent after %d samples (5 ms fade = 240)\n", stopAt);
	CHECK(stopAt <= 240, "fade-out longer than 5 ms");

	// 3. the same channel again replaces its voice (police radio words in a row)
	std::vector<int16_t> w1 = Sine(800, 22050, 0.3, 0.5), w2 = Sine(1200, 22050, 0.3, 0.5);
	Audio::SfxPlay(40, w1.data(), (int)w1.size(), 22050, false, 0, -1, 1.0f);
	Run(4800);
	Audio::SfxPlay(40, w2.data(), (int)w2.size(), 22050, false, 0, -1, 1.0f);
	o = Run(9600);
	printf("replace: %.1f Hz after the second word (expect 1200, not a mix)\n", Freq(o, 0, 9600));
	CHECK(fabs(Freq(o, 0, 9600) - 1200) < 3 && Peak(o, 0, 9600) < 0.5, "same id didn't replace");
	Run(48000);

	// 4. two halves of a stereo pair at 0.5 each = one full-level mono sound
	Audio::SfxPlay(1, a.data(), (int)a.size(), 22050, false, 0, -1, 0.5f);
	Audio::SfxPlay(2, a.data(), (int)a.size(), 22050, false, 0, -1, 0.5f);
	o = Run(12000);
	printf("stereo pair at 0.5 + 0.5: peak %.3f (expect %.3f)\n", Peak(o, 0, 12000), clip);
	CHECK(fabs(Peak(o, 0, 12000) - clip) < 0.01, "stereo pair level");

	// 5. more sounds than voices: the oldest goes, nothing breaks
	for(int id = 100; id < 120; id++) Audio::SfxPlay(id, a.data(), (int)a.size(), 22050, false, 0, -1, 0.05f);
	o = Run(12000);
	// each is 0.5 x 0.05 = 0.025: twelve voices give 0.30 (0.296 after the soft clip), never more
	printf("20 sounds at once on 12 voices: peak %.3f (expect 0.296)\n", Peak(o, 0, 12000));
	CHECK(fabs(Peak(o, 0, 12000) - 0.296) < 0.005, "voice stealing");
	Audio::SfxStopAll();
	o = Run(4800);
	CHECK(Peak(o, 0, 4800) == 0, "stop all");

	// 6. the speaker volume setting applies
	Audio::SetSpeakerVolume(0.5f);
	Audio::SfxPlay(3, a.data(), (int)a.size(), 22050, false, 0, -1, 1.0f);
	o = Run(12000);
	printf("speaker volume 50 %%: peak %.3f\n", Peak(o, 0, 12000));
	CHECK(fabs(Peak(o, 0, 12000) - (0.25 - 0.25 * 0.25 * 0.25 / 6.75)) < 0.01, "speaker volume");

	printf(gFail ? "%d FAILED checks\n" : "all checks passed\n", gFail);
	return gFail ? 1 : 0;
}
