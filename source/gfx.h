// gfx.h
// small 2D layer on top of GX. everything is measured in 480 lines, and the
// screen is gfx_width() wide: 854 on a 16:9 TV, 640 on 4:3.
#ifndef GFX_H
#define GFX_H

#include <gccore.h>
#include <stdbool.h>
#include "assets.h"

// 0xRRGGBB, or RGBA with a separate alpha
#define RGB(hex)     ((GXColor){ (hex) >> 16 & 255, (hex) >> 8 & 255, (hex) & 255, 255 })
#define RGBA(hex, a) ((GXColor){ (hex) >> 16 & 255, (hex) >> 8 & 255, (hex) & 255, (a) })

typedef enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT } Align;

void  gfx_init(void);
float gfx_width(void);
void  gfx_begin(void);
void  gfx_end(void);          // shows the frame, waits for vsync
void  gfx_black(void);        // blank the screen before leaving

// everything drawn after this is moved, scaled and faded
void gfx_transform(float x, float y, float sx, float sy, float alpha);
void gfx_reset_transform(void);
void gfx_clip(float x, float y, float w, float h);
void gfx_no_clip(void);

void gfx_rect(float x, float y, float w, float h, GXColor top, GXColor bottom);
void gfx_rrect(float x, float y, float w, float h, float r, GXColor top, GXColor bottom);
void gfx_disc(float cx, float cy, float r, GXColor c);
void gfx_line(float x0, float y0, float x1, float y1, float width, GXColor c);
// solid from the line x0,y0 - x1,y1 down to bottom
void gfx_under(float x0, float y0, float x1, float y1, float bottom, GXColor c);
void gfx_tex(TexId id, float x, float y, float w, float h, GXColor c);

// y is the middle of the capital letters
float gfx_text(FontId font, float x, float y, float size, GXColor c, Align align, const char *s);
float gfx_text_width(FontId font, float size, const char *s);

#endif
