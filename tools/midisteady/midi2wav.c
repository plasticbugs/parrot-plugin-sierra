// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Parrot Cart contributors
//
// midi2wav.c -- the simulator's --midi-log (a line each time the plugin
// handed USB some bytes: the time in ms, then the bytes in hex) played on
// Munt's libmt32emu at those times, into a WAV: the music as Parrot Cart
// MIDI would play it, heard without the cart.
//
//   cc -O2 -o midi2wav tools/midisteady/midi2wav.c -I/opt/homebrew/include -L/opt/homebrew/lib -lmt32emu
//   midi2wav run.midi ROMDIR out.wav [cm32l|mt32] [seconds] [from]
//
// seconds: stop there (0: the end); from: the WAV starts there (what's
// before is played to the synth, unheard). ROMDIR has CM32L_CONTROL.ROM and
// CM32L_PCM.ROM (or MT32_*), which never go in this repository. A message
// goes to the synth when its last byte came. Prints the synth's display
// messages and the loudest sample in each 10 s.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mt32emu/c_interface/c_interface.h>

static unsigned now_ms;
static mt32emu_report_handler_version MT32EMU_C_CALL ver(mt32emu_report_handler_i i) { (void)i; return MT32EMU_REPORT_HANDLER_VERSION_0; }
static void MT32EMU_C_CALL dbg(void *d, const char *f, va_list ap) { (void)d; (void)f; (void)ap; }
static void MT32EMU_C_CALL lcd(void *d, const char *m) { (void)d; printf("%7.2f s  display: %s\n", now_ms / 1000.0, m); }
static const mt32emu_report_handler_i_v0 rh = {.getVersionID = ver, .printDebug = dbg, .showLCDMessage = lcd};

static FILE *wav;
static unsigned long frames, from_frames;
static unsigned rate;
static int peak_s[4096];
static mt32emu_context ctx;

static void render_to(unsigned long upto) {
    static mt32emu_bit16s buf[2 * 1024];
    while (frames < upto) {
        unsigned n = upto - frames > 1024 ? 1024 : (unsigned)(upto - frames);
        mt32emu_render_bit16s(ctx, buf, n);
        for (unsigned i = 0; i < 2 * n; i++) {
            int a = buf[i] < 0 ? -buf[i] : buf[i];
            unsigned s = (unsigned)((frames + i / 2) / rate);
            if (s < 4096 && a > peak_s[s]) peak_s[s] = a;
        }
        if (frames >= from_frames) fwrite(buf, 4, n, wav);
        else if (frames + n > from_frames) fwrite(buf + 2 * (from_frames - frames), 4, n - (from_frames - frames), wav);
        frames += n;
    }
}

static void hdr(unsigned long nframes) {
    unsigned data = (unsigned)(nframes * 4);
    unsigned char h[45] = "RIFF....WAVEfmt \x10\0\0\0\1\0\2\0........\4\0\x10\0data....";
#define P32(o, v) do { unsigned _v = (v); h[o] = _v; h[o + 1] = _v >> 8; h[o + 2] = _v >> 16; h[o + 3] = _v >> 24; } while (0)
    P32(4, 36 + data);
    P32(24, rate);
    P32(28, rate * 4);
    P32(40, data);
    fseek(wav, 0, SEEK_SET);
    fwrite(h, 1, 44, wav);
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: midi2wav run.midi ROMDIR out.wav [cm32l|mt32] [seconds] [from]\n");
        return 2;
    }
    const char *m = argc > 4 ? argv[4] : "cm32l";
    unsigned secs = argc > 5 ? (unsigned)atoi(argv[5]) : 0;
    double from = argc > 6 ? atof(argv[6]) : 0;
    char c[1024], p[1024];
    const int mt = !strcmp(m, "mt32");
    snprintf(c, sizeof c, "%s/%s_CONTROL.ROM", argv[2], mt ? "MT32" : "CM32L");
    snprintf(p, sizeof p, "%s/%s_PCM.ROM", argv[2], mt ? "MT32" : "CM32L");
    ctx = mt32emu_create_context((mt32emu_report_handler_i){.v0 = &rh}, NULL);
    if (mt32emu_add_rom_file(ctx, c) < 0 || mt32emu_add_rom_file(ctx, p) < 0 || mt32emu_open_synth(ctx) != MT32EMU_RC_OK) {
        fprintf(stderr, "no synth (ROMs in %s?)\n", argv[2]);
        return 1;
    }
    rate = mt32emu_get_actual_stereo_output_samplerate(ctx);
    from_frames = (unsigned long)(from * rate);
    FILE *in = fopen(argv[1], "r");
    wav = fopen(argv[3], "wb");
    if (!in || !wav) {
        perror("open");
        return 1;
    }
    fwrite(peak_s, 1, 44, wav);
    static unsigned char msg[65536];
    unsigned n = 0, want = 0;
    unsigned long msgs = 0, sx = 0;
    char line[8192];
    while (fgets(line, sizeof line, in)) {
        char *q = line;
        unsigned t = (unsigned)strtoul(q, &q, 10);
        if (secs && t > secs * 1000u) break;
        render_to((unsigned long)t * rate / 1000);
        now_ms = t;
        for (;;) {
            while (*q == ' ') q++;
            if (!*q || *q == '\n') break;
            const unsigned b = (unsigned)strtoul(q, &q, 16);
            if (b & 0x80 && b != 0xF7) {        // a status byte: a new message
                n = 0;
                const unsigned st = b & 0xF0;
                want = b == 0xF0 ? 0 : st == 0xC0 || st == 0xD0 ? 2 : 3;
            }
            if (n < sizeof msg) msg[n++] = (unsigned char)b;
            if (msg[0] == 0xF0 && b == 0xF7) {
                mt32emu_play_sysex(ctx, msg, n);
                sx++;
                n = 0;
            } else if (want && n == want) {
                mt32emu_play_msg(ctx, (unsigned)msg[0] | (unsigned)msg[1] << 8 | (n > 2 ? (unsigned)msg[2] << 16 : 0));
                msgs++;
                n = 0;
            }
        }
    }
    render_to(frames + 2 * rate);
    hdr(frames > from_frames ? frames - from_frames : 0);
    fclose(wav);
    printf("%lu messages, %lu sysex; %.1f s at %u Hz\nloudest each 10 s:", msgs, sx, (double)frames / rate, rate);
    for (unsigned s = 0; s < frames / rate && s < 4096; s += 10) {
        int top = 0;
        for (unsigned k = s; k < s + 10 && k < 4096; k++)
            if (peak_s[k] > top) top = peak_s[k];
        printf(" %d%%", top * 100 / 32767);
    }
    printf("\n");
    return 0;
}
