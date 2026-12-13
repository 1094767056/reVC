/*
 * ds5bt-probe: can we drive DualSense HD haptics over Bluetooth from a normal program?
 *
 * Opens the controller through SDL3 the way reVC does (so SDL's driver switches it to its
 * full Bluetooth mode), then opens the same controller a second time through SDL's HID API
 * and sends Bluetooth haptics reports (ID 0x32) with test buzzes:
 *   left 200 Hz, right 200 Hz, a sweep on both, knocks, and a quiet buzz, with pauses between
 *   (the console says what is playing).
 *
 * Bluetooth haptics format (after SAxense by Sdore/egormanga, MPL-2.0, 2025):
 *   report 0x32, 142 bytes on the wire: id, tag/seq, sub-packets, zero padding, CRC-32
 *   sub-packet header: id (6 bits) | unknown (1 bit) | "sized" (1 bit), then a length byte
 *   0x11, 4 bytes: { 0x66, 48, 48, counter }  (flags, audio buffer length twice, frame counter)
 *   0x12, 64 bytes: haptics samples, SIGNED 8-bit, stereo interleaved, 3000 Hz (32 frames)
 *   (layout from DS5Dongle by awalol; the first version used SAxense's unsigned samples, which
 *   the pad reads as signed: harsh)
 *   one report every 64 / (3000 * 2) s = 10.667 ms
 *   CRC-32 (reflected, 0xEDB88320) over the byte 0xA2 followed by bytes 0..137, little endian at 138
 *
 * Build:  macOS:  cc ds5bt-probe.c -o ds5bt-probe -I"$(brew --prefix sdl3)/include" -L"$(brew --prefix sdl3)/lib" -lSDL3
 *         Linux:  cc ds5bt-probe.c -o ds5bt-probe $(pkg-config --cflags --libs sdl3) -lm
 * Run:    ./ds5bt-probe                (controller on Bluetooth)
 *         ./ds5bt-probe --no-gamepad   (don't open it through SDL's gamepad driver first)
 *         ./ds5bt-probe --seq          (also count the sequence nibble in byte 1)
 */
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define REPORT_ID 0x32
#define REPORT_LEN 142           /* bytes on the wire, including the report ID */
#define CRC_AT (REPORT_LEN - 4)
#define RATE 3000
#define FRAMES 32                /* stereo frames per report: 64 bytes */
#define SONY 0x054C

static uint32_t
crc32_ds(const uint8_t *data, size_t len)
{
	uint32_t crc = 0xFFFFFFFFu;
	uint8_t seed = 0xA2;          /* "output report" seed byte comes first */
	for(size_t i = 0; i <= len; i++) {
		crc ^= i == 0 ? seed : data[i - 1];
		for(int b = 0; b < 8; b++)
			crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}

/* the test program: one phase per entry, played in order */
struct phase { const char *name; double secs; int left, right; double hz, hz2, amp; int knocks; };
static const struct phase phases[] = {
	{ "LEFT grip only, 200 Hz",            2.0, 1, 0, 200, 200, 1.0, 0 },
	{ "(pause)",                           1.0, 0, 0,   0,   0, 0.0, 0 },
	{ "RIGHT grip only, 200 Hz",           2.0, 0, 1, 200, 200, 1.0, 0 },
	{ "(pause)",                           1.0, 0, 0,   0,   0, 0.0, 0 },
	{ "BOTH, sweep 40 -> 400 Hz",          3.0, 1, 1,  40, 400, 0.9, 0 },
	{ "(pause)",                           1.0, 0, 0,   0,   0, 0.0, 0 },
	{ "BOTH, 4 knocks",                    1.0, 1, 1, 160, 160, 1.0, 4 },
	{ "(pause)",                           1.0, 0, 0,   0,   0, 0.0, 0 },
	{ "BOTH, quiet 200 Hz (25 %)",         2.0, 1, 1, 200, 200, 0.25, 0 },
};
#define NPHASES (int)(sizeof(phases) / sizeof(phases[0]))

static double
total_secs(void)
{
	double t = 0;
	for(int i = 0; i < NPHASES; i++) t += phases[i].secs;
	return t;
}

/* left/right in -1..1 at time t; *which = phase index */
static void
test_signal(double t, float *l, float *r, int *which)
{
	*l = *r = 0.0f;
	double start = 0;
	for(int i = 0; i < NPHASES; i++) {
		const struct phase *p = &phases[i];
		if(t < start + p->secs) {
			double u = t - start, v = 0;
			*which = i;
			if(p->amp <= 0) return;
			if(p->hz2 != p->hz)   /* log sweep */
				v = sin(2.0 * M_PI * p->hz * p->secs / log(p->hz2 / p->hz) * (pow(p->hz2 / p->hz, u / p->secs) - 1.0));
			else
				v = sin(2.0 * M_PI * p->hz * u);
			if(p->knocks && fmod(u, p->secs / p->knocks) > 0.06) v = 0;
			v *= p->amp;
			if(p->left) *l = (float)v;
			if(p->right) *r = (float)v;
			return;
		}
		start += p->secs;
	}
	*which = NPHASES;
}

int
main(int argc, char **argv)
{
	int openGamepad = 1, countSeq = 0;
	for(int i = 1; i < argc; i++) {
		if(!strcmp(argv[i], "--no-gamepad")) openGamepad = 0;
		else if(!strcmp(argv[i], "--seq")) countSeq = 1;
	}
	SDL_SetHint("SDL_JOYSTICK_HIDAPI_PS5_RUMBLE", "1");   /* same as reVC: full mode for effects */
	if(!SDL_Init(openGamepad ? SDL_INIT_GAMEPAD : 0)) { printf("SDL_Init: %s\n", SDL_GetError()); return 1; }
	printf("SDL %d.%d.%d\n", SDL_VERSIONNUM_MAJOR(SDL_GetVersion()), SDL_VERSIONNUM_MINOR(SDL_GetVersion()), SDL_VERSIONNUM_MICRO(SDL_GetVersion()));

	SDL_Gamepad *pad = NULL;
	if(openGamepad) {
		int n = 0;
		SDL_JoystickID *ids = SDL_GetGamepads(&n);
		for(int i = 0; i < n && !pad; i++)
			if(SDL_GetGamepadTypeForID(ids[i]) == SDL_GAMEPAD_TYPE_PS5) pad = SDL_OpenGamepad(ids[i]);
		SDL_free(ids);
		if(!pad) { printf("no PS5 controller found through SDL (connected? paired?)\n"); return 1; }
		SDL_JoystickConnectionState cs = SDL_GetGamepadConnectionState(pad);
		printf("gamepad: \"%s\", %s\n", SDL_GetGamepadName(pad),
		       cs == SDL_JOYSTICK_CONNECTION_WIRELESS ? "Bluetooth" : cs == SDL_JOYSTICK_CONNECTION_WIRED ? "USB (this test is for Bluetooth)" : "unknown connection");
		SDL_SetGamepadLED(pad, 0, 80, 255);   /* blue: SDL can talk to it */
		SDL_Delay(300);
	}

	if(SDL_hid_init() != 0) { printf("SDL_hid_init: %s\n", SDL_GetError()); return 1; }
	SDL_hid_device_info *list = SDL_hid_enumerate(SONY, 0), *bt = NULL;
	for(SDL_hid_device_info *d = list; d; d = d->next) {
		if(d->product_id != 0x0CE6 && d->product_id != 0x0DF2) continue;   /* DualSense, DualSense Edge */
		printf("HID: %04x:%04x bus %s, interface %d, path %s\n", d->vendor_id, d->product_id,
		       d->bus_type == SDL_HID_API_BUS_BLUETOOTH ? "Bluetooth" : d->bus_type == SDL_HID_API_BUS_USB ? "USB" : "?",
		       d->interface_number, d->path);
		if(d->bus_type == SDL_HID_API_BUS_BLUETOOTH && !bt) bt = d;
	}
	if(!bt) { printf("no DualSense on Bluetooth in the HID list\n"); return 1; }
	SDL_hid_device *dev = SDL_hid_open_path(bt->path);
	if(!dev) { printf("SDL_hid_open_path failed: %s\n  (the gamepad driver may hold it exclusively: try --no-gamepad)\n", SDL_GetError()); return 1; }
	printf("opened a second handle: OK. Sending haptics for %.0f s:\n", total_secs());

	uint8_t rep[REPORT_LEN];
	uint8_t counter = 0, seq = 0;
	const Uint64 period = 1000000000ull * FRAMES / RATE;   /* 10.667 ms */
	Uint64 next = SDL_GetTicksNS();
	int sent = 0, failed = 0, shown = -1;
	for(int k = 0; k < (int)(total_secs() * RATE / FRAMES); k++) {
		memset(rep, 0, sizeof(rep));
		rep[0] = REPORT_ID;
		rep[1] = countSeq ? (uint8_t)(seq << 4) : 0;          /* tag 0 (low nibble), seq (high nibble) */
		rep[2] = 0x11 | 0x80; rep[3] = 4;                     /* packet 0x11, sized, 4 bytes */
		rep[4] = 0x66; rep[5] = 48; rep[6] = 48; rep[7] = counter;
		rep[8] = 0x12 | 0x80; rep[9] = 64;                    /* packet 0x12, sized, 64 bytes */
		for(int f = 0; f < FRAMES; f++) {
			float l, r;
			int which = 0;
			test_signal((double)(k * FRAMES + f) / RATE, &l, &r, &which);
			if(f == 0 && which != shown && which < NPHASES) {
				shown = which;
				printf("  now: %s\n", phases[which].name);
				fflush(stdout);
			}
			rep[10 + 2 * f] = (uint8_t)(int8_t)SDL_clamp((int)lrintf(127.0f * l), -128, 127);
			rep[11 + 2 * f] = (uint8_t)(int8_t)SDL_clamp((int)lrintf(127.0f * r), -128, 127);
		}
		uint32_t crc = crc32_ds(rep, CRC_AT);
		rep[CRC_AT] = crc & 0xFF; rep[CRC_AT + 1] = (crc >> 8) & 0xFF;
		rep[CRC_AT + 2] = (crc >> 16) & 0xFF; rep[CRC_AT + 3] = crc >> 24;

		int w = SDL_hid_write(dev, rep, sizeof(rep));
		if(w < 0) { if(failed++ < 3) printf("write failed: %s\n", SDL_GetError()); }
		else sent++;
		counter++;
		seq = (seq + 1) & 0x0F;
		next += period;
		Uint64 now = SDL_GetTicksNS();
		if(next > now) SDL_DelayPrecise(next - now);
	}
	printf("done: %d reports sent, %d failed\n", sent, failed);
	if(pad) SDL_SetGamepadLED(pad, 0, 255, 0);   /* green: finished */
	SDL_Delay(200);
	SDL_hid_close(dev);
	SDL_hid_free_enumeration(list);
	SDL_hid_exit();
	if(pad) SDL_CloseGamepad(pad);
	SDL_Quit();
	return 0;
}
