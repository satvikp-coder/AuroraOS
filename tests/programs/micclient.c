#include "common.h"
#include <audiosys.h>

struct capture_handle { u64 slot, serial; };

static i64 audio(u64 op, u64 a, u64 b, u64 c)
{
    return sc(SYS_AUDIO, op, a, b, c, 0);
}

static void expect(i64 actual, i64 expected, int line)
{
    if (actual != expected) { sayn("mic fixture failed at ", (u64)line); quit(1); }
}
#define EXPECT(call, value) expect((call), (value), __LINE__)

static i64 wait_decision(struct capture_handle h)
{
    i64 rc;
    do {
        yield();
        rc = audio(AUDIO_OP_CAP_START, h.slot, h.serial, 0);
    } while (rc == -5); /* AE_EAGAIN while the trusted modal is pending */
    return rc;
}

void __attribute__((section(".text._start"))) _start(u64 mode)
{
    struct capture_handle h;
    EXPECT(audio(AUDIO_OP_CAP_OPEN, 0, (u64)&h, 0), 0);
    EXPECT(audio(AUDIO_OP_CAP_PREPARE, h.slot, h.serial, 4), 0);
    EXPECT(audio(AUDIO_OP_CAP_START, h.slot, h.serial, 0), -7); /* AE_EPERM before approval */
    if (mode == 2) {
        /* The predecessor exited with an unconsumed allow. A new request must
         * fit the compositor slot, and only a new decision may start capture. */
        EXPECT(audio(AUDIO_OP_MIC_REQUEST, 0, 0, 0), 0);
        EXPECT(wait_decision(h), -7);
        say("mic replacement denied");
        quit(0);
    }
    EXPECT(audio(AUDIO_OP_MIC_REQUEST, 0, 0, 0), 0);
    EXPECT(audio(AUDIO_OP_CAP_START, h.slot, h.serial, 0), -5);
    EXPECT(wait_decision(h), -7);
    say("mic first denied");
    EXPECT(audio(AUDIO_OP_MIC_REQUEST, 0, 0, 0), 0);
    EXPECT(wait_decision(h), 0);
    EXPECT(audio(AUDIO_OP_CAP_STOP, h.slot, h.serial, 0), 0);
    EXPECT(audio(AUDIO_OP_CAP_START, h.slot, h.serial, 0), -7);
    say("mic one-shot allow");
    EXPECT(audio(AUDIO_OP_MIC_REQUEST, 0, 0, 0), 0);
    /* Test kernel creates this private file only once Allow has been clicked.
     * No CAP_START consumes that final decision before exit. */
    i64 id;
    while ((id = fs_lookup("mic.exit")) == EFS_ENOENT) yield();
    if (id < 0) quit(1);
    say("mic exiting with unconsumed allow");
    quit(0);
}
