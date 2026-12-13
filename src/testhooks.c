// testhooks.c -- the simulator only (testhooks.h): the engine kept away
// from service() for a while, as on the cart when it's busy, and a record
// of the MIDI messages it makes. Each from an environment variable:
//
//   SIERRA_GAPS=FROM,EVERY,LEN[,COUNT]   at the start of service(), away
//       LEN ms every EVERY ms from FROM ms of the console's time on (COUNT
//       times, or to the end)
//   SIERRA_CART_X=X [SIERRA_CART_FROM=MS]   away X times this computer's
//       CPU time in the engine since service() last returned: the cart's
//       time, modelled (from MS on, default 0)
//   SIERRA_STRETCH_LOG=FILE   each stretch: the console's time (ms) and this
//       computer's CPU time in it (us)
//   SIERRA_MIDI_STAMPS=FILE   each MIDI message made, in order: the time it
//       was meant for (us) and its bytes
//
// Away is busy_wait_us(): the simulator's clock moves on, and its timers
// (the plugin's tick) run on the way, as the cart's interrupts would. With
// none of these set, nothing here reads the clock (in the simulator each
// read moves it on), so the plugin runs as it would without them.
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
#include "testhooks.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "pico/stdlib.h"

static bool ready;
static uint32_t gap_next, gap_every, gap_len, gap_left;
static double cart_x;
static uint32_t cart_from;
static FILE *stretch_log, *stamp_log;
static uint64_t out_ns;

static uint64_t cpu_ns(void) {
#ifdef CLOCK_THREAD_CPUTIME_ID
    struct timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
#else
    // (Visual C++ has no thread CPU clock: the process's, from clock())
    return (uint64_t)clock() * (1000000000u / CLOCKS_PER_SEC);
#endif
}

static void setup(void) {
    ready = true;
    const char *g = getenv("SIERRA_GAPS");
    if (g) {
        unsigned from = 0, every = 0, len = 0, count = 0;
        const int k = sscanf(g, "%u,%u,%u,%u", &from, &every, &len, &count);
        if (k >= 3 && every && len) {
            gap_next = from;
            gap_every = every;
            gap_len = len;
            gap_left = k >= 4 ? count : 0xFFFFFFFFu;
        }
    }
    if (getenv("SIERRA_CART_X")) cart_x = atof(getenv("SIERRA_CART_X"));
    if (getenv("SIERRA_CART_FROM")) cart_from = (uint32_t)atoi(getenv("SIERRA_CART_FROM"));
    if (getenv("SIERRA_STRETCH_LOG")) stretch_log = fopen(getenv("SIERRA_STRETCH_LOG"), "w");
    if (getenv("SIERRA_MIDI_STAMPS")) stamp_log = fopen(getenv("SIERRA_MIDI_STAMPS"), "w");
}

void test_service_in(void) {
    if (!ready) setup();
    if (!gap_left && cart_x <= 0 && !stretch_log) return;
    const uint64_t ns = out_ns ? cpu_ns() - out_ns : 0;
    const uint32_t ms = (uint32_t)(time_us_64() / 1000);
    if (stretch_log && out_ns) fprintf(stretch_log, "%u %llu\n", ms, (unsigned long long)(ns / 1000));
    uint64_t away_us = 0;
    if (cart_x > 0 && ms >= cart_from) away_us = (uint64_t)(ns * cart_x / 1000);
    if (gap_left && ms >= gap_next) {
        away_us += (uint64_t)gap_len * 1000;
        gap_next += gap_every;
        gap_left--;
    }
    if (away_us) busy_wait_us(away_us);
}

void test_service_out(void) {
    if (cart_x > 0 || stretch_log) out_ns = cpu_ns();
}

void test_midi_made(uint32_t stamp, const uint8_t *m, uint32_t n, bool sysex) {
    if (!ready) setup();
    if (!stamp_log) return;
    fprintf(stamp_log, "%u", stamp);
    if (sysex) fprintf(stamp_log, " F0");
    for (uint32_t i = 0; i < n; i++) fprintf(stamp_log, " %02X", m[i]);
    if (sysex) fprintf(stamp_log, " F7");
    fputc('\n', stamp_log);
    fflush(stamp_log);
}
#endif
