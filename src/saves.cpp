// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// saves.cpp -- the games' saves on the card, in the game's own folder.
//
// The engines name a save "<target>.NNN" (the cart's target is "sierra").
// On the card it is SIERRA.SNN (SIERRA.SNNN past 99): a name ending .000
// is a SCUMM game's file in the cart's menu. Anything else an engine keeps
// (SCI's "<target>-name" files) goes by its own name.
//
// A file is made once at a size with room to spare and then written in
// place (the cart's file system doesn't grow files), so it starts with a
// 16-byte header: "PCSV", the save's length and a checksum.
#ifdef __clang__
// ScummVM's headers: the simulator includes them as ours, not as a system's
#pragma clang diagnostic ignored "-Wreorder-ctor"
#pragma clang diagnostic ignored "-Wundefined-var-template"
#endif
#include "saves.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "cardfs.h"
#include "frank_quest_fs.h"
}

#include "common/scummsys.h"
#include "common/memstream.h"
#include "common/savefile.h"
#include "common/str.h"
#include "common/textconsole.h"

#define TARGET "sierra"
#define MAGIC "PCSV"
#define HEADER 16

static Common::String save_dir;
static uint32_t saves_written, saves_failed;

static uint32_t sum32(const uint8_t *p, uint32_t n) {
	uint32_t s = 0x12345678;
	for (uint32_t i = 0; i < n; i++) s = (s << 5 | s >> 27) ^ p[i];
	return s;
}

// the engine's name -> the card's
static Common::String card_name(const Common::String &name) {
	const Common::String pre = TARGET ".";
	if (name.size() > pre.size() && scumm_strnicmp(name.c_str(), pre.c_str(), pre.size()) == 0) {
		const char *d = name.c_str() + pre.size();
		bool digits = *d != 0;
		for (const char *c = d; *c; c++)
			if (*c < '0' || *c > '9') digits = false;
		if (digits) {
			const int n = atoi(d);
			return Common::String::format(n < 100 ? "SIERRA.S%02d" : "SIERRA.S%03d", n);
		}
	}
	return name;
}

// the card's -> the engine's
static Common::String engine_name(const char *card) {
	if (!scumm_strnicmp(card, "SIERRA.S", 8)) {
		const char *d = card + 8;
		bool digits = *d != 0;
		for (const char *c = d; *c; c++)
			if (*c < '0' || *c > '9') digits = false;
		if (digits) return Common::String::format(TARGET ".%03d", atoi(d));
	}
	return card;
}

class CartOutSave : public Common::WriteStream {
public:
	CartOutSave(const Common::String &name) : _name(name) {}
	~CartOutSave() {
		if (!_done) finalize();
		free(_buf);
	}
	uint32 write(const void *p, uint32 n) {
		if (_err) return 0;
		if (_len + n > _cap) {
			uint32 c = _cap ? _cap : 16384;
			while (c < _len + n) c *= 2;
			uint8_t *b = (uint8_t *)realloc(_buf, c);
			if (!b) {
				_err = true;
				return 0;
			}
			_buf = b;
			_cap = c;
		}
		memcpy(_buf + _len, p, n);
		_len += n;
		return n;
	}
	bool err() const { return _err; }
	void clearErr() { _err = false; }
	void finalize() {
		if (_done) return;
		_done = true;
		if (_err) {
			saves_failed++;
			return;
		}
		const uint32 total = HEADER + _len;
		uint8_t *d = (uint8_t *)malloc(total);
		if (!d) {
			_err = true;
			saves_failed++;
			return;
		}
		memset(d, 0, HEADER);
		memcpy(d, MAGIC, 4);
		WRITE_LE_UINT32(d + 4, _len);
		WRITE_LE_UINT32(d + 8, sum32(_buf, _len));
		if (_len) memcpy(d + HEADER, _buf, _len);
		const uint32 room = (total + total / 4 + 16383) & ~16383u;
		const int r = cardfs_write_file(save_dir.c_str(), card_name(_name).c_str(), d, total, room);
		free(d);
		if (r != FS_OK) {
			warning("save %s: the card said %d", _name.c_str(), r);
			_err = true;
			saves_failed++;
		} else {
			saves_written++;
		}
	}

private:
	Common::String _name;
	uint8_t *_buf = 0;
	uint32 _len = 0, _cap = 0;
	bool _err = false, _done = false;
};

class CartSaveFileManager : public Common::SaveFileManager {
public:
	Common::OutSaveFile *openForSaving(const Common::String &name, bool) { return new CartOutSave(name); }

	Common::InSaveFile *openForLoading(const Common::String &name) {
		const Common::String path = save_dir + "/" + card_name(name);
		CabalFile *f = cabal_file_open(path.c_str());
		if (!f) return 0;
		const uint32 size = cabal_file_size(f);
		uint8_t head[HEADER];
		uint32 len = size, at = 0;
		if (size >= HEADER && cabal_file_read(f, head, HEADER) == HEADER && !memcmp(head, MAGIC, 4) &&
		    READ_LE_UINT32(head + 4) <= size - HEADER) {
			len = READ_LE_UINT32(head + 4);
			at = HEADER;
		}
		cabal_file_seek(f, at);
		uint8_t *b = (uint8_t *)malloc(len ? len : 1);
		if (!b || cabal_file_read(f, b, len) != (int32_t)len) {
			free(b);
			cabal_file_close(f);
			return 0;
		}
		cabal_file_close(f);
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
		if (getenv("SIERRA_TRACE_SAVES"))
			fprintf(stderr, "load %s (%s): %u bytes at %u, %02x %02x %02x %02x %02x %02x %02x %02x\n", name.c_str(), path.c_str(),
			        (unsigned)len, (unsigned)at, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
#endif
		if (at && sum32(b, len) != READ_LE_UINT32(head + 8)) {
			warning("save %s: its checksum is wrong", name.c_str());
			free(b);
			return 0;
		}
		return new Common::MemoryReadStream(b, len, DisposeAfterUse::YES);
	}

	bool removeSavefile(const Common::String &name) {
		return cardfs_delete(save_dir.c_str(), card_name(name).c_str()) == FS_OK;
	}

	Common::StringArray listSavefiles(const Common::String &pattern) {
		Common::StringArray out;
		CabalDir *d = cabal_dir_open(save_dir.c_str());
		if (!d) return out;
		CabalDirEntry e;
		while (cabal_dir_read(d, &e)) {
			if (e.isDirectory) continue;
			const Common::String n = engine_name(e.name);
			// the game's own SIERRA.COM, SIERRA.EXE ... aren't saves, though
			// "sierra.*" (SCI's pattern) matches them
			if (n.size() > 7 && !scumm_strnicmp(n.c_str(), TARGET ".", 7) && n == e.name) continue;
			if (n.matchString(pattern, true)) out.push_back(n);
		}
		cabal_dir_close(d);
		return out;
	}
};

Common::SaveFileManager *cartsaves_create(const char *dir) {
	save_dir = dir;
	return new CartSaveFileManager();
}

void cartsaves_counts(uint32_t *written, uint32_t *failed) {
	*written = saves_written;
	*failed = saves_failed;
}
