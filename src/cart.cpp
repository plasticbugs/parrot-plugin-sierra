// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// Sierra: Sierra's AGI and SCI adventure games on the ColecoVision. Pick a
// game's VOL.0 (AGI) or RESOURCE.MAP (SCI) in the menu and press A: the
// cart runs ScummVM's AGI or SCI engine (vendor/frank-quest), and sends the
// console what it shows and plays.
//
//   core 1  serves the frame kernel, a list a TV frame (cvframes.c)
//   core 0  the engine, on a stack of its own; every call it makes to the
//           OSystem below also serves the console (service(): the next
//           list each TV frame, the controllers, the engine's timers)
//
// The picture is screen.c's (the 320 x 200 picture at 3/4 across, in the
// console's bitmap mode), the music psg.c's and sound.cpp's, the files
// cardfs.c's and the saves saves.cpp's. The engine runs from flash (XIP),
// its heap is the PSRAM (heap.c).
//
// The controller (README.md has the table): the stick walks (AGI and the
// SCI games you type into) or moves the pointer (the SCI games you click
// in); 0 swaps the two. Walking, left fire is Enter and right fire Esc;
// with the pointer they're the mouse's buttons. 1 Esc, 2 Tab (what you
// carry), 3 sound on and off, 5 Enter, 7 save, 8 the last command again,
// 9 restore, # F1. * opens the letter picker over the top rows: the stick
// picks a letter or a word, left fire types it, right fire is Enter, #
// rubs out, * closes it. A USB keyboard and mouse work as on a PC.
#ifdef __clang__
// ScummVM's headers: the simulator includes them as ours, not as a system's
#pragma clang diagnostic ignored "-Wreorder-ctor"
#pragma clang diagnostic ignored "-Wundefined-var-template"
#endif
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "pico/stdlib.h"
#include "hardware/watchdog.h"

// The SDK's headers check sizes with C11's _Static_assert. Newlib's and
// the Mac's headers give C++ the same name; glibc's don't (the console's
// model and the simulator, on Linux).
#ifndef _Static_assert
#define _Static_assert static_assert
#endif

extern "C" {
#include "cvdiag.h"
#include "cvframes.h"
#include "cvinput.h"
#include "cvpsram.h"
#include "cvsd.h"
#include "cvusb.h"
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#include "cvxip.h"
#endif
#include "gbkernel.h"
#include "handoff.h"
#include "cardfs.h"
#include "frank_quest_fs.h"
#include "heap.h"
#include "chip.h"
#include "screen.h"
}
#include "saves.h"
#include "sound.h"
#include "speechdac.h"
#include "testhooks.h"

#include "common/scummsys.h"
#include "common/system.h"
#include "common/events.h"
#include "common/config-manager.h"
#include "common/fs.h"
#include "common/archive.h"
#include "common/textconsole.h"
#include "graphics/surface.h"
#include "graphics/palette.h"
#include "backends/events/default/default-events.h"
#include "backends/timer/default/default-timer.h"
#include "backends/fs/rp2350/rp2350-fs-factory.h"
#include "audio/mixer_intern.h"
#include "base/plugins.h"
#include "engines/engine.h"
#include "engines/metaengine.h"
#include "agi/agi.h"
#include "sci/sci.h"
#include "sci/engine/kernel.h"
#include "sci/engine/selector.h"
#include "sci/engine/state.h"
#include "sci/graphics/ports.h"

#define WATCHDOG_MS  8000           // a hang reboots into the menu
#define MIX_RATE     8000           // the mixer runs (a digital effect's end is the game's to wait for); its output isn't heard
#define STACK_BYTES  (96 * 1024)    // the engine's; the menu note's "s..K" says how deep it went
#define STACK_GUARD  1024           // MSPLIM this far above its bottom: an overflow faults (cvdiag.h)
#define QUEUE        48             // events waiting for the engine
#define NOTE_US      2000000        // the menu's note, should RESET come, this often
#define MOUSE_SCALE  128            // a USB mouse's count: this many 256ths of a pixel
#define REPEAT_US    300000         // the picker: a direction held repeats after this
#define REPEAT_EVERY 90000          // and every this
#define TICK60_US    16667          // AGI's sound: 60 a second

enum { C_TRANS, C_BLACK, C_MGREEN, C_LGREEN, C_DBLUE, C_LBLUE, C_DRED, C_CYAN, C_MRED, C_LRED, C_DYELLOW, C_LYELLOW,
       C_DGREEN, C_MAGENTA, C_GRAY, C_WHITE };

// ---- the console: a list each TV frame -------------------------------------------------

static uint8_t list[CVF_LIST_MAX];
static size_t list_len;
static bool list_pending;
static uint32_t seen_frames;
static bool in_service;
static char note[33], game_name[29];
static int engine_kind;                 // 0 none yet, 1 AGI, 2 SCI

static void publish(void) {
	if (list_pending && cvf_publish(list, list_len)) list_pending = false;
}

// ---- the digital sound (a computer has the music): the mixer's output as
// samples on the PSG, three tones parked as a DAC (speechdac.h, from the
// SCUMM plugin), in lists that run back to back (screen.c) while it plays
#define SPEECH_LEAD_MS 200              // the DAC this far behind the mixer: the engine may keep core 0 a while
static bool midi_on;                    // a computer on the USB port: the music is its, the PSG the samples'
static sdac_t dac;
static uint8_t pcm_bytes[SCR_PCM_N * SDAC_MAX_B];
static bool last_pcm;                   // the last list had samples
static uint32_t pcm_lists, late_pcm;
static uint32_t mix_rate = 8000;        // the mixer's (11,025 with a computer: the samples are heard)
static uint64_t mix_start, mix_made;
static uint32_t mix_owed(void) {
	if (!mix_start) return 0;
	const uint64_t due = (time_us_64() - mix_start) * mix_rate / 1000000;
	return due > mix_made ? (uint32_t)MIN<uint64_t>(due - mix_made, 1u << 20) : 0;
}

// core 0's own code in what tick() touches (the list, the picture, the
// samples): tick() leaves them alone meanwhile
static volatile int busy_lists;
struct ListsBusy {
	ListsBusy() { busy_lists = busy_lists + 1; __asm volatile("" ::: "memory"); }
	~ListsBusy() { __asm volatile("" ::: "memory"); busy_lists = busy_lists - 1; }
};

static void count_late(uint32_t f) {
	if (last_pcm && seen_frames && f - seen_frames > 1) {   // the console ran the last list again: its samples twice
		late_pcm += f - seen_frames - 1;
		sdac_late(&dac, (int)(f - seen_frames - 1));
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
		if (getenv("SIERRA_TRACE_LATE")) fprintf(stderr, "late %u at %u ms (busy %d, pending %d)\n", f - seen_frames - 1, time_us_32() / 1000, busy_lists, list_pending);
#endif
	}
	seen_frames = f;
}

static void build_list(void) {
	if (midi_on && sdac_list(&dac, pcm_bytes, mix_owed())) {
		list_len = screen_list_pcm(pcm_bytes, dac.tones, list);
		last_pcm = true;
		pcm_lists++;
	} else {
		uint8_t psg[CHIP_MAX_BYTES];
		const int n = chip_bytes(psg);
		// after samples, a short list: the console back in step with the frame
		list_len = last_pcm ? screen_list_quiet(psg, n, list) : screen_list(psg, n, list);
		last_pcm = false;
	}
	list_pending = true;
}

// the console's part: the next list when a TV frame has begun
static bool frame_step(void) {
	ListsBusy lb;
	const uint32_t t = time_us_32();
	cvf_task(t);                        // RESET: back to the menu (doesn't return)
	watchdog_update();
	if (!midi_on) cvusb_task();         // (with a computer on the port, the tick's)
	publish();
	if (list_pending) return false;
	const uint32_t f = cvf_frames();
	if (f == seen_frames) return false;
	count_late(f);
	build_list();
	publish();
	return true;
}

// With a computer on the USB port, every TICK_US from a timer's interrupt:
// the MIDI that's due, and all of the USB's work (cartsound_midi_task()).
//
// While samples play, every TICK_US from a timer's interrupt: a list the
// engine hasn't come to TICK_LATE_US after the last began gets built here,
// from the samples the mixer made ahead (SPEECH_LEAD_MS), as the SCUMM
// plugin does. Not while core 0's own code is in the lists (busy_lists).
#define TICK_US      1000
#define TICK_LATE_US 5000
static repeating_timer_t tick_timer;
static uint32_t tick_lists;             // lists the timer built
static bool tick(repeating_timer_t *) {
	static uint32_t f_seen, t_seen;
	if (midi_on) cartsound_midi_task(time_us_32());
	if (!last_pcm || busy_lists) return true;
	publish();
	if (list_pending) return true;
	const uint32_t f = cvf_frames(), t = time_us_32();
	if (f == seen_frames) return true;
	if (f != f_seen) {
		f_seen = f;
		t_seen = t;
		return true;
	}
	if (t - t_seen < TICK_LATE_US) return true;
	count_late(f);
	build_list();
	publish();
	tick_lists++;
	return true;
}

static void serve_for(uint32_t us) {
	const uint32_t t0 = time_us_32();
	while (!us || time_us_32() - t0 < us) frame_step();
}

// before each sector the card reads (cardfs.c): the console's frames go on
extern "C" void cardfs_wait(void) {
	static bool busy;
	if (busy || in_service) return;
	busy = true;
	frame_step();
	busy = false;
}

// ---- messages before (or instead of) the game ------------------------------------------

static void centre(int row, const char *s, uint8_t fg) {
	char b[33];
	snprintf(b, sizeof b, "%s", s);
	const int n = (int)strlen(b);
	screen_print((32 - n) / 2, row, b, fg, C_BLACK);
}

static void message(const char *head, const char *l1, const char *l2) {
	screen_text_mode(true);
	screen_cls(C_BLACK);
	centre(5, "SIERRA", C_LYELLOW);
	if (game_name[0]) centre(8, game_name, C_WHITE);
	if (head) centre(12, head, C_LYELLOW);
	if (l1) centre(14, l1, C_GRAY);
	if (l2) centre(15, l2, C_GRAY);
	centre(21, "RESET: BACK TO THE MENU", C_DBLUE);
}

static void __attribute__((noreturn)) fail(const char *why, const char *more, const char *menu_note) {
	chip_mute(true);
	screen_pointer(0, 0, false);
	screen_overlay_off();
	message("IT CAN'T RUN", why, more);
	if (menu_note) cvf_note(menu_note);
	serve_for(0);
	for (;;) tight_loop_contents();
}

// ---- a USB keyboard's keys as ScummVM's -----------------------------------------------

static bool hid_key(uint8_t u, bool shift, Common::KeyCode *kc, uint16 *ascii) {
	static const char punct[] = "-=[]\\#;'`,./", punct_sh[] = "_+{}|~:\"~<>?";
	*ascii = 0;
	if (u >= 0x04 && u <= 0x1D) {
		*kc = (Common::KeyCode)(Common::KEYCODE_a + (u - 0x04));
		*ascii = (uint16)((shift ? 'A' : 'a') + (u - 0x04));
	} else if (u >= 0x1E && u <= 0x27) {
		static const char sh[] = "!@#$%^&*()";
		const int d = u == 0x27 ? 0 : u - 0x1D;
		*kc = (Common::KeyCode)(Common::KEYCODE_0 + d);
		*ascii = (uint16)(shift ? sh[u - 0x1E] : '0' + d);
	} else if (u >= 0x2D && u <= 0x38) {
		const char c = punct[u - 0x2D];
		*kc = (Common::KeyCode)c;
		*ascii = (uint16)(shift ? punct_sh[u - 0x2D] : c);
	} else if (u >= 0x3A && u <= 0x45) {
		*kc = (Common::KeyCode)(Common::KEYCODE_F1 + (u - 0x3A));
		*ascii = (uint16)(Common::ASCII_F1 + (u - 0x3A));
	} else if (u >= 0x59 && u <= 0x61) {    // the number pad's 1-9: the walking keys
		*kc = (Common::KeyCode)(Common::KEYCODE_KP1 + (u - 0x59));
	} else {
		switch (u) {
		case 0x28: case 0x58: *kc = Common::KEYCODE_RETURN; *ascii = Common::ASCII_RETURN; break;
		case 0x29: *kc = Common::KEYCODE_ESCAPE; *ascii = Common::ASCII_ESCAPE; break;
		case 0x2A: *kc = Common::KEYCODE_BACKSPACE; *ascii = Common::ASCII_BACKSPACE; break;
		case 0x2B: *kc = Common::KEYCODE_TAB; *ascii = Common::ASCII_TAB; break;
		case 0x2C: *kc = Common::KEYCODE_SPACE; *ascii = ' '; break;
		case 0x4A: *kc = Common::KEYCODE_HOME; break;
		case 0x4B: *kc = Common::KEYCODE_PAGEUP; break;
		case 0x4C: *kc = Common::KEYCODE_DELETE; break;
		case 0x4D: *kc = Common::KEYCODE_END; break;
		case 0x4E: *kc = Common::KEYCODE_PAGEDOWN; break;
		case 0x4F: *kc = Common::KEYCODE_RIGHT; break;
		case 0x50: *kc = Common::KEYCODE_LEFT; break;
		case 0x51: *kc = Common::KEYCODE_DOWN; break;
		case 0x52: *kc = Common::KEYCODE_UP; break;
		case 0x62: *kc = Common::KEYCODE_KP0; break;
		default: return false;
		}
	}
	return true;
}

// ---- the letter picker (keypad *) ------------------------------------------------------

static const char PICK_LETTERS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ ,.?'";
static const char *const PICK_WORDS[] = {
	"LOOK", "LOOK AT", "GET", "TAKE", "OPEN", "CLOSE", "TALK TO", "ASK ABOUT", "GIVE", "SHOW", "USE", "PUSH", "PULL",
	"READ", "WEAR", "EAT", "DRINK", "CLIMB", "SWIM", "JUMP", "THROW", "UNLOCK", "KILL", "SIT", "STAND", "ENTER",
	"LEAVE", "INVENTORY", "HELP", "SAVE GAME", "RESTORE GAME", "AT", "TO", "WITH", "IN", "ON", "UNDER", "THE",
	"DOOR", "KEY", "ROCK", "TREE", "WATER", "MAN", "WOMAN", "YES", "NO"};
#define PICK_NWORDS ((int)(sizeof PICK_WORDS / sizeof PICK_WORDS[0]))

// ---- the OSystem -----------------------------------------------------------------------

#ifdef SIERRA_PROFILE
// The simulator only (tools/sim.sh --define SIERRA_PROFILE): this computer's
// time in the engine, outside service(), each 5 s of the console's, for an
// estimate of the cart's speed (README, "Speed"); and one picture, its
// palette and the time screen_convert takes, for armcount's calibration.
#include <time.h>
static uint64_t prof_now(void) {
	struct timespec t;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
	return (uint64_t)t.tv_sec * 1000000000u + t.tv_nsec;
}
extern uint32 g_cartCycles;
static uint64_t prof_out, prof_engine, prof_convert, prof_converts;
static void prof_report(uint32_t now) {
	static uint32_t t_last;
	if (!t_last) t_last = now;
	if (now - t_last < 5000000) return;
	static uint32_t cycles_last;
	const double s = (now - t_last) / 1e6;
	fprintf(stderr, "PROF %us %.1f cycles/s engine %.2f ms/s convert %.2f ms/s (%u pictures, %.0f us each)\n",
	        (unsigned)(now / 1000000), (g_cartCycles - cycles_last) / s, prof_engine / 1e6 / s, prof_convert / 1e6 / s,
	        (unsigned)prof_converts, prof_converts ? prof_convert / 1e3 / prof_converts : 0.0);
	prof_engine = prof_convert = prof_converts = 0;
	cycles_last = g_cartCycles;
	t_last = now;
}
#endif

class OSystem_Cart;
static OSystem_Cart *g_cart;

class OSystem_Cart : public OSystem, public Common::EventSource, public PaletteManager {
public:
	OSystem_Cart() { _fsFactory = &RP2350FilesystemFactory::instance(); }

	void initBackend() override {
		_eventManager = new DefaultEventManager(this);
		_timerManager = new DefaultTimerManager();
		mix_rate = midi_on ? 11025 : MIX_RATE;
		if (midi_on) {
			sdac_init(&dac, (int)mix_rate, 3, SPEECH_LEAD_MS);
			dac.list_t = SCR_PCM_PERIOD_T;      // (this plugin's lists)
			dac.step = ((uint64_t)mix_rate * dac.list_t << 32) / (3579545ull * SDAC_N);
		}
		_mixer = new Audio::MixerImpl(this, mix_rate);
		_mixer->setReady(true);
		_savefileManager = cartsaves_create(_saveDir.c_str());
		OSystem::initBackend();
	}
	void setSaveDir(const Common::String &d) { _saveDir = d; }

	Common::SeekableReadStream *createConfigReadStream() override { return 0; }
	Common::WriteStream *createConfigWriteStream() override { return 0; }

	bool hasFeature(Feature f) override { return f == kFeatureCursorPalette; }
	void setFeatureState(Feature f, bool enable) override {
		if (f == kFeatureCursorPalette) _cursorPalOn = enable;
	}
	bool getFeatureState(Feature f) override { return f == kFeatureCursorPalette && _cursorPalOn; }

	const GraphicsMode *getSupportedGraphicsModes() const override {
		static const GraphicsMode modes[] = {{"1x", "Normal", 1}, {0, 0, 0}};
		return modes;
	}
	int getDefaultGraphicsMode() const override { return 1; }
	bool setGraphicsMode(int) override { return true; }
	int getGraphicsMode() const override { return 1; }

	void initSize(uint w, uint h, const Graphics::PixelFormat *) override {
		if (w != SCR_W || h != SCR_H) warning("cart: initSize(%u, %u): only 320 x 200", w, h);
		_surface.resetWithoutOwnership(SCR_W, SCR_H, SCR_W, _screen, Graphics::PixelFormat::createFormatCLUT8());
		memset(_screen, 0, sizeof _screen);
		screen_dirty(0, SCR_H);
	}
	int16 getHeight() override { return SCR_H; }
	int16 getWidth() override { return SCR_W; }
	PaletteManager *getPaletteManager() override { return this; }

	void setPalette(const byte *c, uint start, uint num) override {
		if (start + num > 256) num = 256 - start;
		memcpy(_pal + start * 3, c, num * 3);
		ListsBusy lb;
		screen_palette(c, (int)start, (int)num);
		if (_cursorDirty) remakeCursor();
	}
	void grabPalette(byte *c, uint start, uint num) override {
		if (start + num > 256) num = 256 - start;
		memcpy(c, _pal + start * 3, num * 3);
	}
	void setCursorPalette(const byte *, uint, uint) override { _cursorPalOn = true; }

	void copyRectToScreen(const void *buf, int pitch, int x, int y, int w, int h) override {
		const byte *src = (const byte *)buf;
		if (x < 0) { src -= x; w += x; x = 0; }
		if (y < 0) { src -= y * pitch; h += y; y = 0; }
		if (x + w > SCR_W) w = SCR_W - x;
		if (y + h > SCR_H) h = SCR_H - y;
		if (w <= 0 || h <= 0) return;
		for (int r = 0; r < h; r++) memcpy(_screen + (y + r) * SCR_W + x, src + r * pitch, w);
		screen_dirty(y, y + h);
	}
	Graphics::Surface *lockScreen() override { return &_surface; }
	void unlockScreen() override { screen_dirty(0, SCR_H); }
	void fillScreen(uint32 col) override {
		memset(_screen, (int)col, sizeof _screen);
		screen_dirty(0, SCR_H);
	}
	void setShakePos(int) override {}

	void updateScreen() override {
		if (_firstPicture) {
			_firstPicture = false;
			screen_text_mode(false);
		}
#ifdef SIERRA_PROFILE
		const uint64_t t0 = prof_now();
		screen_dirty(0, SCR_H - 1);         // the whole picture each time: the worst case
		screen_convert(_screen);
		prof_convert += prof_now() - t0;
		prof_converts++;
		const char *dump = getenv("SIERRA_FRAME");
		if (dump && _pictures == (uint32_t)atoi(getenv("SIERRA_FRAME_AT") ? getenv("SIERRA_FRAME_AT") : "300")) {
			FILE *f = fopen(dump, "wb");
			if (f) {
				fwrite(_screen, 1, sizeof _screen, f);
				fwrite(_pal, 1, sizeof _pal, f);
				fclose(f);
			}
		}
#else
		{
			ListsBusy lb;
			screen_convert(_screen);
		}
#endif
		_pictures++;
		service();
	}

	void showOverlay() override {}
	void hideOverlay() override {}
	Graphics::PixelFormat getOverlayFormat() const override { return Graphics::PixelFormat::createFormatCLUT8(); }
	void clearOverlay() override {}
	void grabOverlay(void *, int) override {}
	void copyRectToOverlay(const void *, int, int, int, int, int) override {}
	int16 getOverlayHeight() override { return SCR_H; }
	int16 getOverlayWidth() override { return SCR_W; }

	bool showMouse(bool visible) override {
		const bool prev = _mouseVisible;
		_mouseVisible = visible;
		return prev;
	}
	void warpMouse(int x, int y) override {
		_mx = x << 8;
		_my = y << 8;
		_moved = true;
	}
	void setMouseCursor(const void *buf, uint w, uint h, int hotX, int hotY, uint32 key, bool,
	                    const Graphics::PixelFormat *) override {
		if (w > 16) w = 16;
		if (h > 16) h = 16;
		for (uint y = 0; y < h; y++) memcpy(_cursor + y * w, (const byte *)buf + y * w, w);
		_cw = w; _ch = h; _hotX = hotX; _hotY = hotY; _key = (byte)key;
		remakeCursor();
	}

	uint32 getMillis() override {
		service();
		return (uint32)(time_us_64() / 1000);
	}
	void delayMillis(uint ms) override {
		const uint64_t end = time_us_64() + (uint64_t)ms * 1000;
		do service(); while (time_us_64() < end);
	}
	void getTimeAndDate(TimeDate &t) const override {
		const uint32 s = (uint32)(time_us_64() / 1000000);
		t.tm_sec = s % 60; t.tm_min = s / 60 % 60; t.tm_hour = 12 + s / 3600 % 12;
		t.tm_mday = 1; t.tm_mon = 0; t.tm_year = 126; t.tm_wday = 4;
	}

	MutexRef createMutex() override { return (MutexRef)1; }
	void lockMutex(MutexRef) override {}
	void unlockMutex(MutexRef) override {}
	void deleteMutex(MutexRef) override {}

	Audio::Mixer *getMixer() override { return _mixer; }
	void quit() override { _quit = true; }
	void displayMessageOnOSD(const char *) override {}
	void logMessage(LogMessageType::Type type, const char *m) override {
		if (type == LogMessageType::kError) snprintf(_error, sizeof _error, "%s", m);
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
		fputs(m, stderr);
#endif
	}
	void fatalError() override {
		char l1[33], l2[33], n[33];
		const size_t len = strcspn(_error, "\n");
		_error[len] = 0;
		snprintf(l1, sizeof l1, "%.30s", _error);
		snprintf(l2, sizeof l2, "%.30s", len > 30 ? _error + 30 : "");
		snprintf(n, sizeof n, "Sierra: %.24s", _error);
		for (char *c = l1; *c; c++) *c = (char)toupper((unsigned char)*c);
		for (char *c = l2; *c; c++) *c = (char)toupper((unsigned char)*c);
		fail(l1, l2, n);
	}

	bool pollEvent(Common::Event &event) override;
	void service();
	void setWalk(bool walk) { _walk = walk; }
	uint32_t pictures() const { return _pictures; }

protected:
	Common::EventSource *getDefaultEventSource() { return this; }

private:
	void input(uint32_t now);
	void picker(uint8_t pressed, int key, uint32_t now);
	void drawPicker();
	void remakeCursor();
	void key(Common::KeyCode kc, uint16 ascii = 0, byte flags = 0) {
		push(Common::EVENT_KEYDOWN, kc, ascii, flags);
		push(Common::EVENT_KEYUP, kc, ascii, flags);
	}
	void typeText(const char *s) {
		for (; *s; s++) {
			const char c = (char)tolower((unsigned char)*s);
			if (c >= 'a' && c <= 'z') key((Common::KeyCode)(Common::KEYCODE_a + (c - 'a')), (uint16)c);
			else if (c == ' ') key(Common::KEYCODE_SPACE, ' ');
			else key((Common::KeyCode)c, (uint16)c);
		}
	}

	byte _screen[SCR_W * SCR_H];
	Graphics::Surface _surface;
	byte _pal[768] = {0};
	bool _cursorPalOn = false, _firstPicture = true;
	byte _cursor[16 * 16];
	uint _cw = 0, _ch = 0;
	int _hotX = 0, _hotY = 0;
	byte _key = 0;
	bool _cursorDirty = false;
	bool _mouseVisible = false;
	uint32_t _pictures = 0;

	// the pointer, in 1/256 pixels
	int32 _mx = 160 << 8, _my = 100 << 8;
	bool _moved = false;
	uint32_t _usbMouseUs = 0, _heldUs = 0, _lastInputUs = 0;
	bool _walk = true;              // the stick walks (else it moves the pointer)
	// SCI's 1:1 view (screen_view): on by itself while a text box or dialog
	// is up, centred on it; keypad 3 swaps it with the whole picture (coming
	// back, it's centred and follows again), 4 and 6 move it 8 pixels (held,
	// they repeat)
	void view();
	bool _viewWanted = false;       // the 1:1 view, when no box is up
	bool _follow = true;            // it follows the walker or the pointer
	int _viewX = 32, _viewY = 4;    // its place when it doesn't follow
	bool _inBox = false, _boxOff = false;
	bool _ptrShown = false;         // the pointer on the TV (input())
	uint32_t _ptrMoves = 0, _boxMoves = 0;   // the stick's or the mouse's moves of it; when the box came
	Common::Rect _boxRect;
	int _boxX = 0, _boxY = 0;
	int _panKey = -1;
	uint32_t _panNext = 0;
	void pan(int dx);
	bool _sciDecided = false;
	int _dir = 0;                   // the walking key held (0: none)
	uint8 _usbButtons = 0;
	cvin_t _in;
	bool _inStarted = false;

	// the letter picker
	bool _pickOn = false;
	int _pickRow = 0, _pickCol = 0, _pickWord = 0, _pickDir = 0;
	uint32_t _pickNext = 0;

	Common::Event _queue[QUEUE];
	int _qHead = 0, _qTail = 0;

	Audio::MixerImpl *_mixer = 0;
	int16 _mixBuf[256 * 2];
	uint32_t _timerLast = 0, _tickLast = 0;
	Common::String _saveDir;
	bool _quit = false;
	char _error[256] = "";

	void push(Common::EventType type, Common::KeyCode kc = Common::KEYCODE_INVALID, uint16 ascii = 0, byte flags = 0) {
		if ((_qTail + 1) % QUEUE == _qHead) return;
		Common::Event &e = _queue[_qTail];
		e = Common::Event();
		e.type = type;
		e.mouse.x = (int16)(_mx >> 8);
		e.mouse.y = (int16)(_my >> 8);
		if (kc != Common::KEYCODE_INVALID) e.kbd = Common::KeyState(kc, ascii, flags);
		_qTail = (_qTail + 1) % QUEUE;
	}
};

void OSystem_Cart::remakeCursor() {
	if (!_cw) return;
	ListsBusy lb;
	screen_cursor(_cursor, (int)_cw, (int)_ch, _hotX, _hotY, _key);
	_cursorDirty = false;
}

// the menu's bottom line, should RESET come: pictures a second, the heap
// in MB, the engine's stack at its deepest in KB, and the saves made; with
// a computer on the USB port (SCI), M ("M!" once a MIDI message was
// dropped) and the most a MIDI message went out after its time and the
// lead since the start, in ms (0 or 1: the lead covered every stretch)
uint32 g_cartCycles;                // the engines count their cycles here (vendor/VENDORED.md)

static void update_note(uint32_t now) {
	static uint32_t t_last, cycles_last;
	if (now - t_last < NOTE_US || !g_cart) return;
	// game cycles a second (AGI's interpreter passes, SCI's main loop), x10
	const unsigned per_s = (unsigned)((uint64_t)(g_cartCycles - cycles_last) * 10000000u / (now - t_last));
	uint32_t written, failed;
	cartsaves_counts(&written, &failed);
	char midi[16] = "";
	if (midi_on && engine_kind == 2)
		snprintf(midi, sizeof midi, " M%s%u", cartsound_midi_lost() ? "!" : "", (unsigned)MIN<uint32_t>(cartsound_midi_late_max() / 1000, 99u));
	snprintf(note, sizeof note, "%s %u.%u/s %u.%uM s%uK v%u%s%.5s", engine_kind == 2 ? "SCI" : "AGI", MIN(per_s, 999u) / 10, per_s % 10,
	         (unsigned)(heap_used() >> 20) % 10, (unsigned)(heap_used() % 1048576 / 104858) % 10,
	         (unsigned)MIN<uint32_t>((cvd_stack_used() + 1023) / 1024, 999u), (unsigned)MIN<uint32_t>(written, 99u),
	         failed ? "!" : "", midi);
	cvf_note(note);
	t_last = now;
	cycles_last = g_cartCycles;
}

// every call from the engine: the console's next list, the controllers,
// the timers, the music, the mixer
void OSystem_Cart::service() {
	if (in_service) return;
	in_service = true;
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
	test_service_in();                  // (tools/midisteady: the engine kept away)
#endif
	const uint32_t now = time_us_32();
#ifdef SIERRA_PROFILE
	if (prof_out) prof_engine += prof_now() - prof_out;
	prof_report(now);
#endif
	{
		ListsBusy lb;
		cvf_task(now);                  // first: the engine may have been away a while (RESET: back to the menu)
	}
	update_note(now);
	// SCI: once the game is set up, the stick's job: walking in the games you
	// type into (they have a parser), the pointer in the ones you click in
	if (engine_kind == 2 && !_sciDecided && Sci::g_sci && Sci::g_sci->getEngineState()) {
		_sciDecided = true;
		_walk = Sci::g_sci->getVocabulary() != 0;
	}
	// AGI: the text row left out of the picture's 25 is one the game leaves empty
	if (engine_kind == 1 && g_engine) {
		const Agi::AgiGame &g = static_cast<Agi::AgiBase *>(g_engine)->_game;
		screen_drop_row(g.lineUserInput == 24 || g.lineStatus == 24 ? (g.lineUserInput == 23 || g.lineStatus == 23 ? 22 : 23) : 24);
	}
	{
		ListsBusy lb;                   // (the pointer, the picker, the view: the picture's)
		input(now);
		if (engine_kind == 2) view();
	}
	// AGI's sound, 60 times a second (at most 10 behind)
	if (!_tickLast || now - _tickLast > 10 * TICK60_US) _tickLast = now;
	while (now - _tickLast >= TICK60_US) {
		_tickLast += TICK60_US;
		cartsound_tick60();
	}
	// the engine's timers (SCI's music): every millisecond at most
	if (now - _timerLast >= 1000) {
		_timerLast = now;
		static_cast<DefaultTimerManager *>(_timerManager)->handler();
	}
	// the mixer, at its rate: a digital effect plays out in time, unheard,
	// or with a computer on the USB port, heard as samples (speechdac)
	if (!mix_start) mix_start = time_us_64();
	const uint64_t due = (time_us_64() - mix_start) * mix_rate / 1000000;
	if (due - mix_made > mix_rate) mix_made = due - mix_rate;
	if (mix_made < due) {
		const bool voice = midi_on && engine_kind == 2 && (_mixer->hasActiveChannelOfType(Audio::Mixer::kSpeechSoundType) ||
		                               _mixer->hasActiveChannelOfType(Audio::Mixer::kSFXSoundType));
		while (mix_made < due) {
			const uint n = (uint)MIN<uint64_t>(due - mix_made, 256);
			_mixer->mixCallback((byte *)_mixBuf, n * 4);
			if (midi_on) {
				ListsBusy lb;
				sdac_in(&dac, _mixBuf, (int)n, voice);
			}
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
			// the simulator: the mixer's own output, to compare (raw, stereo, 16 bits, mix_rate)
			static FILE *mixf;
			if (!mixf && getenv("SIERRA_MIX_RAW")) mixf = fopen(getenv("SIERRA_MIX_RAW"), "wb");
			if (mixf) fwrite(_mixBuf, 4, n, mixf);
#endif
			mix_made += n;
		}
	}
	frame_step();
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
	test_service_out();
#endif
	in_service = false;
#ifdef SIERRA_PROFILE
	prof_out = prof_now();
#endif
}

// ---- SCI's 1:1 view ------------------------------------------------------------------

// v moved so that p is between v + lo and v + hi, and kept in 0..max
static int edge(int v, int p, int lo, int hi, int max) {
	if (p < v + lo) v = p - lo;
	else if (p > v + hi) v = p - hi;
	return CLIP(v, 0, max);
}

namespace Sci {
// the game's ego (global 0, the walker), on the screen: its feet, less 20
static void cart_ego(int &tx, int &ty) {
	EngineState *st = g_sci->getEngineState();
	const reg_t ego = st->variables[VAR_GLOBAL] ? st->variables[VAR_GLOBAL][0] : NULL_REG;
	if (ego.isNull() || !st->_segMan->isObject(ego)) return;
	GfxPorts *ports = g_sci->_gfxPorts;
	const Common::Rect pr = ports->_picWind ? ports->_picWind->rect : Common::Rect();
	tx = (int16)readSelectorValue(st->_segMan, ego, SELECTOR(x)) + pr.left;
	ty = (int16)readSelectorValue(st->_segMan, ego, SELECTOR(y)) + pr.top - 20;
}
}

void OSystem_Cart::pan(int dx) {
	if (_inBox) {
		_boxOff = false;
		_boxX = CLIP(_boxX + dx, 0, SCR_W - 256);
	} else {
		if (!screen_view_on()) _viewWanted = true;
		_viewX = CLIP(screen_view_x() + dx, 0, SCR_W - 256);
		_viewY = screen_view_y();
		_follow = false;
	}
}

// once a TV frame: the box on screen, if any, or the view wanted
void OSystem_Cart::view() {
	if (!Sci::g_sci || !Sci::g_sci->_gfxPorts || !Sci::g_sci->getEngineState()) return;
	Sci::GfxPorts *ports = Sci::g_sci->_gfxPorts;
	Common::Rect r;
	if (ports->cartTopWindow(r)) {
		if (!_inBox || r != _boxRect) {
			// a new box: centred on it, or one wider than the view from its left edge (6 pans to the rest)
			_boxRect = r;
			_inBox = true;
			_boxMoves = _ptrMoves;
			_boxOff = false;
			_boxX = CLIP<int>(r.width() <= 256 + 16 ? (r.left + r.right) / 2 - 128 : r.left, 0, SCR_W - 256);
			_boxY = CLIP<int>(r.height() <= 192 ? (r.top + r.bottom) / 2 - 96 : r.top, 0, SCR_H - 192);
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
			if (getenv("SIERRA_TRACE_VIEW")) fprintf(stderr, "%u ms: box %d,%d-%d,%d, view at %d,%d\n", time_us_32() / 1000, r.left, r.top, r.right, r.bottom, _boxX, _boxY);
#endif
		}
		if (_ptrShown && _ptrMoves != _boxMoves) {  // the pointer, moved, kept in sight (the box's buttons)
			_boxX = edge(_boxX, _mx >> 8, 16, 240, SCR_W - 256);
			_boxY = edge(_boxY, _my >> 8, 8, 184, SCR_H - 192);
		}
		screen_view(!_boxOff, _boxX, _boxY);
		return;
	}
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
	if (_inBox && getenv("SIERRA_TRACE_VIEW")) fprintf(stderr, "%u ms: box gone\n", time_us_32() / 1000);
#endif
	_inBox = false;
	if (!_viewWanted) {
		screen_view(false, 0, 0);
		return;
	}
	if (_follow && _ptrShown) {
		// the pointer: the view pushed along as it nears an edge
		int tx = _mx >> 8, ty = _my >> 8;
		_viewX = edge(_viewX, tx, 16, 240, SCR_W - 256);
		_viewY = edge(_viewY, ty, 8, 184, SCR_H - 192);
	} else if (_follow) {
		// the walker: the view moves when it leaves the middle half, by 32 pixels at least
		int tx = _viewX + 128, ty = 0;
		Sci::cart_ego(tx, ty);
		int x = _viewX;
		if (tx - x < 64 || tx - x > 192) x = (tx - 128) & ~7;
		_viewX = CLIP(x, 0, SCR_W - 256);
		_viewY = ty + 20 > SCR_H - 8 ? SCR_H - 192 : 0;     // the top (SCI's status line), unless it's in the bottom 8 lines
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
		static uint32_t traced;
		if (getenv("SIERRA_TRACE_VIEW") && time_us_32() - traced > 1000000) {
			traced = time_us_32();
			fprintf(stderr, "%u ms: following %d,%d, view at %d,%d\n", traced / 1000, tx, ty, _viewX, _viewY);
		}
#endif
	}
	screen_view(true, _viewX, _viewY);
}

void OSystem_Cart::drawPicker() {
	char row0[33], row1[33];
	snprintf(row0, sizeof row0, " %s", PICK_LETTERS);
	const char *w = PICK_WORDS[_pickWord];
	snprintf(row1, sizeof row1, " -%-12s- #:RUB *:END", w);
	const int c0 = _pickRow == 0 ? _pickCol + 1 : -1;
	screen_overlay(0, row0, c0, c0 + 1, C_WHITE, C_DBLUE, C_BLACK, C_LYELLOW);
	const int w0 = _pickRow == 1 ? 2 : -1;
	screen_overlay(1, row1, w0, w0 + (int)strlen(w), C_WHITE, C_DBLUE, C_BLACK, C_LYELLOW);
}

// the picker's controls: the stick picks (held, it repeats), left fire
// types, right fire is Enter, # rubs out, * closes it
void OSystem_Cart::picker(uint8_t pressed, int k, uint32_t now) {
	const uint8_t h = _in.held;
	const int dir = h & CVIN_LEFT ? -1 : h & CVIN_RIGHT ? 1 : 0;
	bool redraw = false;
	if (pressed & (CVIN_UP | CVIN_DOWN)) {
		_pickRow ^= 1;
		redraw = true;
	}
	if (dir != _pickDir) {
		_pickDir = dir;
		_pickNext = now + REPEAT_US;
		if (dir) {
			if (_pickRow == 0) _pickCol = (_pickCol + dir + 31) % 31;
			else _pickWord = (_pickWord + dir + PICK_NWORDS) % PICK_NWORDS;
			redraw = true;
		}
	} else if (dir && (int32_t)(now - _pickNext) >= 0) {
		_pickNext = now + REPEAT_EVERY;
		if (_pickRow == 0) _pickCol = (_pickCol + dir + 31) % 31;
		else _pickWord = (_pickWord + dir + PICK_NWORDS) % PICK_NWORDS;
		redraw = true;
	}
	if (pressed & CVIN_FIRE_L) {
		if (_pickRow == 0) {
			const char c[2] = {PICK_LETTERS[_pickCol], 0};
			typeText(c);
		} else {
			typeText(PICK_WORDS[_pickWord]);
			typeText(" ");
		}
	}
	if (pressed & CVIN_FIRE_R) key(Common::KEYCODE_RETURN, Common::ASCII_RETURN);
	if (k == CVIN_HASH) key(Common::KEYCODE_BACKSPACE, Common::ASCII_BACKSPACE);
	if (k == CVIN_STAR) {
		_pickOn = false;
		screen_overlay_off();
		screen_convert(_screen);
		return;
	}
	if (redraw) drawPicker();
}

static const Common::KeyCode WALK_KEYS[9] = {
	Common::KEYCODE_KP7, Common::KEYCODE_KP8, Common::KEYCODE_KP9,
	Common::KEYCODE_KP4, Common::KEYCODE_KP5, Common::KEYCODE_KP6,
	Common::KEYCODE_KP1, Common::KEYCODE_KP2, Common::KEYCODE_KP3};

// the controller (the console's and USB pad 1), a USB mouse and keyboard:
// each TV frame, their events queued with the pointer where it was then
void OSystem_Cart::input(uint32_t now) {
	static uint32_t frame_seen;
	const uint32_t f = cvf_frames();
	if (f == frame_seen) return;
	frame_seen = f;
	if (!_inStarted) {
		cvin_init(&_in);
		_inStarted = true;
	}
	uint8_t joy, fire, kp;
	cvf_input(&joy, &fire, &kp);
	cvin_frame(&_in, joy, fire, kp);
	cvin_update(&_in);
	const uint8_t pressed = cvin_pressed(&_in), h = _in.held;
	int k = cvin_key(&_in);
	uint32_t dt = _lastInputUs ? now - _lastInputUs : 0;
	_lastInputUs = now;
	if (dt > 50000) dt = 50000;

	if (_pickOn) {
		picker(pressed, k, now);
	} else {
		const int dx = (h & CVIN_RIGHT ? 1 : 0) - (h & CVIN_LEFT ? 1 : 0);
		const int dy = (h & CVIN_DOWN ? 1 : 0) - (h & CVIN_UP ? 1 : 0);
		if (_walk) {
			// the stick: a walking key as it moves, the stop key (5) as it's let go
			const int d = (dy + 1) * 3 + (dx + 1) + 1;   // 1-9, 5 the middle
			if (d != _dir && (d != 5 || _dir)) key(WALK_KEYS[d - 1]);
			_dir = d == 5 ? 0 : d;
			if (pressed & CVIN_FIRE_L) key(Common::KEYCODE_RETURN, Common::ASCII_RETURN);
			if (pressed & CVIN_FIRE_R) key(Common::KEYCODE_ESCAPE, Common::ASCII_ESCAPE);
		} else {
			// the pointer: 60 pixels a second, rising to 240 over half a second held
			if (dx || dy) {
				_heldUs += dt;
				const uint32_t speed = 60 + MIN<uint32_t>(_heldUs, 500000) * 180 / 500000;
				const int32 step = (int32)(speed * 256 * dt / 1000000);
				_mx = CLIP<int32>(_mx + dx * step, 0, (SCR_W - 1) << 8);
				_ptrMoves++;
				_my = CLIP<int32>(_my + dy * step, 0, (SCR_H - 1) << 8);
				_moved = true;
			} else {
				_heldUs = 0;
			}
			if (pressed & CVIN_FIRE_L) push(Common::EVENT_LBUTTONDOWN);
			if (pressed & CVIN_FIRE_R) push(Common::EVENT_RBUTTONDOWN);
			static uint8_t was;
			const uint8_t up = was & ~h;
			if (up & CVIN_FIRE_L) push(Common::EVENT_LBUTTONUP);
			if (up & CVIN_FIRE_R) push(Common::EVENT_RBUTTONUP);
			was = h;
		}
		// SCI: the 1:1 view's keys (3 is F2 in AGI games)
		if (engine_kind == 2 && (k == 3 || k == 4 || k == 6)) {
			if (k == 3) {
				if (_inBox) {
					_boxOff = !_boxOff;
					if (!_boxOff) _inBox = false;   // (centred on the box again)
				} else {
					_viewWanted = !_viewWanted;
					_follow = true;
				}
			} else {
				pan(k == 4 ? -8 : 8);
				_panKey = k;
				_panNext = now + REPEAT_US;
			}
			k = -1;
		}
		if (_panKey >= 0) {
			if (_in.console_key != _panKey) _panKey = -1;
			else if ((int32_t)(now - _panNext) >= 0) {
				pan(_panKey == 4 ? -8 : 8);
				_panNext = now + REPEAT_EVERY;
			}
		}
		switch (k) {
		case 0:
			_walk = !_walk;
			if (_dir) key(Common::KEYCODE_KP5);
			_dir = 0;
			break;
		case 1: key(Common::KEYCODE_ESCAPE, Common::ASCII_ESCAPE); break;
		case 2: key(Common::KEYCODE_TAB, Common::ASCII_TAB); break;
		case 3: key(Common::KEYCODE_F2, Common::ASCII_F2); break;
		case 5: key(Common::KEYCODE_RETURN, Common::ASCII_RETURN); break;
		case 7: key(Common::KEYCODE_F5, Common::ASCII_F5); break;
		case 8: key(Common::KEYCODE_F3, Common::ASCII_F3); break;
		case 9: key(Common::KEYCODE_F7, Common::ASCII_F7); break;
		case CVIN_HASH: key(Common::KEYCODE_F1, Common::ASCII_F1); break;
		case CVIN_STAR:
			_pickOn = true;
			if (_dir) key(Common::KEYCODE_KP5);
			_dir = 0;
			_pickDir = 0;
			drawPicker();
			break;
		default: break;
		}
	}

	// a USB mouse: its movement, then its buttons on each change
	cvmouse_t m;
	if (cvusb_mouse(&m)) {
		if (m.dx || m.dy) {
			_mx = CLIP<int32>(_mx + m.dx * MOUSE_SCALE, 0, (SCR_W - 1) << 8);
			_ptrMoves++;
			_my = CLIP<int32>(_my + m.dy * MOUSE_SCALE, 0, (SCR_H - 1) << 8);
			_moved = true;
			_usbMouseUs = now ? now : 1;
		}
		if ((m.buttons ^ _usbButtons) & 1) push(m.buttons & 1 ? Common::EVENT_LBUTTONDOWN : Common::EVENT_LBUTTONUP);
		if ((m.buttons ^ _usbButtons) & 2) push(m.buttons & 2 ? Common::EVENT_RBUTTONDOWN : Common::EVENT_RBUTTONUP);
		_usbButtons = m.buttons;
	}
	// a USB keyboard
	cvkey_t e;
	while (cvusb_key(&e)) {
		Common::KeyCode kc;
		uint16 ascii;
		const bool shift = e.mods & CVKEY_SHIFT, ctrl = e.mods & CVKEY_CTRL, alt = e.mods & CVKEY_ALT;
		if (!hid_key(e.usage, shift, &kc, &ascii)) continue;
		const byte flags = (ctrl ? Common::KBD_CTRL : 0) | (alt ? Common::KBD_ALT : 0) | (shift ? Common::KBD_SHIFT : 0);
		push(e.down ? Common::EVENT_KEYDOWN : Common::EVENT_KEYUP, kc, ascii, flags);
	}
	// the pointer on the TV: while the game shows it, and the stick moves
	// it (or a USB mouse moved in the last 5 seconds)
	const bool show = _mouseVisible && (!_walk || (_usbMouseUs && now - _usbMouseUs < 5000000));
	screen_pointer(_mx >> 8, _my >> 8, show);
	_ptrShown = show;
}

bool OSystem_Cart::pollEvent(Common::Event &event) {
	service();
	if (_moved) {
		_moved = false;
		push(Common::EVENT_MOUSEMOVE);
	}
	if (_qHead == _qTail) return false;
	event = _queue[_qHead];
	_qHead = (_qHead + 1) % QUEUE;
	return true;
}

// ---- the game --------------------------------------------------------------------------

static Common::String game_dir;
static bool opened_map;                 // the menu opened a .map (SCI first) or a .0 (AGI first)

static void conf_setup(const GameDescriptor &g) {
	ConfMan.addGameDomain("sierra");
	ConfMan.setActiveDomain("sierra");
	ConfMan.set("gameid", g.getGameID());
	ConfMan.set("path", game_dir);
	if (!g.getLanguageString().empty()) ConfMan.set("language", g.getLanguageString());
	if (!g.getPlatformString().empty()) ConfMan.set("platform", g.getPlatformString());
	if (!g.getExtra().empty()) ConfMan.set("extra", g.getExtra());
	ConfMan.setInt("music_volume", 192);
	ConfMan.setInt("sfx_volume", 192);
	ConfMan.setInt("speech_volume", 192);
	ConfMan.setBool("mute", false);
	ConfMan.setBool("speech_mute", !midi_on);      // the voice only as samples, with a computer for the music
	ConfMan.setBool("sfx_mute", false);
	ConfMan.setBool("music_mute", false);
	ConfMan.setInt("autosave_period", 0);
	ConfMan.setBool("enable_unsupported_game_warning", false);
	ConfMan.set("music_driver", "auto");
	ConfMan.set("gm_device", "null");
	ConfMan.set("mt32_device", "null");
	ConfMan.setBool("native_mt32", false);
	ConfMan.setBool("subtitles", true);
	ConfMan.setInt("talkspeed", 60);
	ConfMan.set("gfx_mode", "normal");
	ConfMan.setBool("aspect_ratio", false);
	// the games' own save and restore screens (ScummVM's are left out)
	ConfMan.setBool("originalsaveload", true);
	ConfMan.setBool("copy_protection", false);
	// SCI
	ConfMan.setBool("prefer_digitalsfx", midi_on); // with a computer: the digital effects, as samples
	ConfMan.setBool("enable_black_lined_video", false);
	ConfMan.setBool("windows_cursors", false);
	ConfMan.setBool("silver_cursors", false);
	ConfMan.setBool("enable_high_resolution_graphics", false);
	ConfMan.setBool("disable_dithering", true);      // the EGA games' dithered colours as one colour each
	ConfMan.setBool("native_fb01", false);
	ConfMan.setBool("use_cdaudio", false);
	if (engine_kind == 2) ConfMan.setInt("save_slot", -1);   // SCI: no save to load at the start (AGI: none set)
	ConfMan.set("render_mode", "");
}

#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE) && defined(__GNUC__)
// ScummVM keeps its engines in a list of Plugin pointers and reads them
// as PluginSubclass<MetaEngine>, which UBSan's vptr check reports
__attribute__((no_sanitize("vptr")))
#endif
static void __attribute__((noreturn)) run_engine(void) {
	cvd_stage(4);
	g_system = g_cart = new OSystem_Cart();
	g_cart->setSaveDir(game_dir);
	g_cart->initBackend();
	g_system->initSize(SCR_W, SCR_H, 0);
	cvd_stage(5);

	PluginManager::instance().loadAllPlugins();
	const EnginePlugin *agi = 0, *sci = 0;
	const EnginePlugin::List &plugins = EngineMan.getPlugins();
	for (EnginePlugin::List::const_iterator p = plugins.begin(); p != plugins.end(); ++p) {
		if (!strcmp((**p)->getEngineID(), "agi")) agi = *p;
		if (!strcmp((**p)->getEngineID(), "sci")) sci = *p;
	}
	if (!agi || !sci) fail("NO ENGINE", nullptr, "Sierra: no engine");
	Common::FSNode dir(game_dir);
	Common::FSList files;
	if (!dir.isDirectory() || !dir.getChildren(files, Common::FSNode::kListAll))
		fail("ITS FOLDER CAN'T BE READ", nullptr, "Sierra: the folder can't be read");
	const EnginePlugin *order[2] = {opened_map ? sci : agi, opened_map ? agi : sci};
	const EnginePlugin *plugin = 0;
	GameList games;
	for (int i = 0; i < 2 && games.empty(); i++) {
		games = (*order[i])->detectGames(files);
		plugin = order[i];
	}
	if (games.empty()) fail("NO SIERRA GAME IN ITS FOLDER", nullptr, "Sierra: no game found");
	cvd_stage(6);
	engine_kind = plugin == sci ? 2 : 1;
	conf_setup(games[0]);
	SearchMan.addDirectory(dir.getPath(), dir, 0, 4);
	snprintf(note, sizeof note, "Sierra: %.24s", games[0].getGameID().c_str());
	cvf_note(note);

	Engine *engine = 0;
	Common::Error err = (*plugin)->createInstance(g_system, &engine);
	if (err.getCode() != Common::kNoError || !engine) fail("THE ENGINE DIDN'T START", nullptr, "Sierra: createInstance failed");
	cvd_stage(7);
	screen_layout(engine_kind == 2 ? SCR_LAYOUT_EVEN : SCR_LAYOUT_ROWS);
	g_cart->setWalk(true);
	err = engine->run();
	snprintf(note, sizeof note, "Sierra: ended (%d)", (int)err.getCode());
	fail("THE GAME ENDED", nullptr, note);
}

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
// the engine on a stack of its own (the SDK's core 0 stack is 4K, in scratch Y)
static uint32_t engine_stack[STACK_BYTES / 4] __attribute__((aligned(8)));

static void __attribute__((noreturn)) run_on_engine_stack(void) {
	cvd_stack(engine_stack, STACK_BYTES);
	__asm volatile("mov sp, %0\n\tmsr msplim, %1\n\tblx %2\n"
	               : : "r"(engine_stack + STACK_BYTES / 4), "r"((uint8_t *)engine_stack + STACK_GUARD), "r"(run_engine)
	               : "memory");
	__builtin_unreachable();
}
#else
static void __attribute__((noreturn)) run_on_engine_stack(void) { run_engine(); }
#endif

int main(void) {
	static const cvf_config_t cfg = {gbkernel_bin, GBKERNEL_BIN_LEN, handoff_bin, HANDOFF_BIN_LEN};
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
	const bool quad = cvxip_fast();     // quad flash reads: before core 1 and the PSRAM (cvxip.h)
#else
	const bool quad = true;
#endif
	cvf_start(&cfg);
	cvd_start();
	cvd_stage(quad ? 101 : 100);
	screen_init();
	chip_reset();
	cvusb_start();                      // a MIDI device for 1.5 s, then a host for the keyboard, mouse and pads

	const cvl_t *b = cvf_launch();
	if (b && b->path[0]) {
		const char *slash = strrchr(b->path, '/');
		game_dir = slash && slash != b->path ? Common::String(b->path, slash) : Common::String("/");
		const char *dn = strrchr(game_dir.c_str(), '/');
		snprintf(game_name, sizeof game_name, "%.28s", dn && dn[1] ? dn + 1 : game_dir.c_str());
		for (char *c = game_name; *c; c++) *c = (char)toupper((unsigned char)*c);
		const size_t n = strlen(b->path);
		opened_map = n > 4 && !strcasecmp(b->path + n - 4, ".map");
	}
	if (!b || !b->path[0]) {
		message("OPEN A GAME FROM THE MENU", "ITS RESOURCE.MAP (SCI)", "OR ITS VOL.0 (AGI)");
		cvf_note("Sierra: open a game's file");
		serve_for(0);
	}
	message("STARTING", "LOADING THE GAME", nullptr);
	serve_for(20000);

	if (!cvpsram_init()) fail("THE PSRAM DIDN'T ANSWER", nullptr, "Sierra: the PSRAM didn't answer");
	cvd_stage(2);
	heap_init();
	if (!cardfs_mount())
		fail(cvsd_card_in() ? "THE CARD DIDN'T MOUNT" : "NO CARD IN THE SLOT", nullptr, "Sierra: the card didn't mount");
	cvd_stage(3);
	// a computer on the USB port asking its user to allow the cart: fire goes on without
	while (cvusb_mode() == CVUSB_WAITING || cvusb_mode() == CVUSB_ASKING) {
		frame_step();
		if (cvusb_mode() == CVUSB_ASKING) {
			message("A COMPUTER IS ON THE USB PORT", "ALLOW THE CART ON IT", "FIRE: GO ON WITHOUT");
			uint8_t joy, fire, key;
			cvf_input(&joy, &fire, &key);
			if ((fire & 3) != 3) cvusb_host_now();
		}
	}
	message("STARTING", "LOADING THE GAME", nullptr);
	midi_on = cartsound_midi();
	if (midi_on) {
		cartsound_midi_start();
		add_repeating_timer_us(-TICK_US, tick, NULL, &tick_timer);
	}
	watchdog_enable(WATCHDOG_MS, true);
	run_on_engine_stack();
}
