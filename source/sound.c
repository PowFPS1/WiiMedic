// sound.c

#include <gccore.h>
#include <asndlib.h>
#include <malloc.h>
#include <math.h>

#include "sound.h"

#define RATE 48000

static const struct { float freq; int ms; int volume; } defs[SND_COUNT] = {
    [SND_MOVE]   = {  880.0f,  45,  70 },
    [SND_SELECT] = { 1320.0f, 130, 120 },
    [SND_BACK]   = {  660.0f, 100, 110 },
    [SND_HIT]    = { 1100.0f,  55,  90 },
};

static s16 *data[SND_COUNT];
static int  size[SND_COUNT];


void sound_init(void) {
    int i, n;
    ASND_Init();
    ASND_Pause(0);
    for (i = 0; i < SND_COUNT; i++) {
        int count = RATE * defs[i].ms / 1000;
        size[i] = (count * 2 + 31) & ~31;
        data[i] = memalign(32, size[i]);
        if (!data[i]) continue;
        for (n = 0; n < size[i] / 2; n++) {
            float t = (float)n / count;
            float fade = t >= 1.0f ? 0.0f : (1.0f - t) * (1.0f - t);
            float in = n < 96 ? n / 96.0f : 1.0f;  // no click at the start
            data[i][n] = (s16)(20000.0f * fade * in * sinf(6.2831853f * defs[i].freq * n / RATE));
        }
        DCFlushRange(data[i], size[i]);
    }
}


void sound_play(SoundId id) {
    s32 voice = ASND_GetFirstUnusedVoice();
    if (voice < 0 || !data[id]) return;
    ASND_SetVoice(voice, VOICE_MONO_16BIT, RATE, 0, data[id], size[id],
                  defs[id].volume, defs[id].volume, NULL);
}


void sound_end(void) { ASND_End(); }
