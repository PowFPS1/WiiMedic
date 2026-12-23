// screens.c
// the 2.0 screens: home, loading, results, questions and exit

#include <gccore.h>
#include <ogc/lwp.h>
#include <stdio.h>
#include <string.h>

#include "input.h"
#include "ios_check.h"
#include "music.h"
#include "nand_health.h"
#include "network_test.h"
#include "pads.h"
#include "report.h"
#include "screens.h"
#include "share.h"
#include "sound.h"
#include "storage_test.h"
#include "system_info.h"
#include "ui_common.h"
#include "update.h"
#include "widgets.h"

typedef enum { PAGE_HOME, PAGE_RUN, PAGE_RESULT, PAGE_PADS, PAGE_EXIT, PAGE_SUMMARY, PAGE_SHARE } Page;

typedef struct {
    const char *name, *title;
    TexId icon;
    void (*run)(void);  // NULL = the live controller test
} Check;

// same order as CheckId
static const Check checks[CHECK_COUNT] = {
    { "System",      "System",      TEX_ICON_SYSTEM,  run_system_info  },
    { "Wii memory",  "Wii memory",  TEX_ICON_NAND,    run_nand_health  },
    { "IOS",         "IOS",         TEX_ICON_IOS,     run_ios_check    },
    { "SD and USB",  "SD and USB",  TEX_ICON_STORAGE, run_storage_test },
    { "Controllers", "Controllers", TEX_ICON_PADS,    NULL             },
    { "Internet",    "Internet",    TEX_ICON_NET,     run_network_test },
};
static const Check everything = { "", "Check my Wii", TEX_CROSS, run_report_generator };

#define ID_ALL       100
#define OPEN_FRAMES  14
#define MIN_LOADING  45      // so quick checks don't just flash past

static Page         page = PAGE_HOME;
static const Check *current;
static int          home_id = ID_ALL;
static int          page_frames;
static struct { float x, y, w, h; } from;  // the tile the page opens out of
static bool         zooming;
static bool         from_summary;  // the open page goes back to the results, not home
static int          summary_id;

static volatile bool leaving = false;
static volatile LeaveTo leave_to;


void screens_ask_leave(LeaveTo to) {
    leave_to = to;
    leaving  = true;
}


static void go(Page p, int focus_id) {
    page = p;
    page_frames = 0;
    w_focus(focus_id);
}


static void go_back(void) {
    if (from_summary) go(PAGE_SUMMARY, summary_id);
    else              go(PAGE_HOME, home_id);
}

static void open_zoom(float x, float y, float w, float h) {
    from.x = x; from.y = y; from.w = w; from.h = h;
    zooming = true;
}


// ---------------------------------------------------------------- running checks

static lwp_t         job_thread;
static volatile bool job_done;

static void *job_main(void *arg) {
    ((const Check *)arg)->run();
    job_done = true;
    return NULL;
}

static void start_job(const Check *c) {
    char msg[64];
    current = c;
    if (c != &everything) ui_start_page(c - checks);  // the full check picks its own pages
    snprintf(msg, sizeof(msg), "Checking %s", c->title);
    ui_spin_start(c == &everything ? "Checking your Wii" : msg);
    job_done = false;
    // lower priority than drawing, so the screen keeps moving
    if (LWP_CreateThread(&job_thread, job_main, (void *)c, NULL, 64 * 1024, 40) < 0) {
        ui_draw_err("Couldn't start this check, try again.");
        job_thread = LWP_THREAD_NULL;
        job_done = true;
    }
    go(PAGE_RUN, -1);
}


// ---------------------------------------------------------------- home

static void open_from(int id, float x, float y, float w, float h) {
    home_id = id;
    from_summary = false;
    open_zoom(x, y, w, h);
    if (id == ID_ALL) {
        start_job(&everything);
    } else if (checks[id].run) {
        start_job(&checks[id]);
    } else {
        pads_open();
        go(PAGE_PADS, -1);
    }
}

static void draw_home(const Input *in) {
    const float W = gfx_width(), gap = 16, y = 26, h = 338;
    const float unit = (W - MARGIN * 2 - gap * 3) / 4.35f;
    const float big = unit * 1.35f - 6;
    const float th = (h - gap) / 2;
    int i, hit = -1;
    float hx = 0, hy = 0;

    bool all = w_item(ID_ALL, MARGIN, y, big, h);
    if (w_focused(ID_ALL)) {
        gfx_rrect(MARGIN - 9, y - 9, big + 18, h + 18, 27, COL_LIT, COL_LIT);
        gfx_rrect(MARGIN - 4, y - 4, big + 8, h + 8, 22, COL_WHITE, COL_WHITE);
    } else {
        gfx_rrect(MARGIN - 3, y - 3, big + 6, h + 6, 21, COL_LINE, COL_LINE);
    }
    gfx_rrect(MARGIN, y, big, h, 18, RGB(0x3cc668), COL_GREEN);
    float cx = MARGIN + big / 2, s = big < 150 ? 100 : 118;
    gfx_tex(TEX_CROSS,       cx - s / 2, y + 122 - s / 2, s, s, COL_WHITE);
    gfx_tex(TEX_CROSS_PULSE, cx - s / 2, y + 122 - s / 2, s, s, COL_GREEN);
    w_text_fit(FONT_TITLE, cx, y + 214, 26, big - 16, COL_WHITE, "Check my Wii");
    w_text_fit(FONT_BOLD,  cx, y + 254, 17, big - 16, COL_WHITE, "Runs every check");
    w_text_fit(FONT_BOLD,  cx, y + 276, 17, big - 16, COL_WHITE, "and saves a report");

    // the selected tile goes last so it sits on top
    int pass;
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < CHECK_COUNT; i++) {
            float tx = MARGIN + unit * 1.35f + gap + (i % 3) * (unit + gap);
            float ty = y + (i / 3) * (th + gap);
            if (w_focused(i) != (pass == 1)) continue;
            if (w_tile(i, tx, ty, unit, th, checks[i].icon, checks[i].name)) {
                hit = i;
                hx = tx;
                hy = ty;
            }
        }
    }

    int dock = w_dock("Exit", music_is_on() ? "Music on" : "Music off", NULL, NULL, 0);
    w_dock_clock();

    if (dock == 2) music_toggle();
    if (all)              open_from(ID_ALL, MARGIN, y, big, h);
    else if (hit >= 0)    open_from(hit, hx, hy, unit, th);
    else if (dock == 1 || in->home) go(PAGE_EXIT, 0);
}


// ---------------------------------------------------------------- loading

static void draw_question(const Choice *c) {
    const float w = 440, x = (gfx_width() - w) / 2;
    int i;
    gfx_text(FONT_TITLE, x, 80, 28, COL_INK, ALIGN_LEFT, c->title);
    gfx_text(FONT_BODY,  x, 112, 18, COL_SOFT, ALIGN_LEFT, c->detail);
    for (i = 0; i < c->count; i++) {
        if (w_option(i, x, 140 + i * 70, w, 54, c->options[i])) {
            ui_answer_choice(i);
            w_focus(-1);
        }
    }
    w_dock(NULL, NULL, NULL, NULL, 0);
}

static void draw_loading(void) {
    const float W = gfx_width(), x = MARGIN, y = 190;
    static const float dx[] = { 40, 10, 10, 14, 12, 14, 11 };
    static const float dy[] = { 0, -14, 14, 0, -58, 104, -46 };
    Point p[6 * 8 + 1];
    char msg[64], *text = msg;
    int n = 0, i, j, step = 0, steps = 0;
    float k = (W - MARGIN * 2) / (6 * 133.0f), px = x, py = y;

    // six beats, one for each check
    p[n++] = (Point){ px, py };
    for (i = 0; i < 6; i++) {
        for (j = 0; j < 7; j++) {
            px += dx[j] * k;
            py += dy[j];
            p[n++] = (Point){ px, py };
        }
        px += 22 * k;
        p[n++] = (Point){ px, py };
    }
    float len = w_trace_length(p, n);

    ui_get_message(msg, sizeof(msg));
    if (sscanf(msg, "[%d/%d]", &step, &steps) == 2 && steps > 0) {
        text = strchr(msg, ']') + 1;
        while (*text == ' ') text++;
    }
    w_text_fit(FONT_TITLE, W / 2, 80, 28, W - MARGIN * 2, COL_INK, text);
    w_trace(p, n, 0, len, 5, RGB(0xd3dddb));
    if (steps > 0) {
        // fill up to the current check, and pulse through it
        float a = len * (step - 1) / steps, b = len * step / steps;
        float t = (page_frames % 60) / 60.0f;
        w_trace(p, n, 0, a, 6, COL_LIT);
        w_trace(p, n, a, a + (b - a) * t, 6, COL_LIT);
        char count[24];
        snprintf(count, sizeof(count), "%d of %d", step, steps);
        gfx_text(FONT_BODY, W / 2, 300, 18, COL_SOFT, ALIGN_CENTER, count);
    } else {
        float at = (page_frames % 100) / 100.0f * (len + 260) - 260;
        w_trace(p, n, at < 0 ? 0 : at, at + 260, 6, COL_LIT);
    }
    w_dock(NULL, NULL, leaving ? "Closing after this check" : NULL, NULL, 0);
}


// ---------------------------------------------------------------- results

#define TEXT_SIZE   17
#define LINE_H      24
#define VIEW_Y      74
#define VIEW_H      302
#define MAX_LINES   400

// rows wrapped to fit the screen. text points into a buffer of its own
typedef struct { const Row *row; int first; float y, h; } Line;

static Line  lines[MAX_LINES];
static int   line_count;
static char  wrapped[16 * 1024];
static int   wrapped_len;
static float content_h, scroll, scroll_to;

static int add_text(const char *s, int len) {
    int at = wrapped_len;
    if (at + len + 1 > (int)sizeof(wrapped)) return -1;
    memcpy(wrapped + at, s, len);
    wrapped[at + len] = '\0';
    wrapped_len += len + 1;
    return at;
}

static void add_line(const Row *r, const char *s, int len, float h) {
    int at = add_text(s, len);
    if (line_count == MAX_LINES || at < 0) return;
    lines[line_count++] = (Line){ r, at, content_h, h };
    content_h += h;
}

static void layout_results(void) {
    const float max_w = gfx_width() - MARGIN * 2 - 50;
    int i;
    line_count = wrapped_len = 0;
    content_h = scroll = scroll_to = 0;

    for (i = 0; i < ui_row_count(); i++) {
        const Row *r = ui_row(i);
        if (r->type == ROW_BLANK) {
            // one gap is enough, and none at the top
            if (line_count && lines[line_count - 1].row->type != ROW_BLANK) add_line(r, "", 0, 8);
        } else if (r->type == ROW_SECTION) {
            add_line(r, r->text, strlen(r->text), line_count ? 44 : 32);
        } else if (r->type >= ROW_OK && r->type <= ROW_INFO) {
            // wrap at spaces
            const char *s = r->text;
            while (*s) {
                char tmp[160];
                int n = strlen(s), fit = 0, k;
                for (k = 1; k <= n; k++) {
                    if (k < n && s[k] != ' ') continue;
                    memcpy(tmp, s, k);
                    tmp[k] = '\0';
                    if (fit && gfx_text_width(FONT_BODY, TEXT_SIZE, tmp) > max_w) break;
                    fit = k;
                }
                add_line(r, s, fit, LINE_H + 2);
                s += fit;
                while (*s == ' ') s++;
            }
        } else {
            add_line(r, r->text, strlen(r->text), r->type == ROW_TEXT ? LINE_H : LINE_H + 4);
        }
    }
}


static GXColor row_color(int c) {
    switch (c) {
        case 1:  return COL_RED;
        case 2:  return COL_GREEN;
        case 3:  return RGB(0xb86b00);
        case 6:  return COL_GREEN;
        default: return COL_INK;
    }
}

static void draw_mark(RowType type, float x, float y) {
    switch (type) {
        case ROW_OK:
            gfx_disc(x, y, 10, COL_GREEN);
            gfx_tex(TEX_TICK, x - 10, y - 10, 20, 20, COL_WHITE);
            break;
        case ROW_WARN:
            gfx_tex(TEX_WARN, x - 11, y - 12, 23, 23, COL_AMBER);
            gfx_tex(TEX_BANG, x - 11, y - 12, 23, 23, COL_WHITE);
            break;
        case ROW_ERR:
            gfx_disc(x, y, 10, COL_RED);
            gfx_tex(TEX_X, x - 10.7f, y - 10.7f, 21.4f, 21.4f, COL_WHITE);
            break;
        default:
            gfx_disc(x, y, 3.5f, COL_LINE);
            break;
    }
}

static void draw_text_fit_left(FontId font, float x, float y, float size, float max_w,
                               GXColor c, const char *s) {
    float w = gfx_text_width(font, size, s);
    gfx_text(font, x, y, w > max_w ? size * max_w / w : size, c, ALIGN_LEFT, s);
}

// same, but cuts off the end instead of shrinking
static void draw_text_cut(FontId font, float x, float y, float size, float max_w,
                          GXColor c, const char *s) {
    char cut[64];
    int n = snprintf(cut, sizeof(cut), "%s", s);
    if (n > (int)sizeof(cut) - 1) n = sizeof(cut) - 1;
    while (n > 3 && gfx_text_width(font, size, cut) > max_w) {
        n--;
        strcpy(cut + n - 3, "...");
    }
    gfx_text(font, x, y, size, c, ALIGN_LEFT, cut);
}

// plain text rows are tables, so anything after two or more spaces starts at
// the column it would have in a fixed width font
static void draw_table_row(const char *s, float x, float y, float right) {
    const float col_w = gfx_width() > 700 ? 10.5f : 8;  // tighter on 4:3 so the last column fits
    GXColor c = COL_INK;
    int col = 0;
    char part[128];
    while (*s) {
        int n = 0, spaces = 0, start;
        while (*s == ' ' || *s == '\x1b') {
            if (*s == '\x1b') {
                c = row_color(s[1] && s[2] == '3' ? s[3] - '0' : 7);
                while (*s && *s != 'm') s++;
                if (*s) s++;
            } else {
                s++;
                col++;
            }
        }
        start = col;
        while (*s && *s != '\x1b' && n < (int)sizeof(part) - 1) {
            spaces = *s == ' ' ? spaces + 1 : 0;
            if (spaces == 2) { n--; s--; col--; break; }
            part[n++] = *s++;
            col++;
        }
        part[n < 0 ? 0 : n] = '\0';
        if (n > 0) {
            float px = x + (start > 3 ? start - 3 : 0) * col_w;
            draw_text_fit_left(FONT_BODY, px, y, TEXT_SIZE, right - px, c, part);
        }
    }
}

static void draw_results(const Input *in) {
    const float W = gfx_width(), x = MARGIN + 6, right = W - MARGIN - 20;
    const float value_x = x + (W > 700 ? 250 : 200);
    float max_scroll = content_h - VIEW_H;
    int i;

    if (max_scroll < 0) max_scroll = 0;
    if (in->down)  scroll_to += LINE_H * 3;
    if (in->up)    scroll_to -= LINE_H * 3;
    if (in->right) scroll_to += VIEW_H - LINE_H * 2;
    if (in->left)  scroll_to -= VIEW_H - LINE_H * 2;
    if (scroll_to > max_scroll) scroll_to = max_scroll;
    if (scroll_to < 0) scroll_to = 0;
    scroll += (scroll_to - scroll) * 0.3f;

    gfx_tex(current->icon, MARGIN, 26, 36, 36, COL_GREEN);
    gfx_text(FONT_TITLE, MARGIN + 48, 44, 28, COL_INK, ALIGN_LEFT, current->title);

    gfx_clip(0, VIEW_Y, W, VIEW_H);
    for (i = 0; i < line_count; i++) {
        const Line *l = &lines[i];
        const Row *r = l->row;
        const char *s = wrapped + l->first;
        float y = VIEW_Y + l->y - scroll, mid = y + l->h / 2;
        if (y > VIEW_Y + VIEW_H || y + l->h < VIEW_Y) continue;

        switch (r->type) {
            case ROW_SECTION:
                gfx_text(FONT_BOLD, x, y + l->h - 15, 19, COL_GREEN, ALIGN_LEFT, s);
                break;
            case ROW_KV: {
                float w = gfx_text_width(FONT_BOLD, TEXT_SIZE, s), room = right - value_x;
                const char *label = r->label;
                while (*label == ' ') label++;
                draw_text_cut(FONT_BODY, x, mid, TEXT_SIZE, value_x - x - 12, COL_SOFT, label);
                gfx_text(FONT_BOLD, value_x, mid, w > room ? TEXT_SIZE * room / w : TEXT_SIZE,
                         row_color(r->color), ALIGN_LEFT, s);
                gfx_rect(x, y + l->h - 1, right - x, 1, RGB(0xdde5e3), RGB(0xdde5e3));
                break;
            }
            case ROW_BAR: {
                float w = right - x - 70;
                gfx_rrect(x, mid - 8, w, 16, 8, RGB(0xdbe4e2), RGB(0xdbe4e2));
                if (r->amount > 0)
                    gfx_rrect(x, mid - 8, w * r->amount < 16 ? 16 : w * r->amount, 16, 8,
                              r->color == 2 ? COL_LIT : row_color(r->color),
                              r->color == 2 ? COL_LIT : row_color(r->color));
                gfx_text(FONT_BOLD, right, mid, TEXT_SIZE, COL_INK, ALIGN_RIGHT, s);
                break;
            }
            case ROW_TEXT:
                draw_table_row(s, x, mid, right);
                break;
            case ROW_BLANK:
                break;
            default:
                // only the first line of a wrapped message gets the mark
                if (i == 0 || lines[i - 1].row != r) draw_mark(r->type, x + 10, mid);
                gfx_text(FONT_BODY, x + 30, mid, TEXT_SIZE, COL_INK, ALIGN_LEFT, s);
                break;
        }
    }
    gfx_no_clip();

    if (max_scroll > 0) {
        float bar = VIEW_H * VIEW_H / content_h, bx = W - MARGIN - 6;
        gfx_rrect(bx, VIEW_Y, 6, VIEW_H, 3, RGB(0xdbe4e2), RGB(0xdbe4e2));
        gfx_rrect(bx, VIEW_Y + (VIEW_H - bar) * scroll / max_scroll, 6, bar, 3, COL_GREEN, COL_GREEN);
    }

    if (w_dock("Back", NULL, max_scroll > 0 ? "Up and down to scroll" : NULL, NULL, 0) == 1 || in->b) {
        if (in->b) sound_play(SND_BACK);
        go_back();
    }
}


// ---------------------------------------------------------------- after Check my Wii

static void show_details(int id) {
    current = &checks[id];
    ui_view_page(id);
    layout_results();
    go(PAGE_RESULT, ID_DOCK_LEFT);
}

// worst first, in the order of the home screen otherwise
static int sort_findings(int *order) {
    int level, i, n = 0, problems = 0;
    for (level = FIND_BAD; level >= FIND_OK; level--) {
        for (i = 0; i < CHECK_COUNT; i++)
            if ((int)report_finding(i)->level == level) order[n++] = i;
        if (level == FIND_WARN) problems = n;
    }
    return problems;
}

static void open_first_finding(void) {
    int order[CHECK_COUNT];
    sort_findings(order);
    from_summary = false;
    go(PAGE_SUMMARY, order[0]);
}

static void draw_summary(const Input *in) {
    const float x = MARGIN, w = gfx_width() - MARGIN * 2, top = 76, small = 40;
    int order[CHECK_COUNT];
    int problems = sort_findings(order);
    int fine_rows = (CHECK_COUNT - problems + 1) / 2;
    // rows shrink so everything always fits on one screen
    float pitch = problems ? (302 - fine_rows * (small + 10)) / problems : 0;
    if (pitch > 76) pitch = 76;
    float row = pitch - 10, y = top;
    float hx = 0, hy = 0, hw = 0, hh = 0;
    int i, hit = -1;
    char title[40];

    if (problems == 0)      snprintf(title, sizeof(title), "Your Wii looks good");
    else if (problems == 1) snprintf(title, sizeof(title), "1 thing to look at");
    else                    snprintf(title, sizeof(title), "%d things to look at", problems);
    gfx_text(FONT_TITLE, x, 44, 28, COL_INK, ALIGN_LEFT, title);
    if (update_version()[0]) {
        snprintf(title, sizeof(title), "WiiMedic %s is out", update_version());
        gfx_text(FONT_BOLD, x + w, 46, 17, COL_GREEN, ALIGN_RIGHT, title);
    }

    for (i = 0; i < CHECK_COUNT; i++) {
        const int id = order[i];
        const Finding *f = report_finding(id);
        float bx = x, by, bw = w, bh = row;

        if (i < problems) {
            by = y + i * pitch;
        } else {
            int k = i - problems;
            bw = (w - 12) / 2;
            bh = small;
            bx = x + (k % 2) * (bw + 12);
            by = y + problems * pitch + (k / 2) * (small + 10);
        }
        if (w_item(id, bx, by, bw, bh)) {
            hit = id;
            hx = bx; hy = by; hw = bw; hh = bh;
        }
        w_card(bx, by, bw, bh, 12, w_focused(id));

        float mid = by + bh / 2;
        if (i < problems) {
            float d = row > 52 ? 12 : 10;
            draw_mark(f->level == FIND_BAD ? ROW_ERR : ROW_WARN, bx + 26, mid);
            draw_text_fit_left(FONT_BOLD, bx + 52, mid - d, 18, bw - 110, COL_INK, f->title);
            draw_text_fit_left(FONT_BODY, bx + 52, mid + d, 16, bw - 110, COL_SOFT, f->detail);
            gfx_tex(checks[id].icon, bx + bw - 44, mid - 15, 30, 30, COL_GREEN);
        } else {
            draw_mark(f->level == FIND_OK ? ROW_OK : ROW_INFO, bx + 22, mid);
            draw_text_fit_left(FONT_BOLD, bx + 42, mid, 17, bw - 54, COL_INK, f->title);
        }
    }

    const char *line2 = report_saved_line(1);
    int dock = w_dock("Home", share_link()[0] ? "Share" : NULL, report_saved_line(0), line2[0] ? line2 : NULL, 0);
    if (report_save_failed())
        draw_mark(ROW_WARN, gfx_width() / 2 - gfx_text_width(FONT_BOLD, 18, report_saved_line(0)) / 2 - 18, 423);

    if (hit >= 0) {
        summary_id = hit;
        from_summary = true;
        open_zoom(hx, hy, hw, hh);
        if (checks[hit].run) {
            show_details(hit);
        } else {
            pads_open();
            go(PAGE_PADS, -1);
        }
    } else if (dock == 2) {
        go(PAGE_SHARE, ID_DOCK_LEFT);
    } else if (dock == 1 || in->b) {
        if (in->b) sound_play(SND_BACK);
        go(PAGE_HOME, home_id);
    }
}


// ---------------------------------------------------------------- sharing

static void draw_share(const Input *in) {
    static const struct { float y; bool bold; const char *text; } text[] = {
        {   0, true,  "Point your phone's"       },
        {  24, true,  "camera at the code"       },
        {  66, false, "It opens your results as" },
        {  90, false, "a page. Send that to"     },
        { 114, false, "whoever is helping you."  },
        { 156, false, "Your WiFi name and"       },
        { 180, false, "addresses aren't in it."  },
    };
    const QrCode *qr = share_qr();
    const float x = MARGIN, y = 74, side = 302;
    const float cell = side / (qr->size + 8);  // it needs a white edge 4 squares wide
    const float tx = x + side + 28, tw = gfx_width() - MARGIN - tx;
    const float k = tw > 400 ? 1.3f : 1;  // there's more room on a widescreen TV
    int i, j;

    gfx_text(FONT_TITLE, x, 44, 28, COL_INK, ALIGN_LEFT, "Share your results");

    gfx_rrect(x - 3, y - 3, side + 6, side + 6, 15, COL_LINE, COL_LINE);
    gfx_rrect(x, y, side, side, 12, COL_WHITE, COL_WHITE);
    for (j = 0; j < qr->size; j++) {
        for (i = 0; i < qr->size; i++) {
            int start = i;
            while (i < qr->size && qr->dark[j][i]) i++;
            if (i > start)
                gfx_rect(x + (start + 4) * cell, y + (j + 4) * cell, (i - start) * cell, cell,
                         RGB(0x000000), RGB(0x000000));
        }
    }

    for (i = 0; i < (int)(sizeof(text) / sizeof(text[0])); i++)
        draw_text_fit_left(text[i].bold ? FONT_BOLD : FONT_BODY, tx, y + side / 2 + (text[i].y - 90) * k,
                           (text[i].bold ? 20 : 18) * k, tw, text[i].bold ? COL_INK : COL_SOFT, text[i].text);

    if (w_dock("Back", NULL, NULL, NULL, 0) == 1 || in->b) {
        if (in->b) sound_play(SND_BACK);
        go(PAGE_SUMMARY, ID_DOCK_RIGHT);
    }
}


// ---------------------------------------------------------------- exit

static void draw_exit(const Input *in) {
    const float w = 440, x = (gfx_width() - w) / 2;
    gfx_text(FONT_TITLE, x, 96, 28, COL_INK, ALIGN_LEFT, "Leave WiiMedic?");
    if (w_option(0, x, 130, w, 58, "Homebrew Channel")) screens_ask_leave(LEAVE_HBC);
    if (w_option(1, x, 204, w, 58, "Wii Menu"))         screens_ask_leave(LEAVE_MENU);
    if (w_dock("Back", NULL, NULL, NULL, 0) == 1 || in->b) {
        if (in->b) sound_play(SND_BACK);
        go(PAGE_HOME, home_id);
    }
}


// ---------------------------------------------------------------- main loop

LeaveTo screens_run(void) {
    Input in, none;
    Choice choice;
    bool was_asking = false;

    memset(&none, 0, sizeof(none));
    ui_start_page(0);
    go(PAGE_HOME, ID_ALL);

    // the check thread can't be stopped halfway, so leaving waits for it
    while (!leaving || page == PAGE_RUN) {
        bool asking = page == PAGE_RUN && ui_get_choice(&choice);

        // the report reads the controllers itself, so stay out of its way
        if (page == PAGE_RUN && !asking) in = none;
        else                             input_poll(&in);

        if (asking != was_asking) w_focus(asking ? 0 : -1);
        was_asking = asking;

        bool opening = zooming && page_frames < OPEN_FRAMES;
        w_begin(opening ? &none : &in, page == PAGE_PADS);

        gfx_begin();
        w_background();
        if (opening) {
            // the page grows out of its tile, like opening a channel
            float t = (float)page_frames / OPEN_FRAMES;
            t = 1 - (1 - t) * (1 - t) * (1 - t);
            float sx = from.w / gfx_width(), sy = from.h / DOCK_Y;
            gfx_transform(from.x * (1 - t), from.y * (1 - t), sx + (1 - sx) * t, sy + (1 - sy) * t,
                          0.2f + 0.8f * t);
        } else {
            zooming = false;
        }

        page_frames++;
        switch (page) {
            case PAGE_HOME:   draw_home(&in); break;
            case PAGE_RESULT: draw_results(&in); break;
            case PAGE_EXIT:   draw_exit(&in); break;
            case PAGE_SUMMARY: draw_summary(&in); break;
            case PAGE_SHARE:   draw_share(&in); break;
            case PAGE_PADS:
                if (pads_draw(&in)) {
                    pads_close();
                    go_back();
                }
                break;
            case PAGE_RUN:
                if (asking) {
                    draw_question(&choice);
                    if (in.b || leaving) ui_answer_choice(choice.count - 1);
                } else {
                    draw_loading();
                }
                if (job_done && page_frames > MIN_LOADING) {
                    if (job_thread != LWP_THREAD_NULL) LWP_JoinThread(job_thread, NULL);
                    if (current == &everything) open_first_finding();
                    else                        show_details(current - checks);
                }
                break;
        }
        gfx_reset_transform();
        w_pointer(&in);
        // quiet during checks and the controller test
        music_update(!leaving && page != PAGE_RUN && page != PAGE_PADS);
        gfx_end();
    }

    input_stop_rumble();
    return leave_to;
}
