// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// stubs.cpp -- what the engines' files name and the cart leaves out (the
// sound devices it doesn't have, ScummVM's own menus).
#ifdef __clang__
// ScummVM's headers: the simulator includes them as ours, not as a system's
#pragma clang diagnostic ignored "-Wreorder-ctor"
#pragma clang diagnostic ignored "-Wundefined-var-template"
#endif
#include "common/scummsys.h"
#include "common/stream.h"
#include "audio/audiostream.h"
#include "graphics/surface.h"
#include "graphics/thumbnail.h"

// ScummVM tries a QuickTime file for a sound it can't find: none here
namespace Audio {
SeekableAudioStream *makeQuickTimeStream(Common::SeekableReadStream *stream, DisposeAfterUse::Flag dispose) {
	if (dispose == DisposeAfterUse::YES) delete stream;
	return 0;
}
} // namespace Audio

// The saves have no picture of the screen (there's no screen to pick a
// save by). A save from elsewhere that has one has it skipped.
namespace Graphics {
static bool thumbnailHere(Common::SeekableReadStream &in, uint32 *size) {
	const int32 at = in.pos();
	const uint32 type = in.readUint32BE();
	*size = in.readUint32BE();
	in.seek(at, SEEK_SET);
	return !in.err() && (type == MKTAG('T', 'H', 'M', 'B') || type == MKTAG('B', 'M', 'H', 'T'));
}
bool checkThumbnailHeader(Common::SeekableReadStream &in) {
	uint32 size;
	return thumbnailHere(in, &size);
}
bool skipThumbnail(Common::SeekableReadStream &in) {
	uint32 size;
	if (!thumbnailHere(in, &size)) return false;
	in.seek(in.pos() + size, SEEK_SET);
	return true;
}
Graphics::Surface *loadThumbnail(Common::SeekableReadStream &in) {
	skipThumbnail(in);
	return 0;
}
bool saveThumbnail(Common::WriteStream &) { return true; }
bool saveThumbnail(Common::WriteStream &, const Graphics::Surface &) { return true; }
} // namespace Graphics
