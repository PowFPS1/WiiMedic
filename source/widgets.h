// widgets.h
// shared look and focus handling for the 2.0 screens
#ifndef WIDGETS_H
#define WIDGETS_H

#include "gfx.h"
#include "input.h"

#define COL_INK    RGB(0x37474a)
#define COL_SOFT   RGB(0x5d6d70)
#define COL_LINE   RGB(0xc5d1cf)
#define COL_GREEN  RGB(0x1c9c46)
#define COL_LIT    RGB(0x35c463)
#define COL_AMBER  RGB(0xd98200)
#define COL_RED    RGB(0xc93a34)
#define COL_WHITE  RGB(0xffffff)

#define MARGIN     44.0f   // old TVs cut off the edges
#define DOCK_Y     396.0f

typedef struct { float x, y; } Point;

// call once a frame before drawing. moves the selection.
// pointer_only: the D-pad and A do nothing unless the pointer is on something
void w_begin(const Input *in, bool pointer_only);

// something that can be selected. true if it was pressed this frame.
bool w_item(int id, float x, float y, float w, float h);
bool w_focused(int id);
void w_focus(int id);

void w_background(void);
void w_card(float x, float y, float w, float h, float r, bool selected);
bool w_tile(int id, float x, float y, float w, float h, TexId icon, const char *label);
bool w_option(int id, float x, float y, float w, float h, const char *label);
void w_text_fit(FontId font, float cx, float y, float size, float max_w, GXColor c, const char *s);
void w_pointer(const Input *in);

// draws the part of a line between two distances along it
void w_trace(const Point *p, int n, float from, float to, float width, GXColor c);
float w_trace_length(const Point *p, int n);

// bottom bar. left/right can be NULL. fill is 0-1 for hold-to-leave.
// returns 1 if the left button was pressed, 2 for the right one
enum { ID_DOCK_LEFT = 900, ID_DOCK_RIGHT };
int  w_dock(const char *left, const char *right, const char *line1, const char *line2, float fill);
void w_dock_clock(void);

#endif
