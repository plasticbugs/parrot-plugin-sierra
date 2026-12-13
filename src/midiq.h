// midiq.h -- MIDI messages waiting to go out, each with the time it was
// meant for. The engine's music runs only while the engine calls the
// OSystem, so after a busy stretch its timer catches up all at once (one
// call for each period it missed). Each message is marked with the time its
// timer period was due, not when it was made, and goes out a fixed lead
// after that time, sent by something that runs on time (cart.cpp's tick()).
// While the engine's stretches stay shorter than the lead, the music keeps
// its timing.
//
// One producer (the engine, midiq_push) and one consumer (midiq_send, from
// a timer's interrupt on the same core): the indexes are free-running byte
// counts, and each side moves only the one it writes. Messages keep their order, and
// a stamp earlier than the last one pushed is moved up to it. A message
// that doesn't fit is dropped whole and counted.
//
// Plain C with no Pico dependencies: the cart and the Mac test share it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MIDIQ_HEAD 6                // each message's header: its stamp (4 bytes) and length (2)
#define MIDIQ_LATE_US 2000          // a message whose first byte goes out later than this after its time is late

typedef struct {
    uint8_t *buf;
    uint32_t mask;                  // the buffer's size less 1 (a power of 2)
    volatile uint32_t head, tail;   // free-running: tail - head bytes queued
    // the producer's
    uint32_t last;                  // the last stamp pushed
    bool any;                       // one was
    uint32_t dropped;               // messages that didn't fit
    uint32_t used_max;              // the most bytes queued at once
    // the consumer's
    uint32_t left;                  // bytes of the message at the head still to send (0: its header is next)
    uint32_t late;                  // messages that went out more than MIDIQ_LATE_US after their time
    uint32_t late_max;              // the most one did, in microseconds
    uint32_t sent;                  // messages begun
} midiq_t;

// size: a power of 2, 64 or more
void midiq_init(midiq_t *q, uint8_t *buf, uint32_t size);

// A whole message (a SysEx with its F0 and F7), meant for the time stamp
// (microseconds, wrapping). False, and counted, if it doesn't fit.
bool midiq_push(midiq_t *q, uint32_t stamp, const uint8_t *msg, uint32_t n);
// the same for a SysEx given without its F0 and F7, which are added
bool midiq_push_sysex(midiq_t *q, uint32_t stamp, const uint8_t *body, uint32_t n);

// Gives write() the bytes of the messages due by now (stamp + lead), in
// order, as long as it takes them all; write() returns how many it took
// and may take part of a message (the rest goes the next time). Returns
// the bytes taken.
typedef uint32_t (*midiq_write_t)(const uint8_t *b, uint32_t n, void *ctx);
uint32_t midiq_send(midiq_t *q, uint32_t now, uint32_t lead, midiq_write_t write, void *ctx);

static inline uint32_t midiq_used(const midiq_t *q) { return q->tail - q->head; }

#ifdef __cplusplus
}
#endif
