// testhooks.h -- the simulator only (tools/sim.sh builds testhooks.c with
// the rest of src/; the cart's CMakeLists.txt leaves it out): what
// tools/midisteady/midisteady.sh needs from the plugin. See testhooks.c.
#pragma once
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void test_service_in(void);     // service() begins (the engine's stretch ends)
void test_service_out(void);    // service() returns (the next stretch begins)
// a MIDI message made: the time it was meant for (us), and its bytes (a
// SysEx without its F0 and F7)
void test_midi_made(uint32_t stamp, const uint8_t *m, uint32_t n, bool sysex);

#ifdef __cplusplus
}
#endif
#endif
