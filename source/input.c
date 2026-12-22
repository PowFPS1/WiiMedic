// input.c

#include <math.h>
#include <string.h>
#include <wiiuse/wpad.h>

#include "gfx.h"
#include "input.h"

#define REPEAT_DELAY 24  // frames before a held direction repeats
#define REPEAT_RATE  6

enum { DIR_UP = 1, DIR_DOWN = 2, DIR_LEFT = 4, DIR_RIGHT = 8 };

static int   pointer_chan = -1;
static float last_x, last_y;
static int   tick_frames, tick_chan;


void input_init(void) {
    int i;
    PAD_Init();
    WPAD_Init();
    WPAD_SetDataFormat(WPAD_CHAN_ALL, WPAD_FMT_BTNS_ACC_IR);
    for (i = 0; i < 4; i++) WPAD_SetVRes(i, 640, 480);
}


static int held_directions(void) {
    int i, d = 0;
    for (i = 0; i < 4; i++) {
        u32 w = WPAD_ButtonsHeld(i);
        u16 g = PAD_ButtonsHeld(i);
        s8 x = PAD_StickX(i), y = PAD_StickY(i);
        u32 type;
        bool classic = WPAD_Probe(i, &type) == WPAD_ERR_NONE && type == WPAD_EXP_CLASSIC;

        // extensions share the same bits, so check which one it is first
        if ((w & WPAD_BUTTON_UP)    || (g & PAD_BUTTON_UP)    || y >  50) d |= DIR_UP;
        if ((w & WPAD_BUTTON_DOWN)  || (g & PAD_BUTTON_DOWN)  || y < -50) d |= DIR_DOWN;
        if ((w & WPAD_BUTTON_LEFT)  || (g & PAD_BUTTON_LEFT)  || x < -50) d |= DIR_LEFT;
        if ((w & WPAD_BUTTON_RIGHT) || (g & PAD_BUTTON_RIGHT) || x >  50) d |= DIR_RIGHT;
        if (classic) {
            if (w & WPAD_CLASSIC_BUTTON_UP)    d |= DIR_UP;
            if (w & WPAD_CLASSIC_BUTTON_DOWN)  d |= DIR_DOWN;
            if (w & WPAD_CLASSIC_BUTTON_LEFT)  d |= DIR_LEFT;
            if (w & WPAD_CLASSIC_BUTTON_RIGHT) d |= DIR_RIGHT;
        }
    }
    return d;
}


void input_poll(Input *in) {
    static int prev, held_frames;
    int i;

    memset(in, 0, sizeof(*in));
    WPAD_ScanPads();
    in->gc_pads = PAD_ScanPads();

    for (i = 0; i < 4; i++) {
        u32 w = WPAD_ButtonsDown(i);
        u16 g = PAD_ButtonsDown(i);
        u32 type;
        if ((w & WPAD_BUTTON_A)    || (g & PAD_BUTTON_A))     in->a = true;
        if ((w & WPAD_BUTTON_B)    || (g & PAD_BUTTON_B))     in->b = true;
        if ((w & WPAD_BUTTON_HOME) || (g & PAD_BUTTON_START)) in->home = true;
        if (WPAD_Probe(i, &type) == WPAD_ERR_NONE && type == WPAD_EXP_CLASSIC) {
            if (w & WPAD_CLASSIC_BUTTON_A)    in->a = true;
            if (w & WPAD_CLASSIC_BUTTON_B)    in->b = true;
            if (w & WPAD_CLASSIC_BUTTON_HOME) in->home = true;
        }
    }

    int dirs = held_directions();
    if (dirs != prev) held_frames = 0;
    else if (dirs)    held_frames++;
    bool fire = dirs && (held_frames == 0 || (held_frames >= REPEAT_DELAY &&
                         (held_frames - REPEAT_DELAY) % REPEAT_RATE == 0));
    prev = dirs;
    if (fire) {
        in->up    = dirs & DIR_UP;
        in->down  = dirs & DIR_DOWN;
        in->left  = dirs & DIR_LEFT;
        in->right = dirs & DIR_RIGHT;
    }

    // keep following the same remote while it's still aimed at the screen
    ir_t ir;
    int found = -1;
    for (i = 0; i < 4 && found < 0; i++) {
        int chan = (pointer_chan >= 0 ? pointer_chan + i : i) % 4;
        WPAD_IR(chan, &ir);
        if (ir.valid) found = chan;
    }
    pointer_chan = found;
    if (found >= 0) {
        in->pointing = true;
        in->x = ir.x * gfx_width() / 640.0f;
        in->y = ir.y;
        // a resting hand shakes a little, that shouldn't steal the D-pad's choice
        if (fabsf(in->x - last_x) + fabsf(in->y - last_y) > 2.0f) {
            in->moved = true;
            last_x = in->x;
            last_y = in->y;
        }
    }

    if (tick_frames > 0 && --tick_frames == 0) WPAD_Rumble(tick_chan, 0);
}


void input_tick(void) {
    if (pointer_chan < 0) return;
    if (tick_frames > 0 && tick_chan != pointer_chan) WPAD_Rumble(tick_chan, 0);
    tick_chan   = pointer_chan;
    tick_frames = 2;
    WPAD_Rumble(tick_chan, 1);
}


void input_stop_rumble(void) {
    int i;
    tick_frames = 0;
    for (i = 0; i < 4; i++) {
        WPAD_Rumble(i, 0);
        PAD_ControlMotor(i, PAD_MOTOR_STOP);
    }
}
