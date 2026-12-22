// gfx.c
// GX setup and 2D drawing. everything is a textured quad: the textures only
// hold how solid each pixel is, and the color comes from the vertices.

#include <malloc.h>
#include <math.h>
#include <string.h>

#include "gfx.h"

#define FIFO_SIZE (256 * 1024)

static GXRModeObj *rmode;
static void  *xfb[2];
static int    cur_fb;
static float  screen_w = 640.0f;
static GXTexObj tex_objs[TEX_COUNT];
static int    loaded_tex = -1;

static struct { float x, y, sx, sy, alpha; } tf = { 0, 0, 1, 1, 1 };


void gfx_init(void) {
    VIDEO_Init();
    rmode = VIDEO_GetPreferredMode(NULL);
    screen_w = (CONF_GetAspectRatio() == CONF_ASPECT_16_9) ? 854.0f : 640.0f;

    xfb[0] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    xfb[1] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    VIDEO_ClearFrameBuffer(rmode, xfb[0], COLOR_BLACK);
    VIDEO_ClearFrameBuffer(rmode, xfb[1], COLOR_BLACK);

    VIDEO_Configure(rmode);
    VIDEO_SetNextFramebuffer(xfb[0]);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();

    void *fifo = memalign(32, FIFO_SIZE);
    memset(fifo, 0, FIFO_SIZE);
    GX_Init(fifo, FIFO_SIZE);

    GX_SetCopyClear(RGB(0x000000), 0x00ffffff);
    GX_SetViewport(0, 0, rmode->fbWidth, rmode->efbHeight, 0, 1);
    GX_SetScissor(0, 0, rmode->fbWidth, rmode->efbHeight);
    u32 xfb_height = GX_SetDispCopyYScale(GX_GetYScaleFactor(rmode->efbHeight, rmode->xfbHeight));
    GX_SetDispCopySrc(0, 0, rmode->fbWidth, rmode->efbHeight);
    GX_SetDispCopyDst(rmode->fbWidth, xfb_height);
    GX_SetCopyFilter(rmode->aa, rmode->sample_pattern, GX_TRUE, rmode->vfilter);
    GX_SetFieldMode(rmode->field_rendering,
                    (rmode->viHeight == 2 * rmode->xfbHeight) ? GX_ENABLE : GX_DISABLE);
    GX_SetPixelFmt(rmode->aa ? GX_PF_RGB565_Z16 : GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetDispCopyGamma(GX_GM_1_0);
    GX_SetCullMode(GX_CULL_NONE);

    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS,  GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS,  GX_POS_XY,   GX_F32,   0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST,   GX_F32,   0);

    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHTNULL,
                   GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);

    // color = vertex color, alpha = vertex alpha * texture
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);

    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetAlphaUpdate(GX_FALSE);

    Mtx44 proj;
    guOrtho(proj, 0, 480, 0, screen_w, 0, 10);
    GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
    Mtx view;
    guMtxIdentity(view);
    guMtxTransApply(view, view, 0.0f, 0.0f, -5.0f);
    GX_LoadPosMtxImm(view, GX_PNMTX0);

    int i;
    for (i = 0; i < TEX_COUNT; i++) {
        const TexInfo *t = &tex_info[i];
        void *data = (void *)(assets_bin + t->offset);
        DCFlushRange(data, (u32)t->w * t->h / 2);
        GX_InitTexObj(&tex_objs[i], data, t->w, t->h, GX_TF_I4, GX_CLAMP, GX_CLAMP, GX_FALSE);
        GX_InitTexObjFilterMode(&tex_objs[i], GX_LINEAR, GX_LINEAR);
    }
    GX_InvalidateTexAll();
}


float gfx_width(void) { return screen_w; }


void gfx_begin(void) {
    GX_InvVtxCache();
    GX_InvalidateTexAll();
    loaded_tex = -1;
    gfx_reset_transform();
    gfx_no_clip();
}


void gfx_end(void) {
    GX_CopyDisp(xfb[cur_fb], GX_TRUE);
    GX_DrawDone();
    VIDEO_SetNextFramebuffer(xfb[cur_fb]);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    cur_fb ^= 1;
}


void gfx_black(void) {
    VIDEO_SetBlack(true);
    VIDEO_Flush();
    VIDEO_WaitVSync();
}


void gfx_transform(float x, float y, float sx, float sy, float alpha) {
    tf.x = x; tf.y = y; tf.sx = sx; tf.sy = sy; tf.alpha = alpha;
}

void gfx_reset_transform(void) { gfx_transform(0, 0, 1, 1, 1); }


void gfx_clip(float x, float y, float w, float h) {
    float k = rmode->fbWidth / screen_w, v = rmode->efbHeight / 480.0f;
    float x0 = (tf.x + x * tf.sx) * k, y0 = (tf.y + y * tf.sy) * v;
    float x1 = x0 + w * tf.sx * k,     y1 = y0 + h * tf.sy * v;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > rmode->fbWidth)   x1 = rmode->fbWidth;
    if (y1 > rmode->efbHeight) y1 = rmode->efbHeight;
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
    GX_SetScissor((u32)x0, (u32)y0, (u32)(x1 - x0), (u32)(y1 - y0));
}

void gfx_no_clip(void) { GX_SetScissor(0, 0, rmode->fbWidth, rmode->efbHeight); }


static void use_tex(TexId id) {
    if (loaded_tex == (int)id) return;
    GX_LoadTexObj(&tex_objs[id], GX_TEXMAP0);
    loaded_tex = id;
}

static inline void vert(float x, float y, GXColor c, float s, float t) {
    GX_Position2f32(tf.x + x * tf.sx, tf.y + y * tf.sy);
    GX_Color4u8(c.r, c.g, c.b, (u8)(c.a * tf.alpha));
    GX_TexCoord2f32(s, t);
}

static void quad(float x0, float y0, float x1, float y1, GXColor top, GXColor bottom,
                 float s0, float t0, float s1, float t1) {
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    vert(x0, y0, top,    s0, t0);
    vert(x1, y0, top,    s1, t0);
    vert(x1, y1, bottom, s1, t1);
    vert(x0, y1, bottom, s0, t1);
    GX_End();
}


void gfx_rect(float x, float y, float w, float h, GXColor top, GXColor bottom) {
    use_tex(TEX_STRIP);
    quad(x, y, x + w, y + h, top, bottom, 0.5f, 0.5f, 0.5f, 0.5f);
}


static TexId disc_for(float r) {
    if (r <= 9)  return TEX_DISC16;
    if (r <= 18) return TEX_DISC32;
    if (r <= 40) return TEX_DISC64;
    return TEX_DISC128;
}

void gfx_disc(float cx, float cy, float r, GXColor c) {
    use_tex(disc_for(r));
    quad(cx - r, cy - r, cx + r, cy + r, c, c, 0, 0, 1, 1);
}


static GXColor mix(GXColor a, GXColor b, float t) {
    GXColor c = {
        (u8)(a.r + (b.r - a.r) * t), (u8)(a.g + (b.g - a.g) * t),
        (u8)(a.b + (b.b - a.b) * t), (u8)(a.a + (b.a - a.a) * t)
    };
    return c;
}

// a circle cut into quarters, with the middle row and column stretched
void gfx_rrect(float x, float y, float w, float h, float r, GXColor top, GXColor bottom) {
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    const float xs[4] = { x, x + r, x + w - r, x + w };
    const float ys[4] = { y, y + r, y + h - r, y + h };
    const float uv[4] = { 0.0f, 0.5f, 0.5f, 1.0f };
    int i, j;

    use_tex(disc_for(r));
    for (j = 0; j < 3; j++) {
        GXColor a = mix(top, bottom, (ys[j] - y) / h);
        GXColor b = mix(top, bottom, (ys[j + 1] - y) / h);
        for (i = 0; i < 3; i++)
            quad(xs[i], ys[j], xs[i + 1], ys[j + 1], a, b, uv[i], uv[j], uv[i + 1], uv[j + 1]);
    }
}


void gfx_line(float x0, float y0, float x1, float y1, float width, GXColor c) {
    float dx = x1 - x0, dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.01f) return;
    // a bit wider than asked, the outer texel on each side fades to nothing
    float nx = -dy / len * (width / 2 + 0.6f), ny = dx / len * (width / 2 + 0.6f);

    use_tex(TEX_STRIP);
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    vert(x0 + nx, y0 + ny, c, 0.5f, 0.0f);
    vert(x1 + nx, y1 + ny, c, 0.5f, 0.0f);
    vert(x1 - nx, y1 - ny, c, 0.5f, 1.0f);
    vert(x0 - nx, y0 - ny, c, 0.5f, 1.0f);
    GX_End();
}


void gfx_under(float x0, float y0, float x1, float y1, float bottom, GXColor c) {
    use_tex(TEX_STRIP);
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    vert(x0, y0, c, 0.5f, 0.5f);
    vert(x1, y1, c, 0.5f, 0.5f);
    vert(x1, bottom, c, 0.5f, 0.5f);
    vert(x0, bottom, c, 0.5f, 0.5f);
    GX_End();
}


void gfx_tex(TexId id, float x, float y, float w, float h, GXColor c) {
    use_tex(id);
    quad(x, y, x + w, y + h, c, c, 0, 0, 1, 1);
}


static const Glyph *glyph_for(const Font *f, char ch) {
    if (ch < 32 || ch > 126) ch = '?';
    return &f->glyphs[ch - 32];
}

float gfx_text_width(FontId font, float size, const char *s) {
    const Font *f = &fonts[font];
    float w = 0;
    for (; *s; s++) w += glyph_for(f, *s)->advance / 64.0f;
    return w * size / f->size;
}

float gfx_text(FontId font, float x, float y, float size, GXColor c, Align align, const char *s) {
    const Font *f = &fonts[font];
    const TexInfo *t = &tex_info[f->tex];
    float k = size / f->size;
    float width = gfx_text_width(font, size, s);

    if (align == ALIGN_CENTER) x -= width / 2;
    if (align == ALIGN_RIGHT)  x -= width;
    // whole pixels keep the letters sharp
    y = floorf(y - f->middle * k + 0.5f);

    use_tex(f->tex);
    for (; *s; s++) {
        const Glyph *g = glyph_for(f, *s);
        if (g->w && g->h) {
            // one extra texel around the letter so its edge isn't cut off
            float gx = x + (g->left - 1) * k, gy = y + (g->top - 1) * k;
            quad(gx, gy, gx + (g->w + 2) * k, gy + (g->h + 2) * k, c, c,
                 (g->x - 1) / (float)t->w, (g->y - 1) / (float)t->h,
                 (g->x + g->w + 1) / (float)t->w, (g->y + g->h + 1) / (float)t->h);
        }
        x += g->advance / 64.0f * k;
    }
    return width;
}
