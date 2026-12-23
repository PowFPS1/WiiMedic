// pads.c
// live controller test. buttons light up while held and stay marked after, so
// you can see what's left to try. sticks leave a trail to show their range.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wiiuse/wpad.h>

#include "controller_test.h"
#include "pads.h"
#include "sound.h"
#include "system_info.h"
#include "widgets.h"

#define HOLD_FRAMES  72      // how long B is held to leave
#define TRAIL_MAX    180
#define STICK_FULL   100.0f  // roughly what a good stick reaches
#define REST_FRAMES  45
#define DRIFT_LIMIT  8

typedef struct { u32 mask; float x, y, w, h; const char *label; } Button;

// positions are on a 400x236 drawing. h = 0 means round, w is the radius
static const Button gc_buttons[] = {
    { PAD_TRIGGER_L,    52,   8, 74, 26, "L" }, { PAD_TRIGGER_R,   274,   8, 74, 26, "R" },
    { PAD_TRIGGER_Z,   214,  12, 48, 22, "Z" }, { PAD_BUTTON_A,    312, 102, 23,  0, "A" },
    { PAD_BUTTON_B,    274, 130, 13,  0, "B" }, { PAD_BUTTON_Y,    290,  58, 44, 17, "Y" },
    { PAD_BUTTON_X,    342,  82, 17, 44, "X" }, { PAD_BUTTON_START, 200, 98, 10,  0, "" },
    { PAD_BUTTON_UP,   140.5f, 127.5f, 15, 15, "" }, { PAD_BUTTON_DOWN,  140.5f, 157.5f, 15, 15, "" },
    { PAD_BUTTON_LEFT, 125.5f, 142.5f, 15, 15, "" }, { PAD_BUTTON_RIGHT, 155.5f, 142.5f, 15, 15, "" },
};
#define GC_COUNT 12

// and these on a 150x230 one
static const Button wm_buttons[] = {
    { WPAD_BUTTON_A,     75,  80, 13,  0, "A" }, { WPAD_BUTTON_B,      8,  66, 30, 42, "B" },
    { WPAD_BUTTON_1,     75, 163, 10,  0, "1" }, { WPAD_BUTTON_2,     75, 190, 10,  0, "2" },
    { WPAD_BUTTON_MINUS, 59, 115,  7,  0, "-" }, { WPAD_BUTTON_PLUS,  91, 115,  7,  0, "+" },
    { WPAD_BUTTON_HOME,  75, 115,  7,  0, "" },
    { WPAD_BUTTON_UP,   68.5f, 16.5f, 13, 13, "" }, { WPAD_BUTTON_DOWN,  68.5f, 42.5f, 13, 13, "" },
    { WPAD_BUTTON_LEFT, 55.5f, 29.5f, 13, 13, "" }, { WPAD_BUTTON_RIGHT, 81.5f, 29.5f, 13, 13, "" },
};
#define WM_COUNT 11

static const Button nunchuk_buttons[] = {
    { WPAD_NUNCHUK_BUTTON_C, 128, 108,  8,  0, "C" },
    { WPAD_NUNCHUK_BUTTON_Z, 115, 122, 26, 20, "Z" },
};

typedef struct {
    Point trail[TRAIL_MAX];
    int   count, next;
    float reach;
    int   rest_x, rest_y, rest_frames;
} Stick;

static u32   seen_gc[4], seen_wm[4], seen_nun[4];
static Stick sticks[4];
static int   gc_port, wm_chan;
static int   hold;
static u32   gc_connected;
static u32   old_gc[4], old_wm[4];  // still held from the menu, so not a test


void pads_open(void) {
    int i;
    for (i = 0; i < 4; i++) {
        old_gc[i] = PAD_ButtonsHeld(i);
        old_wm[i] = WPAD_ButtonsHeld(i);
    }
    memset(seen_gc, 0, sizeof(seen_gc));
    memset(seen_wm, 0, sizeof(seen_wm));
    memset(seen_nun, 0, sizeof(seen_nun));
    memset(sticks, 0, sizeof(sticks));
    gc_port = wm_chan = 0;
    gc_connected = 0;
    hold = 0;
}

void pads_close(void) { input_stop_rumble(); }


static int count_seen(const Button *b, int n, u32 seen) {
    int i, c = 0;
    for (i = 0; i < n; i++)
        if (seen & b[i].mask) c++;
    return c;
}


static void draw_buttons(const Button *b, int n, u32 held, u32 seen, float ox, float oy, float k) {
    int i;
    for (i = 0; i < n; i++, b++) {
        GXColor edge = RGB(0x9fafac), fill = RGB(0xe8eeec);
        float cx, cy, e = 2.0f;
        if (seen & b->mask) { edge = COL_GREEN;     fill = RGB(0xdff5e6); }
        if (held & b->mask) { edge = RGB(0x0f6e2e); fill = COL_LIT; }

        if (b->h == 0) {
            cx = ox + b->x * k;
            cy = oy + b->y * k;
            gfx_disc(cx, cy, b->w * k + e / 2, edge);
            gfx_disc(cx, cy, b->w * k - e / 2, fill);
        } else {
            float x = ox + b->x * k, y = oy + b->y * k, w = b->w * k, h = b->h * k;
            float r = (w < h ? w : h) * (b->label[0] ? 0.42f : 0.22f);
            cx = x + w / 2;
            cy = y + h / 2;
            gfx_rrect(x - e / 2, y - e / 2, w + e, h + e, r + e / 2, edge, edge);
            gfx_rrect(x + e / 2, y + e / 2, w - e, h - e, r - e / 2, fill, fill);
        }
        if (b->label[0])
            gfx_text(FONT_BOLD, cx, cy, 14 * (k > 1 ? k : 1), COL_INK, ALIGN_CENTER, b->label);
    }
}


static void ring(float x, float y, float r, GXColor edge, GXColor fill) {
    gfx_disc(x, y, r + 1.2f, edge);
    gfx_disc(x, y, r - 1.2f, fill);
}


// keeps the last few seconds of movement, and spots a stick that settled off centre
static void track_stick(Stick *s, int x, int y) {
    float px = x / STICK_FULL, py = -y / STICK_FULL;
    float len = hypotf(px, py);
    const Point *last = &s->trail[(s->next + TRAIL_MAX - 1) % TRAIL_MAX];

    if (len > 1) { px /= len; py /= len; }
    if (s->count == 0 || hypotf(last->x - px, last->y - py) > 0.03f) {
        s->trail[s->next] = (Point){ px, py };
        s->next = (s->next + 1) % TRAIL_MAX;
        if (s->count < TRAIL_MAX) s->count++;
    }
    if (len > s->reach) s->reach = len;

    if (abs(x - s->rest_x) <= 1 && abs(y - s->rest_y) <= 1) {
        if (s->rest_frames < 9999) s->rest_frames++;
    } else {
        s->rest_x = x;
        s->rest_y = y;
        s->rest_frames = 0;
    }
}


static void stick_status(const Stick *s, int x, int y, char *out, int size) {
    int off = (int)(sqrtf((float)(x * x + y * y)) + 0.5f);
    if (off > DRIFT_LIMIT && off < 45 && s->rest_frames > REST_FRAMES)
        snprintf(out, size, "Drifting if you let go");
    else if (off > DRIFT_LIMIT)
        snprintf(out, size, "Reach %d%%", (int)(s->reach * 100 + 0.5f));
    else if (s->reach > 0.5f)
        snprintf(out, size, "Returns to center");
    else
        snprintf(out, size, "Move the stick in a circle");
}


static void draw_trail(const Stick *s, float cx, float cy, float r) {
    int i;
    for (i = 1; i < s->count; i++) {
        const Point *a = &s->trail[(s->next + TRAIL_MAX - s->count + i - 1) % TRAIL_MAX];
        const Point *b = &s->trail[(s->next + TRAIL_MAX - s->count + i) % TRAIL_MAX];
        gfx_line(cx + a->x * r, cy + a->y * r, cx + b->x * r, cy + b->y * r, 2.5f, COL_LIT);
    }
}


static float clamp1(float v) { return v > 1 ? 1 : v < -1 ? -1 : v; }


static void draw_gamecube(float x, float y, float w, float h, float shake) {
    char text[48];
    bool on = gc_connected & (1 << gc_port);
    u32 held = on ? PAD_ButtonsHeld(gc_port) : 0;
    Stick *s = &sticks[gc_port];
    int sx = 0, sy = 0, cx = 0, cy = 0;

    w_card(x, y, w, h, 18, false);
    snprintf(text, sizeof(text), "GameCube, port %d", gc_port + 1);
    gfx_text(FONT_BOLD, x + 16, y + 22, 18, COL_INK, ALIGN_LEFT, on ? text : "GameCube");

    if (on) {
        int n = count_seen(gc_buttons, GC_COUNT, seen_gc[gc_port]);
        sx = PAD_StickX(gc_port);    sy = PAD_StickY(gc_port);
        cx = PAD_SubStickX(gc_port); cy = PAD_SubStickY(gc_port);
        track_stick(s, sx, sy);
        if (n == GC_COUNT) snprintf(text, sizeof(text), "All buttons work");
        else               snprintf(text, sizeof(text), "%d of %d tested", n, GC_COUNT);
        gfx_text(FONT_BODY, x + w - 16, y + 22, 18, COL_SOFT, ALIGN_RIGHT, text);
    }

    // fit the drawing between the two lines of text
    float k = (w - 28) / 400;
    if (k > (h - 80) / 232) k = (h - 80) / 232;
    float ox = x + (w - 400 * k) / 2 + shake, oy = y + 38 + (h - 78 - 232 * k) / 2;

    gfx_tex(TEX_GC_EDGE, ox, oy, 400 * k, 240 * k, COL_LINE);
    gfx_tex(TEX_GC_BODY, ox, oy, 400 * k, 240 * k, COL_WHITE);

    ring(ox + 84 * k, oy + 98 * k, 38 * k, RGB(0x9fafac), RGB(0xeef3f2));
    if (on) draw_trail(s, ox + 84 * k, oy + 98 * k, 30 * k);
    ring(ox + (84 + clamp1(sx / STICK_FULL) * 30) * k, oy + (98 - clamp1(sy / STICK_FULL) * 30) * k,
         17 * k, COL_INK, COL_WHITE);
    ring(ox + 232 * k, oy + 154 * k, 25 * k, RGB(0x9fafac), RGB(0xfff3c9));
    ring(ox + (232 + clamp1(cx / STICK_FULL) * 14) * k, oy + (154 - clamp1(cy / STICK_FULL) * 14) * k,
         12 * k, COL_INK, RGB(0xffd640));

    draw_buttons(gc_buttons, GC_COUNT, held, seen_gc[gc_port], ox, oy, k);
    gfx_text(FONT_BOLD, ox + 200 * k, oy + 121 * k, 14, COL_INK, ALIGN_CENTER, "Start");

    if (on) {
        // how far the analog triggers are pressed, under L and R
        float tl = PAD_TriggerL(gc_port) / 200.0f, tr = PAD_TriggerR(gc_port) / 200.0f;
        gfx_rrect(ox + 56 * k,  oy + 0, 66 * k, 4, 2, COL_LINE, COL_LINE);
        gfx_rrect(ox + 278 * k, oy + 0, 66 * k, 4, 2, COL_LINE, COL_LINE);
        if (tl > 0.05f) gfx_rrect(ox + 56 * k,  oy, 66 * k * clamp1(tl), 4, 2, COL_GREEN, COL_GREEN);
        if (tr > 0.05f) gfx_rrect(ox + 278 * k, oy, 66 * k * clamp1(tr), 4, 2, COL_GREEN, COL_GREEN);

        snprintf(text, sizeof(text), "Stick %d, %d", sx, sy);
        gfx_text(FONT_BODY, x + 16, y + h - 20, 18, COL_SOFT, ALIGN_LEFT, text);
        stick_status(s, sx, sy, text, sizeof(text));
        gfx_text(FONT_BODY, x + w - 16, y + h - 20, 18, COL_SOFT, ALIGN_RIGHT, text);
    } else {
        gfx_text(FONT_BODY, x + w / 2, y + h - 20, 18, COL_SOFT, ALIGN_CENTER,
                 is_wii_u() ? "A Wii U has no GameCube ports" : "Plug in a controller to test it");
    }
}


static void draw_wiimote(float x, float y, float w, float h, float shake) {
    char text[48];
    u32 type = WPAD_EXP_NONE;
    bool on = WPAD_Probe(wm_chan, &type) == WPAD_ERR_NONE;
    u32 held = on ? WPAD_ButtonsHeld(wm_chan) : 0;
    bool nunchuk = on && type == WPAD_EXP_NUNCHUK;

    w_card(x, y, w, h, 18, false);
    // the full name doesn't fit next to the count on 4:3
    snprintf(text, sizeof(text), w < 190 ? "Remote %d" : "Wii Remote %d", wm_chan + 1);
    gfx_text(FONT_BOLD, x + 12, y + 22, 18, COL_INK, ALIGN_LEFT, on ? text : "Wii Remote");
    if (on) {
        snprintf(text, sizeof(text), "%d/%d", count_seen(wm_buttons, WM_COUNT, seen_wm[wm_chan]), WM_COUNT);
        gfx_text(FONT_BODY, x + w - 12, y + 22, 18, COL_SOFT, ALIGN_RIGHT, text);
    }

    float k = (h - 80) / 230;
    if (k > (w - 12) / 150) k = (w - 12) / 150;
    float ox = x + (w - 150 * k) / 2 + shake, oy = y + 38 + (h - 78 - 230 * k) / 2;

    gfx_rrect(ox + 46.5f * k, oy + 4.5f * k, 57 * k, 221 * k, 11 * k, COL_LINE, COL_LINE);
    gfx_rrect(ox + 49.5f * k, oy + 7.5f * k, 51 * k, 215 * k,  9 * k, COL_WHITE, COL_WHITE);
    draw_buttons(wm_buttons, WM_COUNT, held, seen_wm[wm_chan], ox, oy, k);

    if (nunchuk) {
        WPADData *d = WPAD_Data(wm_chan);
        float nx = 0, ny = 0;
        if (d) {
            nx = clamp1((d->exp.nunchuk.js.pos.x - d->exp.nunchuk.js.center.x) / STICK_FULL);
            ny = clamp1((d->exp.nunchuk.js.pos.y - d->exp.nunchuk.js.center.y) / STICK_FULL);
        }
        ring(ox + 128 * k, oy + 74 * k, 18 * k, RGB(0x9fafac), RGB(0xeef3f2));
        ring(ox + (128 + nx * 10) * k, oy + (74 - ny * 10) * k, 9 * k, COL_INK, COL_WHITE);
        draw_buttons(nunchuk_buttons, 2, held, seen_nun[wm_chan], ox, oy, k);
    }

    if (on) {
        snprintf(text, sizeof(text), "%u of 4", battery_raw_to_bars(WPAD_BatteryLevel(wm_chan)));
        gfx_text(FONT_BOLD, x + 12, y + h - 20, 18, COL_INK, ALIGN_LEFT, "Battery");
        gfx_text(FONT_BODY, x + w - 12, y + h - 20, 18, COL_SOFT, ALIGN_RIGHT, text);
    } else {
        gfx_text(FONT_BODY, x + w / 2, y + h - 20, 18, COL_SOFT, ALIGN_CENTER, "Not connected");
    }
}


bool pads_draw(const Input *in) {
    const float W = gfx_width(), gap = 16, y = 26, h = 338;
    const float left = (W - MARGIN * 2 - gap) * 0.29f;
    static unsigned int frame;
    bool b_held = false, gc_rumble = false, wm_rumble = false;
    bool leave = false;
    int i;

    frame++;

    for (i = 0; i < 4; i++) {
        u32 type;
        u32 g = PAD_ButtonsHeld(i), w = WPAD_ButtonsHeld(i);
        bool nunchuk = WPAD_Probe(i, &type) == WPAD_ERR_NONE && type == WPAD_EXP_NUNCHUK;

        old_gc[i] &= g;
        old_wm[i] &= w;
        g &= ~old_gc[i];
        w &= ~old_wm[i];

        // whichever controller was used last is the one on screen
        if (PAD_ButtonsDown(i) || abs(PAD_StickX(i)) > 50 || abs(PAD_StickY(i)) > 50) gc_port = i;
        if (WPAD_ButtonsDown(i)) wm_chan = i;

        if ((g & ~seen_gc[i]) || (w & 0xffff & ~seen_wm[i])) sound_play(SND_HIT);
        seen_gc[i] |= g;
        seen_wm[i] |= w & 0xffff;
        if (nunchuk) seen_nun[i] |= w;

        if ((g & PAD_BUTTON_B) || (w & WPAD_BUTTON_B)) b_held = true;
        if (g & PAD_BUTTON_A) gc_rumble = gc_rumble || i == gc_port;
        if (w & WPAD_BUTTON_A) wm_rumble = wm_rumble || i == wm_chan;
        PAD_ControlMotor(i, (g & PAD_BUTTON_A) ? PAD_MOTOR_RUMBLE : PAD_MOTOR_STOP);
        WPAD_Rumble(i, (w & WPAD_BUTTON_A) ? 1 : 0);
    }

    // a pad can miss a frame now and then, so only drop it after a while
    static int missing[4];
    for (i = 0; i < 4; i++) {
        if (in->gc_pads & (1 << i)) { gc_connected |= 1 << i; missing[i] = 0; }
        else if (++missing[i] > 20) gc_connected &= ~(1 << i);
    }
    // show one that's plugged in if the current port is empty
    if (!(gc_connected & (1 << gc_port))) {
        for (i = 0; i < 4; i++)
            if (gc_connected & (1 << i)) { gc_port = i; break; }
    }

    float jitter = (frame / 2 % 2) ? 1.5f : -1.5f;
    draw_wiimote(MARGIN, y, left, h, wm_rumble ? jitter : 0);
    draw_gamecube(MARGIN + left + gap, y, W - MARGIN * 2 - gap - left, h, gc_rumble ? jitter : 0);

    hold = b_held ? hold + 1 : 0;
    if (hold >= HOLD_FRAMES) {
        sound_play(SND_BACK);
        leave = true;
    }
    if (w_dock("Back", NULL, "Hold B to leave", "Hold A to rumble", (float)hold / HOLD_FRAMES) == 1)
        leave = true;
    return leave;
}
