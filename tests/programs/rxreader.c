/*
 * tests/programs/rxreader.c - Minimal EL0 RX capture fixture for AURORA_SND_RX_APP_TEST.
 * Receives kernel-issued capture handle (slot in x0, serial in x1), polls SYS_AUDIO
 * AUDIO_OP_CAP_READ until >= 64 samples of +0x1234 and -0x1234 are observed, and exits 0.
 */
#include "common.h"
#include <stdint.h>
#include <audiosys.h>
#define AE_EAGAIN (-5)

static int16_t pcm[AUDIO_READ_BYTES / 2u];

void __attribute__((section(".text._start"))) _start(u64 slot, u64 serial)
{
    int pos = 0, neg = 0;
    for (int iter = 0; iter < 1000 && (pos < 64 || neg < 64); ++iter) {
        i64 rc = sc(SYS_AUDIO, AUDIO_OP_CAP_READ, (i64)slot, (i64)serial, (i64)pcm, 0);
        if (rc == AE_EAGAIN) {
            sc(SYS_YIELD, 0, 0, 0, 0, 0);
            continue;
        }
        if (rc != (i64)AUDIO_READ_BYTES) {
            sayn("rxreader: read error ", (u64)(-rc));
            quit(2);
        }
        for (unsigned i = 0; i < AUDIO_READ_BYTES / 2u; ++i) {
            if (pcm[i] == 0x1234) pos++;
            else if (pcm[i] == -0x1234) neg++;
        }
    }
    if (pos < 64 || neg < 64) {
        say("rxreader: insufficient samples");
        quit(3);
    }
    sayn("rxreader: positive ", (u64)pos);
    sayn("rxreader: negative ", (u64)neg);
    quit(0);
}
