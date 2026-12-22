// ui_common.c
// collects what the checks want to show. they run on their own thread, and
// screens.c draws the result once they're done.

#include <gccore.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ui_common.h"

#define MAX_ROWS 256

static Row  s_rows[UI_PAGES][MAX_ROWS];
static int  s_counts[UI_PAGES];
static int  s_page = 0;   // where checks are writing
static int  s_view = 0;   // what's being looked at

static char s_line[160];  // ui_printf line being built
static int  s_line_len = 0;


void ui_view_page(int page) { s_view = page; }
int ui_row_count(void) { return s_counts[s_view]; }
const Row *ui_row(int i) { return &s_rows[s_view][i]; }


// "\x1b[32;1m" -> 2
static int color_of(const char *tag) {
    if (tag[0] == '\x1b' && tag[1] == '[' && tag[2] == '3') return (tag[3] - '0') & 7;
    return 7;
}


static Row *add_row(RowType type, const char *label, const char *text) {
    Row *r;
    if (s_counts[s_page] == MAX_ROWS) {
        // say so instead of silently dropping the rest
        r = &s_rows[s_page][MAX_ROWS - 1];
        r->type = ROW_WARN;
        strcpy(r->text, "There was more, but it didn't fit here");
        return NULL;
    }
    r = &s_rows[s_page][s_counts[s_page]++];
    r->type   = type;
    r->color  = 7;
    r->amount = 0;
    snprintf(r->label, sizeof(r->label), "%s", label);
    snprintf(r->text,  sizeof(r->text),  "%s", text);
    return r;
}


int ui_printf(const char *fmt, ...) {
    char tmp[512];
    va_list args;
    int i, len;

    va_start(args, fmt);
    len = vsnprintf(tmp, sizeof(tmp), fmt, args);
    va_end(args);

    for (i = 0; i < (int)sizeof(tmp) && tmp[i]; i++) {
        if (tmp[i] == '\n') {
            s_line[s_line_len] = '\0';
            add_row(s_line_len ? ROW_TEXT : ROW_BLANK, "", s_line);
            s_line_len = 0;
        } else if (s_line_len < (int)sizeof(s_line) - 1) {
            s_line[s_line_len++] = tmp[i];
        }
    }
    return len;
}


void ui_draw_section(const char *title) { add_row(ROW_SECTION, "", title); }
void ui_draw_ok(const char *msg)        { add_row(ROW_OK,   "", msg); }
void ui_draw_warn(const char *msg)      { add_row(ROW_WARN, "", msg); }
void ui_draw_err(const char *msg)       { add_row(ROW_ERR,  "", msg); }
void ui_draw_info(const char *msg)      { add_row(ROW_INFO, "", msg); }

void ui_draw_kv(const char *label, const char *value) { add_row(ROW_KV, label, value); }

void ui_draw_kv_color(const char *label, const char *color, const char *value) {
    Row *r = add_row(ROW_KV, label, value);
    if (r) r->color = color_of(color);
}

void ui_draw_bar(u32 used, u32 total, int bar_width) {
    char pct[16];
    float amount = total ? (float)used / total : 0;
    Row *r;
    (void)bar_width;
    if (amount > 1) amount = 1;
    snprintf(pct, sizeof(pct), "%.1f%%", amount * 100);
    r = add_row(ROW_BAR, "", pct);
    if (!r) return;
    r->amount = amount;
    r->color  = amount > 0.9f ? 1 : amount > 0.7f ? 3 : 2;
}


// ---- things shared with the drawing thread ----

static mutex_t s_lock = LWP_MUTEX_NULL;
static char    s_message[64];

static void lock(void) {
    if (s_lock == LWP_MUTEX_NULL) LWP_MutexInit(&s_lock, false);
    LWP_MutexLock(s_lock);
}
static void unlock(void) { LWP_MutexUnlock(s_lock); }

void ui_spin_start(const char *msg) {
    lock();
    snprintf(s_message, sizeof(s_message), "%s", msg ? msg : "Working...");
    unlock();
}

void ui_spin_stop(void) {}

// also sets up the lock, so call this once before starting any threads
void ui_start_page(int page) {
    lock();
    s_page = page;
    s_counts[page] = 0;
    s_line_len = 0;
    unlock();
}

void ui_get_message(char *out, int size) {
    lock();
    snprintf(out, size, "%s", s_message);
    unlock();
}


static Choice        s_choice;
static volatile bool s_asking = false;
static volatile int  s_answer;

int ui_choose(const char *title, const char *detail, const char *const *options, int count) {
    s_choice = (Choice){ title, detail, options, count };
    s_asking = true;
    while (s_asking) VIDEO_WaitVSync();
    return s_answer;
}

bool ui_get_choice(Choice *out) {
    if (!s_asking) return false;
    *out = s_choice;
    return true;
}

void ui_answer_choice(int answer) {
    s_answer = answer;
    s_asking = false;
}
