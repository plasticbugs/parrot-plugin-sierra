// midiq_test.c -- src/midiq.c on the Mac: order, timing, the buffer's wrap,
// partial writes, a big SysEx set-up at once, drops.
//
//   cc -std=gnu11 -Wall -Wextra -Isrc -o $TMPDIR/midiq_test tools/midisteady/midiq_test.c src/midiq.c && $TMPDIR/midiq_test
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "midiq.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

// a sink like TinyUSB's FIFO: takes up to room bytes a call
static uint8_t out[1 << 20];
static uint32_t out_n, room;
static uint32_t sink(const uint8_t *b, uint32_t n, void *ctx) {
    (void)ctx;
    if (n > room) n = room;
    memcpy(out + out_n, b, n);
    out_n += n;
    room -= n;
    return n;
}

int main(void) {
    static uint8_t buf[16384];
    midiq_t q;

    // 1. each message at its stamp and the lead, not before; in order
    midiq_init(&q, buf, sizeof buf);
    const uint8_t on[3] = {0x90, 60, 100}, off[3] = {0x80, 60, 0};
    CHECK(midiq_push(&q, 1000, on, 3));
    CHECK(midiq_push(&q, 11000, off, 3));
    room = 1 << 20;
    out_n = 0;
    CHECK(midiq_send(&q, 150999, 150000, sink, NULL) == 0);
    CHECK(midiq_send(&q, 151000, 150000, sink, NULL) == 3 && !memcmp(out, on, 3));
    CHECK(midiq_send(&q, 160999, 150000, sink, NULL) == 0);
    CHECK(midiq_send(&q, 161000, 150000, sink, NULL) == 3 && !memcmp(out + 3, off, 3));
    CHECK(q.late == 0 && q.late_max == 0);

    // 2. a stamp earlier than the last one goes out after it (no reordering)
    midiq_init(&q, buf, sizeof buf);
    CHECK(midiq_push(&q, 5000, on, 3));
    CHECK(midiq_push(&q, 4000, off, 3));
    out_n = 0;
    CHECK(midiq_send(&q, 5000, 0, sink, NULL) == 6 && !memcmp(out, on, 3) && !memcmp(out + 3, off, 3));

    // 3. the clock wrapping (microseconds in 32 bits)
    midiq_init(&q, buf, sizeof buf);
    CHECK(midiq_push(&q, 0xFFFFF000u, on, 3));
    CHECK(midiq_push(&q, 0x00000100u, off, 3));
    out_n = 0;
    CHECK(midiq_send(&q, 0xFFFFF000u + 999, 1000, sink, NULL) == 0);
    CHECK(midiq_send(&q, 0x000004E7u, 1000, sink, NULL) == 3);   // (past the wrap: the first only)
    CHECK(midiq_send(&q, 0x000004E8u, 1000, sink, NULL) == 3);

    // 4. ~5 KB of SysEx at one time (more than a game sends), through a sink of
    // 64 bytes a ms, with notes after: all of it, in order, nothing dropped
    midiq_init(&q, buf, sizeof buf);
    static uint8_t want[1 << 20];
    uint32_t want_n = 0;
    uint8_t body[300];
    for (int i = 0; i < 20; i++) {
        uint32_t n = 250 + (uint32_t)i;
        for (uint32_t k = 0; k < n; k++) body[k] = (uint8_t)((i * 7 + k) & 0x7F);
        CHECK(midiq_push_sysex(&q, 2000, body, n));
        want[want_n++] = 0xF0;
        memcpy(want + want_n, body, n);
        want_n += n;
        want[want_n++] = 0xF7;
    }
    for (int i = 0; i < 50; i++) {
        uint8_t m[3] = {0x90, (uint8_t)(40 + i), 64};
        CHECK(midiq_push(&q, 2000 + 10000u * (uint32_t)i, m, 3));
        memcpy(want + want_n, m, 3);
        want_n += 3;
    }
    CHECK(q.dropped == 0 && q.used_max > 5000 && q.used_max < sizeof buf);
    out_n = 0;
    for (uint32_t t = 0; t < 2000000; t += 1000) {
        room = 64;
        midiq_send(&q, t, 150000, sink, NULL);
    }
    CHECK(out_n == want_n && !memcmp(out, want, want_n));
    CHECK(midiq_used(&q) == 0 && q.left == 0);

    // 5. the buffer's end, many times over, with partial writes of 1 to 5 bytes
    midiq_init(&q, buf, 256);
    uint32_t pushed = 0, got = 0;
    out_n = 0;
    want_n = 0;
    for (int round = 0; round < 3000; round++) {
        uint8_t m[40];
        uint32_t n = 1 + (uint32_t)(round * 13 % 37);
        for (uint32_t k = 0; k < n; k++) m[k] = (uint8_t)(round + k);
        if (midiq_push(&q, (uint32_t)round, m, n)) {
            memcpy(want + want_n, m, n);
            want_n += n;
            pushed++;
        }
        room = 1 + (uint32_t)(round % 5);
        midiq_send(&q, (uint32_t)round, 0, sink, NULL);
    }
    for (int i = 0; i < 100000 && midiq_used(&q); i++) {
        room = 3;
        midiq_send(&q, 1u << 20, 0, sink, NULL);
    }
    got = out_n;
    CHECK(got == want_n && !memcmp(out, want, want_n));
    CHECK(pushed + q.dropped == 3000 && q.dropped > 0);   // (a 256-byte buffer can't keep up: some dropped whole, counted)

    // 6. a message too big for the buffer: dropped, counted, the rest fine
    midiq_init(&q, buf, 64);
    uint8_t big[100] = {0};
    CHECK(!midiq_push_sysex(&q, 0, big, sizeof big) && q.dropped == 1);
    CHECK(midiq_push(&q, 0, on, 3));

    // 7. lateness: a message sent after its time and the lead is counted
    midiq_init(&q, buf, sizeof buf);
    CHECK(midiq_push(&q, 0, on, 3));
    room = 1 << 20;
    midiq_send(&q, 155000, 150000, sink, NULL);
    CHECK(q.late == 1 && q.late_max == 5000);

    printf("midiq_test: %s\n", fails ? "FAILED" : "ok");
    return fails ? 1 : 0;
}
