// Offline test for the Bluetooth speaker path in DualSenseAudio.cpp.
// A fake SDL HID layer captures every report the sender thread writes; the test then checks
// layout, counters and CRC, and decodes the Opus frames with a real libopus decoder.
//
// build (from the repo root):
//   g++ -O2 -std=c++17 -Isrc/extras tools/bt-speaker-test/bt_speaker_test.cpp src/extras/DualSenseAudio.cpp -ldl -lpthread -o bt_speaker_test
// run:   ./bt_speaker_test [one]           (one = one frame per report, 0x36)
//        REVC_OPUS_LIB=/path/libopus.so.0 picks the encoder library

#include "DualSenseAudio.h"
#include <dlfcn.h>
// decoder from the same library the code under test loads (two libopus copies in one
// process would bind each other's internals)
typedef void *(*PFN_dec_create)(int, int, int *);
typedef int (*PFN_dec_float)(void *, const unsigned char *, int, float *, int, int);
typedef void (*PFN_dec_destroy)(void *);
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <mutex>
#include <vector>
#include <thread>
#include <chrono>

using namespace DualSenseFX;

// ---- fake SDL ----
struct HidInfo3
{
	char *path;
	unsigned short vendor_id, product_id;
	wchar_t *serial_number;
	unsigned short release_number;
	wchar_t *manufacturer_string, *product_string;
	unsigned short usage_page, usage;
	int interface_number, interface_class, interface_subclass, interface_protocol;
	int bus_type;
	HidInfo3 *next;
};
static HidInfo3 gDev;
static std::mutex gLock;
static std::vector<std::vector<uint8_t>> gReports;

static int hid_init() { return 0; }
static HidInfo3 *hid_enumerate(unsigned short, unsigned short)
{
	gDev.path = (char *)"fake-bt";
	gDev.vendor_id = 0x054C;
	gDev.product_id = 0x0CE6;
	gDev.serial_number = (wchar_t *)L"a0:5a:5c:00:00:01";
	gDev.bus_type = 2;
	return &gDev;
}
static void hid_free(HidInfo3 *) {}
static void *hid_open(const char *) { return (void *)1; }
static int hid_write(void *, const unsigned char *d, size_t n)
{
	std::lock_guard<std::mutex> l(gLock);
	gReports.emplace_back(d, d + n);
	return (int)n;
}
static void hid_close(void *) {}

namespace DualSenseFX { namespace detail {
void *SdlSym(const char *n)
{
	if(!strcmp(n, "SDL_hid_init")) return (void *)hid_init;
	if(!strcmp(n, "SDL_hid_enumerate")) return (void *)hid_enumerate;
	if(!strcmp(n, "SDL_hid_free_enumeration")) return (void *)hid_free;
	if(!strcmp(n, "SDL_hid_open_path")) return (void *)hid_open;
	if(!strcmp(n, "SDL_hid_write")) return (void *)hid_write;
	if(!strcmp(n, "SDL_hid_close")) return (void *)hid_close;
	return nullptr;
}
int SdlMajor() { return 3; }
void SdlSetHint(const char *, const char *) {}
const char *SdlError() { return "fake"; }
void *LibOpen(const char *n) { return dlopen(n, RTLD_NOW | RTLD_LOCAL); }
void *LibSym(void *l, const char *n) { return dlsym(l, n); }
void LibClose(void *l) { dlclose(l); }
}}

// ---- checks ----
static uint32_t Crc(const uint8_t *d, int n)
{
	uint32_t c = 0xFFFFFFFFu;
	auto step = [&](uint8_t b) { c ^= b; for(int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); };
	step(0xA2);
	for(int i = 0; i < n; i++) step(d[i]);
	return ~c;
}
static int gFail = 0;
#define CHECK(c, ...) do { if(!(c)) { if(gFail++ < 12) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } } while(0)

// Goertzel power at frequency f (samples at rate fs)
static double Tone(const std::vector<float> &x, size_t a, size_t b, double f, double fs)
{
	double w = 2 * M_PI * f / fs, c = 2 * cos(w), s1 = 0, s2 = 0;
	for(size_t i = a; i < b; i++) { double s = x[i] + c * s1 - s2; s2 = s1; s1 = s; }
	double p = s1 * s1 + s2 * s2 - c * s1 * s2;
	return sqrt(p) * 2 / (b - a);
}

int main(int argc, char **argv)
{
	bool one = argc > 1 && !strcmp(argv[1], "one");
	Audio::SetBluetoothTwoFrames(!one);
	Audio::SetBluetoothSpeaker(true, false);
	Audio::SetVolume(1.0f);
	Audio::SetSpeakerVolume(1.0f);
	if(!Audio::TryOpenBluetooth("a0:5a:5c:00:00:01")) { printf("FAIL: TryOpenBluetooth\n"); return 1; }
	std::this_thread::sleep_for(std::chrono::milliseconds(120));
	printf("BluetoothSpeakerReady: %d\n", (int)Audio::BluetoothSpeakerReady());

	// 1.5 s of a 1 kHz tone at 0.5, fed as a 32 kHz stream (like the game's MOB_xx files)
	static int owner;
	uint32_t gen = Audio::SpeakerBegin(&owner);
	const int r = 32000, n = r * 3 / 2;
	std::vector<int16_t> pcm(n);
	for(int i = 0; i < n; i++) pcm[i] = (int16_t)lrint(16384.0 * sin(2 * M_PI * 1000.0 * i / r));
	for(int i = 0; i < n; i += 1024)   // in chunks, as the game's stream thread does
		Audio::SpeakerFeed(&owner, gen, pcm.data() + i, pcm.data() + i, n - i < 1024 ? n - i : 1024, r);
	Audio::SpeakerPlay(&owner, true);
	std::this_thread::sleep_for(std::chrono::milliseconds(1800));
	Audio::SpeakerEnd(&owner);
	// switch the speaker off: reports must go back to 0x32
	Audio::SetBluetoothSpeaker(false, false);
	printf("BluetoothSpeakerReady after off: %d\n", (int)Audio::BluetoothSpeakerReady());
	std::this_thread::sleep_for(std::chrono::milliseconds(150));
	Audio::Close();

	std::vector<std::vector<uint8_t>> reps;
	{ std::lock_guard<std::mutex> l(gLock); reps = gReports; }
	printf("reports: %zu\n", reps.size());

	int err;
	const char *libName = getenv("REVC_OPUS_LIB") ? getenv("REVC_OPUS_LIB") : "libopus.so.0";
	void *ol = dlopen(libName, RTLD_NOW | RTLD_LOCAL);
	PFN_dec_create opus_decoder_create = (PFN_dec_create)dlsym(ol, "opus_decoder_create");
	PFN_dec_float opus_decode_float = (PFN_dec_float)dlsym(ol, "opus_decode_float");
	PFN_dec_destroy opus_decoder_destroy = (PFN_dec_destroy)dlsym(ol, "opus_decoder_destroy");
	void *dec = opus_decoder_create(48000, 2, &err);
	std::vector<float> out;   // decoded left channel, 48 kHz as the decoder sees it
	int n32 = 0, nSpk = 0, toc = -1, prevCounter = -1, frames = one ? 1 : 2;
	int lastSpk = -1, firstOff = -1;
	for(size_t i = 0; i < reps.size(); i++) {
		const std::vector<uint8_t> &p = reps[i];
		int len = (int)p.size();
		uint32_t c = Crc(p.data(), len - 4);
		uint32_t have = p[len - 4] | p[len - 3] << 8 | p[len - 2] << 16 | (uint32_t)p[len - 1] << 24;
		CHECK(c == have, "report %zu: CRC %08x, stored %08x", i, c, have);
		CHECK((p[1] >> 4) == (int)(i & 15) && (p[1] & 15) == 0, "report %zu: seq byte %02x", i, p[1]);
		int counter;
		if(p[0] == 0x32) {
			n32++;
			if(lastSpk >= 0 && firstOff < 0) firstOff = (int)i;
			CHECK(len == 142, "0x32 len %d", len);
			CHECK(p[2] == 0x91 && p[3] == 4 && p[4] == 0x66 && p[5] == 48 && p[6] == 48, "0x32 header");
			CHECK(p[8] == (0x92 | (frames == 2 ? 0x40 : 0)) && p[9] == 64, "0x32 haptics header %02x %02x", p[8], p[9]);
			counter = p[7];
		} else if(p[0] == 0x39 || p[0] == 0x36) {
			nSpk++;
			lastSpk = (int)i;
			CHECK(firstOff < 0, "speaker report after the speaker was switched off");
			const uint8_t *opus[2];
			if(p[0] == 0x39) {
				CHECK(!one, "0x39 in one-frame mode");
				CHECK(len == 547, "0x39 len %d", len);
				CHECK(p[2] == 0x91 && p[3] == 6 && p[4] == 0x7E, "0x39 0x11 header");
				CHECK(p[5] == 48 && p[6] == 48 && p[7] == 48 && p[8] == 48, "0x39 buffer lengths");
				CHECK(p[10] == 0xD2 && p[11] == 64, "0x39 haptics header %02x %02x", p[10], p[11]);
				CHECK(p[140] == 0xD3 && p[141] == 200, "0x39 speaker header %02x %02x", p[140], p[141]);
				for(int k = 542; k < 543; k++) CHECK(p[k] == 0, "0x39 padding byte %d", k);
				counter = (p[9] - 2) & 0xFF;   // DS5Dongle: after adding this report
				opus[0] = &p[142]; opus[1] = &p[342];
			} else {
				CHECK(one, "0x36 in two-frame mode");
				CHECK(len == 398, "0x36 len %d", len);
				CHECK(p[2] == 0x91 && p[3] == 7 && p[4] == 0xFE, "0x36 0x11 header");
				for(int k = 5; k <= 9; k++) CHECK(p[k] == 48, "0x36 buffer length byte %d", k);
				CHECK(p[11] == 0x92 && p[12] == 64, "0x36 haptics header");
				CHECK(p[77] == 0x93 && p[78] == 200, "0x36 speaker header %02x %02x", p[77], p[78]);
				for(int k = 279; k < 394; k++) CHECK(p[k] == 0, "0x36 padding byte %d", k);
				counter = p[10];
				opus[0] = &p[79]; opus[1] = nullptr;
			}
			for(int f = 0; f < frames; f++) {
				if(toc < 0) toc = opus[f][0];
				CHECK(opus[f][0] == toc, "TOC changed %02x -> %02x", toc, opus[f][0]);
				float pcmOut[480 * 2];
				int got = opus_decode_float(dec, opus[f], 200, pcmOut, 480, 0);
				CHECK(got == 480, "decode returned %d", got);
				for(int k = 0; k < got; k++) out.push_back(pcmOut[2 * k]);
			}
		} else {
			CHECK(0, "unexpected report id %02x", p[0]);
			continue;
		}
		if(prevCounter >= 0) CHECK(counter == ((prevCounter + frames) & 0xFF), "report %zu: counter %d after %d", i, counter, prevCounter);
		prevCounter = counter;
	}
	printf("0x32 reports: %d, speaker reports: %d, first 0x32 after off: %d\n", n32, nSpk, firstOff);
	CHECK(nSpk > 0, "no speaker reports");
	CHECK(firstOff > 0, "never went back to 0x32");
	if(toc >= 0) {
		int cfg = toc >> 3;
		printf("Opus TOC %02x: config %d (%s), %s, code %d\n", toc, cfg,
		       cfg >= 28 ? "CELT fullband 10 ms" : cfg >= 16 ? "CELT" : "SILK/hybrid", (toc & 4) ? "stereo" : "mono", toc & 3);
		CHECK(cfg == 30 && (toc & 4), "TOC is not CELT FB 10 ms stereo");
	}

	// tone: input 1000 Hz real time. Squeezed 512 -> 480 it reads as 1066.7 Hz at 48 kHz,
	// which the pad plays (one frame per 10.67 ms) as 1000 Hz again.
	size_t a = out.size() * 3 / 10, b = out.size() * 6 / 10;
	{
		double first = -1, last = -1; int cross = 0;
		for(size_t i = a + 1; i < b; i++) if(out[i - 1] < 0 && out[i] >= 0) {
			double t = i - 1 + out[i - 1] / (out[i - 1] - out[i]);
			if(first < 0) first = t; last = t; cross++;
		}
		printf("measured tone: %.2f Hz at 48 kHz decoder rate\n", (cross - 1) * 48000.0 / (last - first));
	}
	double want = 1000.0 * 512 / 480;
	double amp = Tone(out, a, b, want, 48000), off1 = Tone(out, a, b, 1000.0, 48000), off2 = Tone(out, a, b, 2 * want, 48000);
	double rmsAll = 0;
	for(size_t i = a; i < b; i++) rmsAll += out[i] * out[i];
	rmsAll = sqrt(rmsAll / (b - a));
	double resid = sqrt(fmax(rmsAll * rmsAll - amp * amp / 2, 0));
	printf("decoded tone: %.4f at %.1f Hz (expect ~0.5 after the soft clip: %.4f), at 1000 Hz %.4f, 2nd harmonic %.4f\n",
	       amp, want, 0.5 - 0.125 / 6.75, off1, off2);
	printf("decoded rms %.4f, residual (noise + distortion) %.5f = %.1f dB below the tone\n", rmsAll, resid, 20 * log10(amp / sqrt(2) / resid));
	CHECK(fabs(amp - (0.5 - 0.125 / 6.75)) < 0.03, "tone level");
	CHECK(20 * log10(amp / sqrt(2) / resid) > 30, "tone too noisy");
	// silence at the end (after SpeakerEnd) must decode as silence
	double tail = 0;
	for(size_t i = out.size() - 960; i < out.size(); i++) tail = fmax(tail, fabs(out[i]));
	printf("peak in the last 20 ms of speaker audio: %.5f\n", tail);
	CHECK(tail < 0.01, "not silent after the call");
	opus_decoder_destroy(dec);
	printf(gFail ? "%d FAILED checks\n" : "all checks passed\n", gFail);
	return gFail ? 1 : 0;
}
