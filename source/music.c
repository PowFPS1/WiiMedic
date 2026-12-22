// music.c
// streams the loop out of the app itself: IMA ADPCM, unpacked a piece at a
// time whenever the sound system wants more.

#include <gccore.h>
#include <asndlib.h>
#include <stdio.h>
#include <string.h>

#include "music.h"
#include "music_data.h"

#define VOICE    0
#define CHUNK    4096   // samples, about an eighth of a second
#define VOLUME   70     // out of 255, it should stay in the background
#define FADE     3      // volume steps a frame

static s16 bufs[3][CHUNK] ATTRIBUTE_ALIGN(32);  // playing, waiting, being filled
static int next_buf;
static u32 pos;
static int pred, step_index;

static bool on = true, paused;
static int  volume;
static char save_path[256];

static const s16 steps[89] = {
    7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,
    130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,
    1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,
    5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,
    27086,29794,32767
};
static const s8 index_change[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };


static void rewind_music(void) {
    pos        = 0;
    pred       = MUSIC_START_PRED;
    step_index = MUSIC_START_INDEX;
}


static s16 *fill(void) {
    s16 *out = bufs[next_buf];
    int i;
    next_buf = (next_buf + 1) % 3;

    for (i = 0; i < CHUNK; i++) {
        u8  byte = music_bin[pos >> 1];
        int code = (pos & 1) ? byte & 15 : byte >> 4;
        int step = steps[step_index];
        int diff = step >> 3;
        if (code & 4) diff += step;
        if (code & 2) diff += step >> 1;
        if (code & 1) diff += step >> 2;
        pred += (code & 8) ? -diff : diff;
        if (pred >  32767) pred =  32767;
        if (pred < -32768) pred = -32768;
        step_index += index_change[code & 7];
        if (step_index < 0)  step_index = 0;
        if (step_index > 88) step_index = 88;
        out[i] = pred;
        if (++pos == MUSIC_SAMPLES) rewind_music();
    }
    DCFlushRange(out, sizeof(bufs[0]));
    return out;
}


// called from the sound interrupt
static void need_more(s32 voice) {
    ASND_AddVoice(voice, fill(), sizeof(bufs[0]));
}


void music_init(const char *app_path) {
    const char *slash = app_path ? strrchr(app_path, '/') : NULL;
    char value[16] = "";

    if (slash && (size_t)(slash - app_path) < sizeof(save_path) - 16) {
        snprintf(save_path, sizeof(save_path), "%.*s/settings.txt", (int)(slash - app_path), app_path);
        FILE *f = fopen(save_path, "r");
        if (f) {
            if (fgets(value, sizeof(value), f) && strncmp(value, "music=off", 9) == 0) on = false;
            fclose(f);
        }
    }
    rewind_music();
    ASND_SetVoice(VOICE, VOICE_MONO_16BIT, MUSIC_RATE, 0, fill(), sizeof(bufs[0]), 0, 0, need_more);
    ASND_PauseVoice(VOICE, 1);
    paused = true;
}


void music_update(bool wanted) {
    int target = (wanted && on) ? VOLUME : 0;
    if (volume == target && paused == (target == 0)) return;

    if (volume < target) volume = volume + FADE > target ? target : volume + FADE;
    else                 volume = volume - FADE < target ? target : volume - FADE;
    ASND_ChangeVolumeVoice(VOICE, volume, volume);

    // fully stopped while silent, so a speed test has the Wii to itself
    if (paused != (volume == 0)) {
        paused = volume == 0;
        ASND_PauseVoice(VOICE, paused);
    }
}


bool music_is_on(void) { return on; }


void music_toggle(void) {
    on = !on;
    if (!save_path[0]) return;
    FILE *f = fopen(save_path, "w");
    if (!f) return;  // no card or it's locked. still works until you leave
    fprintf(f, "music=%s\n", on ? "on" : "off");
    fclose(f);
}
