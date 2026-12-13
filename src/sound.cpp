// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// sound.cpp -- the games' music and sound on the console's PSG (chip.h).
//
// AGI: its sounds are the PCjr's chip bytes, four voices of notes in 60ths
// of a second. SoundGenCart plays them as ScummVM's PCjr generator reads
// them (sound_pcjr.cpp: the notes, the fade at each note's start, the
// volume table), but into the chip's registers instead of samples.
//
// SCI: its songs are MIDI. The cart's player takes the song's PCjr/Tandy
// track where there is one (written for these three voices), else another
// track, and gives each note one of the three tones (the oldest one goes
// when all three are taken). The rhythm channel's hits are the noise.
#ifdef __clang__
// ScummVM's headers: the simulator includes them as ours, not as a system's
#pragma clang diagnostic ignored "-Wreorder-ctor"
#pragma clang diagnostic ignored "-Wundefined-var-template"
#endif
#include "sound.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"

extern "C" {
#include "chip.h"
#include "cvusb.h"
#include "midiq.h"
}
#include "testhooks.h"

// A computer on the cart's USB port (the mode is chosen before the engine
// starts): SCI's music goes to it as MIDI, for an MT-32 there, instead of
// to the PSG, which then plays the digital sound (cart.cpp)
static bool midi_out(void) { return cvusb_mode() == CVUSB_DEVICE; }
bool cartsound_midi(void) { return midi_out(); }

// MIDI to the computer. The songs' timer (CartPsgDriver's, every TICK_US)
// runs only when the engine calls the OSystem, and when it has been away a
// while the timer manager makes up each period it missed, all at once: the
// notes of up to the whole stretch would go out together. So each message
// is queued with the time it was meant for (CartPsgDriver::stamp()), and
// cart.cpp's tick sends it MIDI_LEAD_MS after that time: the music keeps its
// timing while the engine's stretches are shorter than the lead, and is
// heard that much after the picture (the samples on the PSG don't move).
#define MIDI_LEAD_MS 150
static uint8_t mq_buf[16384];           // (a power of 2) KQ5's MT-32 set-up and more
static midiq_t mq;

void cartsound_midi_start(void) { midiq_init(&mq, mq_buf, sizeof mq_buf); }
uint32_t cartsound_midi_lost(void) { return mq.dropped; }
uint32_t cartsound_midi_late_max(void) { return mq.late_max; }

static void midi_send(uint32_t stamp, const uint8_t *m, uint32_t n) {
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
	test_midi_made(stamp, m, n, false);
#endif
	midiq_push(&mq, stamp, m, n);
}
static void midi_sysex(uint32_t stamp, const uint8_t *body, uint32_t n) {
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
	test_midi_made(stamp, body, n, true);
#endif
	midiq_push_sysex(&mq, stamp, body, n);
}

// into cvusb's queue (CVUSB_MIDI_OUT_QUEUE), which takes a piece whole or not
// at all: 64 bytes at most at a time, so that a long SysEx fits in pieces
static uint32_t to_usb(const uint8_t *b, uint32_t n, void *ctx) {
	(void)ctx;
	uint32_t took = 0;
	while (took < n) {
		const uint32_t k = n - took < 64 ? n - took : 64;
		if (!cvusb_midi_send(b + took, k)) break;
		took += k;
	}
	return took;
}

void cartsound_midi_task(uint32_t now_us) {
	midiq_send(&mq, now_us, MIDI_LEAD_MS * 1000u, to_usb, NULL);
	cvusb_task();                       // TinyUSB: what's in cvusb's queue to the computer
}

#include "common/scummsys.h"
#include "common/system.h"
#include "common/timer.h"
#include "audio/mididrv.h"
#include "agi/agi.h"
#include "agi/sound.h"
#include "sci/sci.h"
#include "sci/sound/drivers/mididriver.h"

// ---- AGI ------------------------------------------------------------------------------

namespace Agi {

extern SoundGen *g_cartAgiSound;

static const int8 dissolveV2[] = {
	-2, -3, -2, -1, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02,
	0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x04, 0x04, 0x04, 0x04, 0x05, 0x05, 0x05, 0x05,
	0x06, 0x06, 0x06, 0x06, 0x06, 0x07, 0x07, 0x07, 0x07, 0x08, 0x08, 0x08, 0x08, 0x09, 0x09, 0x09, 0x09,
	0x0A, 0x0A, 0x0A, 0x0A, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0D, -100};
static const int8 dissolveV3[] = {
	-2, -3, -2, -1, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
	0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,
	0x04, 0x04, 0x04, 0x04, 0x04, 0x05, 0x05, 0x05, 0x05, 0x05, 0x06, 0x06, 0x06, 0x06, 0x06,
	0x07, 0x07, 0x07, 0x07, 0x08, 0x08, 0x08, 0x08, 0x09, 0x09, 0x09, 0x09, 0x0A, 0x0A, 0x0A, 0x0A,
	0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0D, -100};

class SoundGenCart : public SoundGen {
public:
	SoundGenCart(AgiBase *vm, Audio::Mixer *mixer) : SoundGen(vm, mixer) {
		_dissolve = vm->getVersion() >= 0x3000 ? 3 : vm->getVersion() >= 0x2900 ? 2 : 0;
		memset(_ch, 0, sizeof _ch);
		g_cartAgiSound = this;
	}
	~SoundGenCart() {
		if (g_cartAgiSound == this) g_cartAgiSound = 0;
		silence();
	}

	void play(int resnum) {
		PCjrSound *s = (PCjrSound *)_vm->_game.sounds[resnum];
		for (int i = 0; i < 4; i++) {
			Chan &c = _ch[i];
			c.data = s->getVoicePointer(i);
			c.end = s->getData() + s->getLength();
			c.duration = 0;
			c.avail = true;
			c.dissolve = 0xFFFF;
			c.atten = 15;
			c.attenCopy = 15;
			c.freq = 0;
			c.noise = 0;
		}
		_playing = true;
	}

	void stop() {
		for (int i = 0; i < 4; i++) _ch[i].avail = false;
		_playing = false;
		silence();
	}

	// a 60th of a second
	void tick() {
		if (!_playing) return;
		bool finished = true;
		for (int i = 0; i < 4; i++) {
			Chan &c = _ch[i];
			if (c.avail && next(i)) {
				finished = false;
				const uint8 a = volume(c);
				if (i < 3) chip_tone(i, (uint16)c.freq);
				else chip_noise(c.noise);
				chip_atten(i, a);
			} else {
				chip_atten(i, 15);
			}
		}
		if (finished) {
			_playing = false;
			_vm->_sound->soundIsFinished();
		}
	}

private:
	struct Chan {
		const byte *data, *end;
		uint16 duration, dissolve;
		bool avail;
		uint8 atten, attenCopy, noise;
		int freq;
	};
	Chan _ch[4];
	int _dissolve;
	bool _playing = false;
	int _reg = 0;

	void silence() {
		for (int i = 0; i < 4; i++) chip_atten(i, 15);
	}

	void writeData(uint8 v) {
		if ((v & 0x90) == 0x90) {
			_reg = (v >> 5) & 3;
			_ch[_reg].atten = v & 15;
		} else if ((v & 0xF0) == 0xE0) {
			_ch[3].noise = v & 7;
		} else if (v & 0x80) {
			_reg = (v >> 5) & 3;
			_ch[_reg].freq = v & 15;
		} else {
			_ch[_reg].freq |= (v & 0x3F) << 4;
		}
	}

	// the channel's next 60th: false once its notes are done
	bool next(int i) {
		Chan &c = _ch[i];
		if (!_vm->getflag(fSoundOn)) return false;
		while (c.duration == 0) {
			if (c.data + 5 > c.end) {
				c.duration = 0xFFFF;
				break;
			}
			c.duration = READ_LE_UINT16(c.data);
			if (c.duration == 0 || c.duration == 0xFFFF) break;
			if (i != 3 && _dissolve) c.dissolve = 0;
			writeData(c.data[4]);
			writeData(c.data[3]);
			writeData(c.data[2]);
			c.data += 5;
		}
		if (c.duration == 0xFFFF || c.duration == 0) {
			c.avail = false;
			c.atten = c.attenCopy = 15;
			return false;
		}
		c.duration--;
		return true;
	}

	uint8 volume(Chan &c) {
		const int8 *d = _dissolve == 2 ? dissolveV2 : dissolveV3;
		int a = c.atten;
		if (a != 15) {
			if (c.dissolve != 0xFFFF) {
				const int8 v = d[c.dissolve];
				if (v == -100) {
					c.dissolve = 0xFFFF;
					c.atten = c.attenCopy;
					a = c.atten;
				} else {
					c.dissolve++;
					a += v;
					if (a < 0) a = 0;
					if (a > 15) a = 15;
					c.attenCopy = (uint8)a;
				}
			}
			if (a < 8) a += 2;
		}
		return (uint8)a;
	}
};

SoundGen *g_cartAgiSound = 0;

SoundGen *createCartSoundGen(AgiBase *vm, Audio::Mixer *mixer) { return new SoundGenCart(vm, mixer); }

} // namespace Agi

void cartsound_tick60(void) {
	if (Agi::g_cartAgiSound) static_cast<Agi::SoundGenCart *>(Agi::g_cartAgiSound)->tick();
}

// ---- SCI ------------------------------------------------------------------------------

namespace Sci {

#define TICK_US 4000            // the songs' timer: 250 a second

static uint8 attOf[256];        // a level (0-255, as heard) as the chip's attenuation

class CartPsgDriver : public MidiDriver {
public:
	bool _midiOut = false;              // to the computer (midi_out())
	bool _psgOff = false;               // and not to the PSG
	void sysEx(const byte *msg, uint16 len) {
		if (_midiOut) midi_sysex(stamp(), msg, len);
	}
	CartPsgDriver() {
		for (int i = 0; i < 256; i++) {
			if (!i) {
				attOf[i] = 15;
				continue;
			}
			const float db = -20.0f * log10f(i / 255.0f);
			int a = (int)(db / 2.0f + 0.5f);
			attOf[i] = (uint8)(a > 15 ? 15 : a);
		}
		reset();
	}
	~CartPsgDriver() { close(); }

	int open() {
		if (_open) return MERR_ALREADY_OPEN;
		reset();
		_open = true;
		// the timer manager's first period: its getMillis() now, and TICK_US
		if (_midiOut) _due = (uint32_t)(time_us_64() / 1000) * 1000u + TICK_US;
		g_system->getTimerManager()->installTimerProc(timerCb, TICK_US, this, "cartpsg");
		return 0;
	}
	bool isOpen() const { return _open; }
	void close() {
		if (!_open) return;
		g_system->getTimerManager()->removeTimerProc(timerCb);
		_open = false;
		for (int v = 0; v < 4; v++) chip_atten(v, 15);
	}
	void setTimerCallback(void *param, Common::TimerManager::TimerProc proc) {
		_timerParam = param;
		_timerProc = proc;
	}
	uint32 getBaseTempo() const { return TICK_US; }
	MidiChannel *allocateChannel() { return 0; }
	MidiChannel *getPercussionChannel() { return 0; }
	uint32 property(int prop, uint32 param) {
		if (prop == MIDI_PROP_MASTER_VOLUME) {
			if (param != 0xFFFF) {
				_master = param > 15 ? 15 : (uint8)param;
				refresh();
			}
			return _master;
		}
		return 0;
	}

	void send(uint32 b) {
		const uint8 st = b & 0xF0, ch = b & 15, a = (b >> 8) & 0x7F, v = (b >> 16) & 0x7F;
		if (_midiOut && st >= 0x80 && st < 0xF0) {
			const uint8_t m[3] = {(uint8_t)b, a, v};
			midi_send(stamp(), m, st == 0xC0 || st == 0xD0 ? 2 : 3);
		}
		if (_psgOff) return;
		switch (st) {
		case 0x80:
			noteOff(ch, a);
			break;
		case 0x90:
			if (v) noteOn(ch, a, v);
			else noteOff(ch, a);
			break;
		case 0xB0:
			if (a == 7) {
				_chanVol[ch] = v;
				refresh();
			} else if (a == 0x7B || a == 0x78) {
				for (int i = 0; i < 3; i++)
					if (_voice[i].on && _voice[i].ch == ch) _voice[i].on = false;
				if (ch == 9) _drum = 0;
				refresh();
			}
			break;
		case 0xE0: {
			_bend[ch] = (int16)(((b >> 8) & 0x7F) | ((b >> 16) & 0x7F) << 7) - 8192;
			for (int i = 0; i < 3; i++)
				if (_voice[i].on && _voice[i].ch == ch) chip_tone(i, divider(_voice[i].note, _bend[ch]));
			break;
		}
		default:
			break;
		}
	}

	// When the message being sent now was meant for (time_us_32()'s us): from
	// the timer, its period's due time (the timer manager calls it once for
	// each period, late ones too); from the engine, now, or while the timer
	// is behind, the first period still to run, since the engine's stretch
	// began before it (the periods' messages that follow keep their times)
	uint32_t stamp() const {
		if (_inTimer) return _due;
		const uint32_t now = time_us_32();
		return _open && (int32_t)(_due - now) < 0 ? _due : now;
	}

	// every TICK_US: the song's timer, and the drums' fade
	void tick() {
		if (_timerProc) _timerProc(_timerParam);
		if (_drum) {
			_drum--;
			const int lvl = _drumLvl * _drum / DRUM_TICKS;
			chip_atten(3, attOf[lvl]);
		}
	}

private:
	enum { DRUM_TICKS = 30 };
	struct Voice {
		bool on;
		uint8 ch, note, vel;
		uint32 age;
	};
	Voice _voice[3];
	uint8 _chanVol[16];
	int16 _bend[16];
	uint8 _master = 15;
	uint32 _age = 0;
	int _drum = 0, _drumLvl = 0;
	bool _open = false;
	void *_timerParam = 0;
	Common::TimerManager::TimerProc _timerProc = 0;
	uint32_t _due = 0;                  // the next period's due time (MIDI out)
	bool _inTimer = false;

	static void timerCb(void *p) {
		CartPsgDriver *d = static_cast<CartPsgDriver *>(p);
		d->_inTimer = true;
		d->tick();
		d->_inTimer = false;
		d->_due += TICK_US;
	}

	void reset() {
		memset(_voice, 0, sizeof _voice);
		for (int i = 0; i < 16; i++) {
			_chanVol[i] = 127;
			_bend[i] = 0;
		}
		_drum = 0;
		for (int v = 0; v < 4; v++) chip_atten(v, 15);
	}

	static uint16 divider(int note, int bend) {
		// the chip's tone: 3,579,545 / (32 * divider) Hz; a note too low for 10 bits an octave up
		const float semis = (note - 69) + bend * (2.0f / 8192.0f);
		float f = 440.0f * powf(2.0f, semis / 12.0f);
		while (f < 110.0f) f *= 2.0f;
		int d = (int)(3579545.0f / (32.0f * f) + 0.5f);
		if (d < 1) d = 1;
		if (d > 1023) d = 1023;
		return (uint16)d;
	}

	uint8 level(const Voice &v) const {
		return (uint8)((uint32)v.vel * _chanVol[v.ch] * _master * 255 / (127u * 127u * 15u));
	}

	void refresh() {
		for (int i = 0; i < 3; i++) chip_atten(i, _voice[i].on ? attOf[level(_voice[i])] : 15);
	}

	void noteOn(uint8 ch, uint8 note, uint8 vel) {
		if (ch == 9) {
			// the noise: low drums slow, snares in the middle, cymbals and hats fast
			const uint8 rate = note <= 37 ? 2 : note <= 41 || note == 43 || note == 45 || note == 47 ? 1 : 0;
			chip_noise((uint8)(4 | rate));
			_drumLvl = (int)((uint32)vel * _chanVol[9] * _master * 255 / (127u * 127u * 15u));
			_drum = DRUM_TICKS;
			chip_atten(3, attOf[_drumLvl]);
			return;
		}
		int pick = -1;
		for (int i = 0; i < 3; i++)
			if (_voice[i].on && _voice[i].ch == ch && _voice[i].note == note) pick = i;
		for (int i = 0; i < 3 && pick < 0; i++)
			if (!_voice[i].on) pick = i;
		if (pick < 0) {
			pick = 0;
			for (int i = 1; i < 3; i++)
				if (_voice[i].age < _voice[pick].age) pick = i;
		}
		Voice &v = _voice[pick];
		v.on = true;
		v.ch = ch;
		v.note = note;
		v.vel = vel;
		v.age = ++_age;
		chip_tone(pick, divider(note, _bend[ch]));
		chip_atten(pick, attOf[level(v)]);
	}

	void noteOff(uint8 ch, uint8 note) {
		for (int i = 0; i < 3; i++)
			if (_voice[i].on && _voice[i].ch == ch && _voice[i].note == note) {
				_voice[i].on = false;
				chip_atten(i, 15);
			}
	}
};

class MidiPlayer_Cart : public MidiPlayer {
public:
	MidiPlayer_Cart(SciVersion version) : MidiPlayer(version) { _driver = new CartPsgDriver(); }
	~MidiPlayer_Cart() { delete _driver; }
	int open(ResourceManager *) { return _driver->open(); }
	byte getPlayId() const {
		switch (_version) {
		case SCI_VERSION_0_EARLY: return 0x02;
		case SCI_VERSION_0_LATE: return 0x10;
		default: return 0x13;
		}
	}
	int getPolyphony() const { return 3; }
	bool hasRhythmChannel() const { return true; }
	void setVolume(byte volume) { _driver->property(MIDI_PROP_MASTER_VOLUME, volume); }
	int getVolume() { return _driver->property(MIDI_PROP_MASTER_VOLUME, 0xFFFF); }
};

// The tracks a song without one for the player is played from, in this
// order: for the PSG, another device's notes; for an MT-32, none (the song
// plays its digital track, if it has one, or nothing, as on a PC)
static const byte psgTracks[] = {0x13, 0x00, 0x0C, 0x07, 0x12, 0xFF};
static const byte noTracks[] = {0xFF};
extern const byte *g_cartTracks;
const byte *g_cartTracks = psgTracks;

// a computer on the USB port: ScummVM's own MT-32 player (drivers/midi.cpp:
// the game's MT-32 tracks, its timbres and patches sent as SysEx, and its
// message on the MT-32's display), through cartMidiOutDriver; else the PSG
MidiPlayer *MidiPlayer_Cart_create(SciVersion version) {
	if (midi_out()) {
		g_cartTracks = noTracks;
		return MidiPlayer_Midi_create(version);
	}
	g_cartTracks = psgTracks;
	return new MidiPlayer_Cart(version);
}

MidiDriver *cartMidiOutDriver() {
	CartPsgDriver *d = new CartPsgDriver();
	d->_midiOut = true;
	d->_psgOff = true;
	return d;
}

} // namespace Sci

// PreAGI's speaker notes (Mickey, Troll, Winnie): tone 0
namespace Agi {
void cartsound_beep(int frequency) {
	if (frequency <= 0) {
		chip_atten(0, 15);
		return;
	}
	int d = 3579545 / (32 * frequency);
	chip_tone(0, (uint16)(d < 1 ? 1 : d > 1023 ? 1023 : d));
	chip_atten(0, 2);
}
} // namespace Agi
