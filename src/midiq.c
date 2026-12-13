// midiq.c -- see midiq.h.
#include "midiq.h"

#include <string.h>

// the other side sees the bytes before the index that hands them over
#define FENCE() __sync_synchronize()

void midiq_init(midiq_t *q, uint8_t *buf, uint32_t size) {
    memset(q, 0, sizeof *q);
    q->buf = buf;
    q->mask = size - 1;
}

static void put(midiq_t *q, uint32_t at, const uint8_t *b, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) q->buf[(at + i) & q->mask] = b[i];
}

static void get(const midiq_t *q, uint32_t at, uint8_t *b, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) b[i] = q->buf[(at + i) & q->mask];
}

// pre and post: a byte before and after the n bytes at msg (-1: none)
static bool push(midiq_t *q, uint32_t stamp, int pre, const uint8_t *msg, uint32_t n, int post) {
    const uint32_t len = (pre >= 0) + n + (post >= 0);
    if (len == 0) return true;
    const uint32_t used = q->tail - q->head;
    if (len > 0xFFFF || q->mask + 1 - used < MIDIQ_HEAD + len) {
        q->dropped++;
        return false;
    }
    // never back in time: a message made later goes out later
    if (q->any && (int32_t)(stamp - q->last) < 0) stamp = q->last;
    q->last = stamp;
    q->any = true;
    const uint8_t h[MIDIQ_HEAD] = {(uint8_t)stamp, (uint8_t)(stamp >> 8), (uint8_t)(stamp >> 16), (uint8_t)(stamp >> 24),
                                   (uint8_t)len, (uint8_t)(len >> 8)};
    uint32_t t = q->tail;
    put(q, t, h, MIDIQ_HEAD);
    t += MIDIQ_HEAD;
    if (pre >= 0) q->buf[t++ & q->mask] = (uint8_t)pre;
    put(q, t, msg, n);
    t += n;
    if (post >= 0) q->buf[t++ & q->mask] = (uint8_t)post;
    FENCE();
    q->tail = t;
    if (used + MIDIQ_HEAD + len > q->used_max) q->used_max = used + MIDIQ_HEAD + len;
    return true;
}

bool midiq_push(midiq_t *q, uint32_t stamp, const uint8_t *msg, uint32_t n) { return push(q, stamp, -1, msg, n, -1); }

bool midiq_push_sysex(midiq_t *q, uint32_t stamp, const uint8_t *body, uint32_t n) {
    return push(q, stamp, 0xF0, body, n, 0xF7);
}

uint32_t midiq_send(midiq_t *q, uint32_t now, uint32_t lead, midiq_write_t write, void *ctx) {
    uint32_t took_all = 0;
    for (;;) {
        uint32_t h = q->head;
        const uint32_t t = q->tail;
        if (t == h) break;
        FENCE();
        if (!q->left) {
            uint8_t hd[MIDIQ_HEAD];
            get(q, h, hd, MIDIQ_HEAD);
            const uint32_t stamp = (uint32_t)hd[0] | (uint32_t)hd[1] << 8 | (uint32_t)hd[2] << 16 | (uint32_t)hd[3] << 24;
            const int32_t late = (int32_t)(now - (stamp + lead));
            if (late < 0) break;    // not yet
            if ((uint32_t)late > q->late_max) q->late_max = (uint32_t)late;
            if (late > MIDIQ_LATE_US) q->late++;
            q->sent++;
            q->left = (uint32_t)hd[4] | (uint32_t)hd[5] << 8;
            h += MIDIQ_HEAD;
            q->head = h;
        }
        // the message's bytes, up to the end of the buffer at a time
        const uint32_t at = h & q->mask;
        uint32_t n = q->left;
        if (n > q->mask + 1 - at) n = q->mask + 1 - at;
        const uint32_t took = write(q->buf + at, n, ctx);
        FENCE();
        q->head = h + took;
        q->left -= took;
        took_all += took;
        if (took < n) break;        // it's full: the rest the next time
    }
    return took_all;
}
