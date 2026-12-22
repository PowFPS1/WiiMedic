/*
 * WiiMedic - ui_common.h
 * What the checks use to describe their results. They only say what to show,
 * screens.c decides how it looks.
 */

#ifndef _UI_COMMON_H_
#define _UI_COMMON_H_

#include <gccore.h>
#include <stdbool.h>

/* App version */
#define WIIMEDIC_VERSION "2.0.0-beta1"

/* Color tags. These can also be used inside ui_printf text. */
#define UI_RESET "\x1b[0m"

#define UI_RED "\x1b[31m"
#define UI_GREEN "\x1b[32m"
#define UI_YELLOW "\x1b[33m"
#define UI_BLUE "\x1b[34m"
#define UI_MAGENTA "\x1b[35m"
#define UI_CYAN "\x1b[36m"
#define UI_WHITE "\x1b[37m"

#define UI_BRED "\x1b[31;1m"
#define UI_BGREEN "\x1b[32;1m"
#define UI_BYELLOW "\x1b[33;1m"
#define UI_BBLUE "\x1b[34;1m"
#define UI_BMAGENTA "\x1b[35;1m"
#define UI_BCYAN "\x1b[36;1m"
#define UI_BWHITE "\x1b[37;1m"

/* ---- used by the checks ---- */

/* A heading */
void ui_draw_section(const char *title);

/* A label and its value */
void ui_draw_kv(const char *label, const char *value);
void ui_draw_kv_color(const char *label, const char *color, const char *value);

/* A bar showing how much of something is used */
void ui_draw_bar(u32 used, u32 total, int bar_width);

/* Good, warning, problem, and plain notes */
void ui_draw_ok(const char *msg);
void ui_draw_warn(const char *msg);
void ui_draw_err(const char *msg);
void ui_draw_info(const char *msg);

/* Plain text. Two or more spaces in a row line up as columns. */
int ui_printf(const char *fmt, ...);

/* What the loading screen says. "[2/6] text" also moves the progress line. */
void ui_spin_start(const char *msg);
void ui_spin_stop(void);

/* Asks the user to pick one. Waits for the answer. B picks the last option. */
int ui_choose(const char *title, const char *detail, const char *const *options, int count);

/* ---- used by screens.c ---- */

typedef enum {
    ROW_BLANK, ROW_SECTION, ROW_KV, ROW_BAR, ROW_OK, ROW_WARN, ROW_ERR, ROW_INFO, ROW_TEXT
} RowType;

typedef struct {
    u8    type;
    u8    color;      /* 0-7, same order as the tags above */
    float amount;     /* ROW_BAR, 0-1 */
    char  label[64];
    char  text[160];
} Row;

typedef struct {
    const char *title, *detail;
    const char *const *options;
    int count;
} Choice;

/* One page of rows for each check (CheckId), so "Check my Wii" can show them all */
#define UI_PAGES 6
void        ui_start_page(int page);          /* clears it, new rows go there */
void        ui_view_page(int page);           /* the one ui_row reads */
int         ui_row_count(void);
const Row  *ui_row(int i);
void        ui_get_message(char *out, int size);
bool        ui_get_choice(Choice *out);       /* true while a question is waiting */
void        ui_answer_choice(int answer);

#endif /* _UI_COMMON_H_ */
