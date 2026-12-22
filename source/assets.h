// made by tools/bake_assets.py, don't edit by hand
#ifndef ASSETS_H
#define ASSETS_H

#include <gccore.h>

typedef enum {
    TEX_ICON_SYSTEM,
    TEX_ICON_NAND,
    TEX_ICON_IOS,
    TEX_ICON_STORAGE,
    TEX_ICON_PADS,
    TEX_ICON_NET,
    TEX_CROSS,
    TEX_CROSS_PULSE,
    TEX_POINTER_EDGE,
    TEX_POINTER,
    TEX_TICK,
    TEX_WARN,
    TEX_BANG,
    TEX_X,
    TEX_DISC16,
    TEX_DISC32,
    TEX_DISC64,
    TEX_DISC128,
    TEX_STRIP,
    TEX_GC_EDGE,
    TEX_GC_BODY,
    TEX_FONT_BODY_TEX,
    TEX_FONT_BOLD_TEX,
    TEX_FONT_TITLE_TEX,
    TEX_COUNT
} TexId;

typedef enum { FONT_BODY, FONT_BOLD, FONT_TITLE, FONT_COUNT } FontId;

typedef struct { u16 w, h; u32 offset; } TexInfo;
// advance is in 1/64 pixels
typedef struct { u8 x; u16 y; u8 w, h; s8 left, top; u16 advance; } Glyph;
typedef struct { TexId tex; float size, middle; Glyph glyphs[95]; } Font;

extern const u8 assets_bin[];
extern const TexInfo tex_info[TEX_COUNT];
extern const Font fonts[FONT_COUNT];

#endif
