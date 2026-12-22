// widgets.c

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "sound.h"
#include "widgets.h"

#define MAX_ITEMS 32

typedef struct { int id; float x, y, w, h; } Item;

static Item items[MAX_ITEMS];
static int  item_count;
static int  focus = -1;
static int  pressed = -1;
static unsigned int frame;


static int find_item(int id) {
    int i;
    for (i = 0; i < item_count; i++)
        if (items[i].id == id) return i;
    return -1;
}

static float gap(float a0, float a1, float b0, float b1) {
    if (b0 > a1) return b0 - a1;
    if (a0 > b1) return a0 - b1;
    return 0;
}

// picks the nearest item in a direction, preferring ones straight ahead
static int next_item(int from, int dx, int dy) {
    const Item *c = &items[from];
    float best = 1e9f;
    int i, found = from;
    for (i = 0; i < item_count; i++) {
        const Item *e = &items[i];
        float ahead, side, off;
        if (i == from) continue;
        if (dx) {
            ahead = dx > 0 ? e->x - (c->x + c->w) : c->x - (e->x + e->w);
            side  = gap(c->y, c->y + c->h, e->y, e->y + e->h);
            off   = fabsf(e->y + e->h / 2 - c->y - c->h / 2);
        } else {
            ahead = dy > 0 ? e->y - (c->y + c->h) : c->y - (e->y + e->h);
            side  = gap(c->x, c->x + c->w, e->x, e->x + e->w);
            off   = fabsf(e->x + e->w / 2 - c->x - c->w / 2);
        }
        if (ahead < -4) continue;
        float score = ahead + side * 3 + off * 0.4f;
        if (score < best) { best = score; found = i; }
    }
    return found;
}


void w_begin(const Input *in, bool pointer_only) {
    int i, over = -1;
    int old = focus;

    frame++;
    pressed = -1;

    // uses where things were last frame
    if (in->pointing) {
        for (i = 0; i < item_count; i++) {
            const Item *e = &items[i];
            if (in->x >= e->x && in->x < e->x + e->w && in->y >= e->y && in->y < e->y + e->h)
                over = i;
        }
    }

    if (pointer_only) {
        focus = over >= 0 ? items[over].id : -1;
    } else {
        int cur = find_item(focus);
        if (in->moved && over >= 0) {
            focus = items[over].id;
        } else if (cur >= 0) {
            if (in->left)  cur = next_item(cur, -1, 0);
            if (in->right) cur = next_item(cur, 1, 0);
            if (in->up)    cur = next_item(cur, 0, -1);
            if (in->down)  cur = next_item(cur, 0, 1);
            focus = items[cur].id;
        } else if (item_count > 0) {
            focus = items[0].id;
            old = focus;
        }
    }

    if (focus != old && focus >= 0) {
        sound_play(SND_MOVE);
        if (over >= 0 && items[over].id == focus) input_tick();
    }
    if (in->a && find_item(focus) >= 0) {
        pressed = focus;
        sound_play(focus == ID_DOCK_LEFT ? SND_BACK : SND_SELECT);
    }
    item_count = 0;
}


bool w_item(int id, float x, float y, float w, float h) {
    if (item_count < MAX_ITEMS) items[item_count++] = (Item){ id, x, y, w, h };
    return pressed == id;
}

bool w_focused(int id) { return focus == id; }

void w_focus(int id) {
    focus = id;
    pressed = -1;
    item_count = 0;
}


void w_background(void) {
    float w = gfx_width();
    gfx_rect(0, 0, w, 288, RGB(0xfbfdfc), RGB(0xf1f5f4));
    gfx_rect(0, 288, w, 192, RGB(0xf1f5f4), RGB(0xe6ecea));
}


void w_card(float x, float y, float w, float h, float r, bool selected) {
    float b = selected ? 5 : 3;
    GXColor edge = selected ? COL_LIT : COL_LINE;
    gfx_rrect(x - b, y - b, w + b * 2, h + b * 2, r + b, edge, edge);
    gfx_rrect(x, y, w, h, r, COL_WHITE, RGB(0xf4f8f7));
}


void w_text_fit(FontId font, float cx, float y, float size, float max_w, GXColor c, const char *s) {
    float w = gfx_text_width(font, size, s);
    if (w > max_w) size *= max_w / w;
    gfx_text(font, cx, y, size, c, ALIGN_CENTER, s);
}


bool w_tile(int id, float x, float y, float w, float h, TexId icon, const char *label) {
    bool hit = w_item(id, x, y, w, h);
    bool on = w_focused(id);
    float g = on ? 3 : 0;  // the selected tile grows a little
    w_card(x - g, y - g, w + g * 2, h + g * 2, 18, on);
    gfx_tex(icon, x + w / 2 - 32, y + h / 2 - 48, 64, 64, COL_GREEN);
    w_text_fit(FONT_BOLD, x + w / 2, y + h / 2 + 36, 18, w - 10, COL_INK, label);
    return hit;
}


bool w_option(int id, float x, float y, float w, float h, const char *label) {
    bool hit = w_item(id, x, y, w, h);
    w_card(x, y, w, h, 14, w_focused(id));
    gfx_text(FONT_BOLD, x + 20, y + h / 2, 18, COL_INK, ALIGN_LEFT, label);
    return hit;
}


void w_pointer(const Input *in) {
    if (!in->pointing) return;
    gfx_tex(TEX_POINTER_EDGE, in->x - 20, in->y - 20, 40, 40, COL_WHITE);
    gfx_tex(TEX_POINTER,      in->x - 20, in->y - 20, 40, 40, COL_LIT);
}


float w_trace_length(const Point *p, int n) {
    float len = 0;
    int i;
    for (i = 1; i < n; i++) len += hypotf(p[i].x - p[i - 1].x, p[i].y - p[i - 1].y);
    return len;
}

void w_trace(const Point *p, int n, float from, float to, float width, GXColor c) {
    float at = 0;
    int i;
    for (i = 1; i < n; i++) {
        float dx = p[i].x - p[i - 1].x, dy = p[i].y - p[i - 1].y;
        float len = hypotf(dx, dy);
        float a = (from - at) / len, b = (to - at) / len;
        at += len;
        if (b <= 0 || a >= 1) continue;
        if (a < 0) a = 0;
        if (b > 1) b = 1;
        gfx_line(p[i - 1].x + dx * a, p[i - 1].y + dy * a,
                 p[i - 1].x + dx * b, p[i - 1].y + dy * b, width, c);
        gfx_disc(p[i - 1].x + dx * a, p[i - 1].y + dy * a, width / 2, c);
        gfx_disc(p[i - 1].x + dx * b, p[i - 1].y + dy * b, width / 2, c);
    }
}


static bool dock_button(int id, float x, float w, const char *label, float fill) {
    const float y = 408, h = 48;
    bool hit = w_item(id, x, y, w, h);
    w_card(x, y, w, h, h / 2, w_focused(id));
    if (fill > 0) {
        gfx_clip(x, y, w * fill, h);
        gfx_rrect(x, y, w, h, h / 2, RGB(0xa9e8bd), RGB(0xa9e8bd));
        gfx_no_clip();
    }
    gfx_text(FONT_BOLD, x + w / 2, y + h / 2, 18, COL_INK, ALIGN_CENTER, label);
    return hit;
}


int w_dock(const char *left, const char *right, const char *line1, const char *line2, float fill) {
    const float W = gfx_width(), c = W / 2, y = DOCK_Y;
    const Point beat[] = {
        { 0, y }, { c - 98, y }, { c - 88, y - 6 }, { c - 78, y }, { c - 58, y },
        { c - 49, y - 17 }, { c - 36, y + 9 }, { c - 27, y }, { c + 13, y },
        { c + 23, y - 5 }, { c + 33, y }, { W, y }
    };
    const int n = sizeof(beat) / sizeof(beat[0]);
    int i, hit = 0;

    // the bar stays put while a page opens above it
    gfx_reset_transform();
    for (i = 1; i < n; i++)
        gfx_under(beat[i - 1].x, beat[i - 1].y, beat[i].x, beat[i].y, 480, RGB(0xdfe7e5));
    w_trace(beat, n, 0, 1e6f, 4, COL_LIT);

    // a pulse runs along the line every few seconds
    float at = (frame % 360) * (W + 200) / 90.0f - 90;
    if (at < W + 90) w_trace(beat, n, at, at + 90, 5, RGB(0x0f6e2e));

    if (left  && dock_button(ID_DOCK_LEFT, MARGIN, 128, left, fill)) hit = 1;
    if (right && dock_button(ID_DOCK_RIGHT, W - MARGIN - 128, 128, right, 0)) hit = 2;

    if (line1 && line2) {
        w_text_fit(FONT_BOLD, c, 423, 18, W - 360, COL_SOFT, line1);
        w_text_fit(FONT_BOLD, c, 445, 18, W - 360, COL_SOFT, line2);
    } else if (line1) {
        w_text_fit(FONT_BOLD, c, 434, 18, W - 360, COL_SOFT, line1);
    }
    return hit;
}


void w_dock_clock(void) {
    char clock[16], date[24];
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    int hour = t->tm_hour % 12;
    strftime(date, sizeof(date), "%a, %b ", t);
    snprintf(date + strlen(date), sizeof(date) - strlen(date), "%d", t->tm_mday);
    snprintf(clock, sizeof(clock), "%d:%02d %s", hour ? hour : 12, t->tm_min,
             t->tm_hour < 12 ? "AM" : "PM");
    gfx_text(FONT_TITLE, gfx_width() / 2, 424, 28, COL_INK, ALIGN_CENTER, clock);
    gfx_text(FONT_BOLD, gfx_width() / 2, 449, 17, COL_SOFT, ALIGN_CENTER, date);
}
