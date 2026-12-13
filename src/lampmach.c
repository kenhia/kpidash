/* lampmach.c — the lamp panel's machines and the rotation between them
 * (WI #4783, sprint 045). See lampmach.h. */
#include "lampmach.h"

#include <math.h>
#include <string.h>

#include "altair.h"
#include "pdp8.h"
#include "sigpanel.h"
#include "tape.h"

/* The mock-ups' mix(): per channel, rounded half up. */
static uint32_t mix(uint32_t a, uint32_t b, double t) {
    uint32_t out = 0;
    for (int s = 16; s >= 0; s -= 8) {
        double ca = (double)(a >> s & 0xff), cb = (double)(b >> s & 0xff);
        out |= (uint32_t)floor(ca + (cb - ca) * t + 0.5) << s;
    }
    return out;
}

void lm_palette(uint32_t card, uint32_t colour, int max_brightness, uint32_t out[LM_LEVELS]) {
    uint32_t off = mix(card, colour, LM_OFF_MIX / 100.0);
    uint32_t top = mix(off, colour, max_brightness / 100.0);
    for (int i = 0; i < LM_LEVELS; i++)
        out[i] = mix(off, top, (double)i / (LM_LEVELS - 1));
}

int lm_level(float frac) {
    int lv = (int)floor((double)frac * (LM_LEVELS - 1) + 0.5);
    if (lv < 0)
        return 0;
    return lv > LM_LEVELS - 1 ? LM_LEVELS - 1 : lv;
}

uint32_t lm_catchup_ms(uint32_t redraw_ms) { return redraw_ms * 6 / 5; }

int lm_font_px(int font) {
    static const int PX[LM_NFONTS] = {[LM_FONT_20] = 20, [LM_FONT_24] = 24, [LM_FONT_14] = 14,
                                      [LM_FONT_16] = 16, [LM_FONT_36] = 36};
    return font >= 0 && font < LM_NFONTS ? PX[font] : 24;
}

static int utf8_len(const char *t);

static lm_text_width_fn g_text_width;

void lm_set_text_width(lm_text_width_fn fn) { g_text_width = fn; }

int lm_text_width(const char *text, int font, int letter_space) {
    if (!text || !*text)
        return 0;
    if (g_text_width)
        return g_text_width(text, font, letter_space);
    /* Montserrat Bold averages about 0.62 em a character. */
    int n = utf8_len(text);
    return (n * lm_font_px(font) * 62 + 50) / 100 + (n - 1) * letter_space;
}

/* ---- Scenes (sprint 053) ---- */

void lm_scene_clear(lm_scene_t *s) {
    s->nprims = 0;
    s->nclips = 0;
    s->pool_used = 0;
    s->pts_used = 0;
    s->overflow = false;
    s->offscreen = 0;
}

int lm_scene_clip(lm_scene_t *s, int x, int y, int w, int h) {
    if (s->nclips >= LM_MAX_CLIPS) {
        s->overflow = true;
        return 0;
    }
    s->clips[s->nclips++] = (lm_rect_t){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h};
    return s->nclips;
}

static lm_prim_t *add_prim(lm_scene_t *s, int kind, int width, uint32_t rgb, bool glow) {
    if (s->nprims >= LM_MAX_PRIMS) {
        s->overflow = true;
        return NULL;
    }
    lm_prim_t *p = &s->prims[s->nprims++];
    memset(p, 0, sizeof(*p)); /* padding too: equal primitives compare equal */
    p->kind = (uint8_t)kind;
    p->width = (uint8_t)width;
    p->rgb = rgb;
    p->glow = glow;
    return p;
}

lm_prim_t *lm_scene_line(lm_scene_t *s, int x0, int y0, int x1, int y1, int width, uint32_t rgb,
                         bool glow) {
    lm_prim_t *p = add_prim(s, LM_P_LINE, width, rgb, glow);
    if (p) {
        p->x0 = (int16_t)x0, p->y0 = (int16_t)y0;
        p->x1 = (int16_t)x1, p->y1 = (int16_t)y1;
    }
    return p;
}

lm_prim_t *lm_scene_rect(lm_scene_t *s, int x0, int y0, int x1, int y1, int width, uint32_t rgb,
                         bool glow) {
    lm_prim_t *p = add_prim(s, LM_P_RECT, width, rgb, glow);
    if (p) {
        p->x0 = (int16_t)x0, p->y0 = (int16_t)y0;
        p->x1 = (int16_t)x1, p->y1 = (int16_t)y1;
    }
    return p;
}

lm_prim_t *lm_scene_arc(lm_scene_t *s, int cx, int cy, int r, int a0, int a1, int width,
                        uint32_t rgb, bool glow) {
    lm_prim_t *p = add_prim(s, LM_P_ARC, width, rgb, glow);
    if (p) {
        p->x0 = (int16_t)cx, p->y0 = (int16_t)cy;
        p->r = (int16_t)r, p->a0 = (int16_t)a0, p->a1 = (int16_t)a1;
    }
    return p;
}

lm_prim_t *lm_scene_tri(lm_scene_t *s, int x0, int y0, int x1, int y1, int x2, int y2,
                        uint32_t rgb) {
    lm_prim_t *p = add_prim(s, LM_P_TRI, 0, rgb, false);
    if (p) {
        p->x0 = (int16_t)x0, p->y0 = (int16_t)y0;
        p->x1 = (int16_t)x1, p->y1 = (int16_t)y1;
        p->x2 = (int16_t)x2, p->y2 = (int16_t)y2;
    }
    return p;
}

lm_prim_t *lm_scene_text(lm_scene_t *s, const char *text, int x, int base, int font, int align,
                         int letter_space, uint32_t rgb) {
    size_t n = strlen(text) + 1;
    if ((size_t)s->pool_used + n > LM_TEXT_POOL) {
        s->overflow = true;
        return NULL;
    }
    lm_prim_t *p = add_prim(s, LM_P_TEXT, 0, rgb, false);
    if (!p)
        return NULL;
    memcpy(s->pool + s->pool_used, text, n);
    p->text = (uint16_t)s->pool_used;
    s->pool_used += (int)n;
    p->x0 = (int16_t)x, p->y0 = (int16_t)base;
    p->font = (uint8_t)font;
    p->align = (uint8_t)align;
    p->letter_space = (int8_t)letter_space;
    return p;
}

lm_prim_t *lm_scene_poly(lm_scene_t *s, const int16_t (*xy)[2], int npts, bool close, int width,
                         uint32_t rgb, bool glow) {
    if (npts < 2 || s->pts_used + npts > LM_POINT_POOL) {
        s->overflow = s->overflow || npts >= 2;
        return NULL;
    }
    lm_prim_t *p = add_prim(s, LM_P_POLY, width, rgb, glow);
    if (!p)
        return NULL;
    memcpy(s->pts[s->pts_used], xy, (size_t)npts * sizeof(xy[0]));
    p->pts = (uint16_t)s->pts_used;
    p->npts = (uint16_t)npts;
    p->close = close;
    s->pts_used += npts;
    /* x0..y1 hold the box, so a diff or a cull never walks the points */
    int lx = xy[0][0], hx = lx, ly = xy[0][1], hy = ly;
    for (int i = 1; i < npts; i++) {
        lx = xy[i][0] < lx ? xy[i][0] : lx, hx = xy[i][0] > hx ? xy[i][0] : hx;
        ly = xy[i][1] < ly ? xy[i][1] : ly, hy = xy[i][1] > hy ? xy[i][1] : hy;
    }
    p->x0 = (int16_t)lx, p->y0 = (int16_t)ly, p->x1 = (int16_t)hx, p->y1 = (int16_t)hy;
    return p;
}

lm_prim_t *lm_scene_dot(lm_scene_t *s, int cx, int cy, int diameter, uint32_t rgb) {
    lm_prim_t *p = add_prim(s, LM_P_DOT, 0, rgb, false);
    if (p) {
        p->x0 = (int16_t)cx, p->y0 = (int16_t)cy;
        p->r = (int16_t)(diameter < 1 ? 1 : diameter);
    }
    return p;
}

lm_prim_t *lm_scene_cells(lm_scene_t *s, const char *text, int cx0, int mid, int pitch16,
                          int font, uint32_t rgb) {
    lm_prim_t *p = lm_scene_text(s, text, cx0, mid, font, LM_AL_CENTRE, 0, rgb);
    if (p) {
        p->kind = LM_P_CELLS;
        p->r = (int16_t)pitch16;
    }
    return p;
}

uint32_t lm_mix(uint32_t a, uint32_t b, int percent) { return mix(a, b, percent / 100.0); }

uint32_t lm_glow_rgb(uint32_t card, uint32_t rgb) { return mix(card, rgb, LM_GLOW_MIX / 100.0); }

static lm_rect_t span(int x0, int y0, int x1, int y1) { /* inclusive corners, any order */
    int lx = x0 < x1 ? x0 : x1, hx = x0 < x1 ? x1 : x0;
    int ly = y0 < y1 ? y0 : y1, hy = y0 < y1 ? y1 : y0;
    return (lm_rect_t){(int16_t)lx, (int16_t)ly, (int16_t)(hx - lx + 1), (int16_t)(hy - ly + 1)};
}

static lm_rect_t grow(lm_rect_t r, int by) {
    return (lm_rect_t){(int16_t)(r.x - by), (int16_t)(r.y - by), (int16_t)(r.w + 2 * by),
                       (int16_t)(r.h + 2 * by)};
}

static lm_rect_t meet(lm_rect_t a, lm_rect_t b) {
    int x0 = a.x > b.x ? a.x : b.x, y0 = a.y > b.y ? a.y : b.y;
    int x1 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    int y1 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    if (x1 <= x0 || y1 <= y0)
        return (lm_rect_t){0, 0, 0, 0};
    return (lm_rect_t){(int16_t)x0, (int16_t)y0, (int16_t)(x1 - x0), (int16_t)(y1 - y0)};
}

static lm_rect_t join(lm_rect_t a, lm_rect_t b) {
    int x0 = a.x < b.x ? a.x : b.x, y0 = a.y < b.y ? a.y : b.y;
    int x1 = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
    int y1 = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
    return (lm_rect_t){(int16_t)x0, (int16_t)y0, (int16_t)(x1 - x0), (int16_t)(y1 - y0)};
}

static int utf8_len(const char *t) {
    int n = 0;
    for (; *t; t++)
        n += ((unsigned char)*t & 0xC0) != 0x80;
    return n;
}

lm_rect_t lm_prim_bbox(const lm_scene_t *s, const lm_prim_t *p) {
    int stroke = p->width + (p->glow ? LM_GLOW_EXTRA : 0);
    int pad = stroke / 2 + 2;
    lm_rect_t r;
    switch (p->kind) {
    case LM_P_LINE:
    case LM_P_RECT:
        r = grow(span(p->x0, p->y0, p->x1, p->y1), pad);
        break;
    case LM_P_ARC:
        r = grow(span(p->x0 - p->r, p->y0 - p->r, p->x0 + p->r, p->y0 + p->r), pad);
        break;
    case LM_P_TRI: {
        lm_rect_t a = span(p->x0, p->y0, p->x1, p->y1);
        r = grow(join(a, span(p->x2, p->y2, p->x2, p->y2)), 2);
        break;
    }
    case LM_P_POLY: /* the box add_prim's caller stored */
        r = grow(span(p->x0, p->y0, p->x1, p->y1), pad);
        break;
    case LM_P_DOT: {
        int lo = p->r / 2;
        r = grow(span(p->x0 - lo, p->y0 - lo, p->x0 - lo + p->r - 1, p->y0 - lo + p->r - 1), 2);
        break;
    }
    case LM_P_CELLS: { /* each glyph inside its cell, give or take a pixel or two */
        int px = lm_font_px(p->font), n = utf8_len(lm_prim_text(s, p));
        int half = (p->r / 16 > px ? p->r / 16 : px) / 2 + 2;
        int x1 = lm_cell_x(p, n > 0 ? n - 1 : 0);
        r = (lm_rect_t){(int16_t)(p->x0 - half), (int16_t)(p->y0 - px * 3 / 4),
                        (int16_t)(x1 - p->x0 + 2 * half), (int16_t)(px * 3 / 2)};
        break;
    }
    default: { /* text, estimated generously */
        int px = lm_font_px(p->font);
        int w = utf8_len(lm_prim_text(s, p)) * (px * 3 / 4 + (p->letter_space > 0 ? p->letter_space : 0)) + px;
        int x = p->align == LM_AL_LEFT ? p->x0 - 4 : p->align == LM_AL_RIGHT ? p->x0 - w : p->x0 - w / 2;
        r = (lm_rect_t){(int16_t)x, (int16_t)(p->y0 - px * 6 / 5), (int16_t)(w + 4),
                        (int16_t)(px * 6 / 5 + px / 2)};
        break;
    }
    }
    if (p->clip && p->clip <= s->nclips)
        r = meet(r, s->clips[p->clip - 1]);
    return r;
}

static bool prim_equal(const lm_scene_t *a, const lm_prim_t *p, const lm_scene_t *b,
                       const lm_prim_t *q) {
    if ((p->kind == LM_P_TEXT || p->kind == LM_P_CELLS) && p->kind == q->kind) {
        lm_prim_t p2 = *p, q2 = *q;
        p2.text = q2.text = 0;
        return memcmp(&p2, &q2, sizeof(p2)) == 0 &&
               strcmp(lm_prim_text(a, p), lm_prim_text(b, q)) == 0;
    }
    if (p->kind == LM_P_POLY && q->kind == LM_P_POLY) {
        lm_prim_t p2 = *p, q2 = *q;
        p2.pts = q2.pts = 0;
        return memcmp(&p2, &q2, sizeof(p2)) == 0 &&
               memcmp(lm_prim_pts(a, p), lm_prim_pts(b, q), p->npts * sizeof(a->pts[0])) == 0;
    }
    return memcmp(p, q, sizeof(*p)) == 0;
}

static int add_dirty(lm_rect_t *out, int n, int max, lm_rect_t r) {
    if (r.w <= 0 || r.h <= 0 || max <= 0)
        return n;
    /* Merge into one it touches; otherwise append; full, merge into the last. */
    for (int i = 0; i < n; i++) {
        lm_rect_t g = grow(out[i], 1);
        if (meet(g, r).w > 0) {
            out[i] = join(out[i], r);
            return n;
        }
    }
    if (n < max) {
        out[n] = r;
        return n + 1;
    }
    out[max - 1] = join(out[max - 1], r);
    return n;
}

int lm_scene_diff(const lm_scene_t *old, const lm_scene_t *cur, lm_rect_t *out, int max) {
    int n = 0;
    int no = old ? old->nprims : 0;
    int len = no > cur->nprims ? no : cur->nprims;
    for (int i = 0; i < len; i++) {
        const lm_prim_t *p = i < no ? &old->prims[i] : NULL;
        const lm_prim_t *q = i < cur->nprims ? &cur->prims[i] : NULL;
        if (p && q) {
            /* a changed clip rectangle changes everything clipped to it */
            bool clip_same = p->clip == q->clip &&
                             (!p->clip || memcmp(&old->clips[p->clip - 1], &cur->clips[q->clip - 1],
                                                 sizeof(lm_rect_t)) == 0);
            if (clip_same && prim_equal(old, p, cur, q))
                continue;
        }
        if (p)
            n = add_dirty(out, n, max, lm_prim_bbox(old, p));
        if (q)
            n = add_dirty(out, n, max, lm_prim_bbox(cur, q));
    }
    return n;
}

static void add_label(lm_layout_t *o, const char *t, int x, int base, int font, bool centre,
                      uint32_t rgb) {
    if (o->nlabels < LM_MAX_LABELS)
        o->labels[o->nlabels++] = (lm_label_t){t, (int16_t)x, (int16_t)base, (uint8_t)font,
                                               centre, rgb};
}

/* ---- The Altair 8800 (sprint 044), unchanged behind the interface ---- */

/* 64 KB of memory: never on the stack. */
static alt_machine_t g_alt;
static uint32_t g_alt_showings;

#define ALT_SEED 0x8800u

static void alt_reset_cb(void) {
    /* The first showing plays sprint 044's game, from its seed; each later
     * one a different game rather than a replay of the same one. */
    alt_reset(&g_alt, ALT_PROG_KTB, true, ALT_SEED + g_alt_showings++);
}

static void alt_advance_cb(uint32_t ms, float *frac) {
    alt_run_ms(&g_alt, ms);
    alt_fractions(&g_alt, frac);
}

/* Sprint 044's lamp_panel.c build(), as data: the same lamps, labels, fonts
 * and positions. */
static void alt_layout_cb(int free_w, lm_layout_t *o) {
    static const int lamp_y[2] = {ALT_LAMP_Y0, ALT_LAMP_Y1};
    static const int base[2] = {ALT_LABEL_BASE0, ALT_LABEL_BASE1};
    alt_layout_t L;
    alt_layout(free_w, &L);
    memset(o, 0, sizeof(*o));
    o->drawable = L.mode != ALT_MODE_NONE;
    o->radius = ALT_LAMP_R;
    if (!o->drawable)
        return;
    for (int i = 0; i < L.nlamps; i++) {
        const alt_lamp_t *l = &L.lamps[i];
        o->lamps[o->nlamps++] = (lm_lamp_t){(int16_t)l->x, (int16_t)lamp_y[l->row],
                                            (int16_t)L.lamp_w, ALT_LAMP_H, (uint8_t)l->id, 0};
        if (L.per_lamp)
            add_label(o, l->name, l->x + L.lamp_w / 2, base[l->row], LM_FONT_20, true,
                      ALT_LABEL_RGB);
    }
    if (L.per_lamp) {
        if (L.mode == ALT_MODE_FULL)
            add_label(o, "ALTAIR 8800", L.x_name, ALT_NAME_BASE, LM_FONT_24, true,
                      ALT_NAME_RGB);
    } else {
        add_label(o, "DATA", L.x_data, base[0], LM_FONT_20, false, ALT_LABEL_RGB);
        add_label(o, "ADDRESS", L.x_address, base[1], LM_FONT_20, false, ALT_LABEL_RGB);
        if (L.mode == ALT_MODE_FULL) {
            add_label(o, "STATUS", L.x_status, base[0], LM_FONT_20, false, ALT_LABEL_RGB);
            add_label(o, "8800", L.x_status, base[1], LM_FONT_20, false, ALT_NAME_RGB);
        } else {
            add_label(o, "ALTAIR 8800", L.x_address, base[0], LM_FONT_20, false,
                      ALT_NAME_RGB);
        }
    }
}

static const lm_machine_t ALTAIR = {
    .name = "Altair 8800",
    .nlamps = ALT_LAMPS,
    .ncolours = 1,
    .colours = {ALT_LAMP_RGB},
    .max_brightness = ALT_MAX_BRIGHTNESS,
    .card_rgb = ALT_PANEL_RGB,
    .reset = alt_reset_cb,
    .advance = alt_advance_cb,
    .layout = alt_layout_cb,
};

/* ---- The PDP-8/I (sprint 045) ---- */

static pdp8_t g_pdp8;

static void pdp8_reset_cb(void) { pdp8_reset(&g_pdp8, PDP8_PROG); }

static void pdp8_advance_cb(uint32_t ms, float *frac) {
    pdp8_run_ms(&g_pdp8, ms);
    pdp8_fractions(&g_pdp8, frac);
}

static void pdp8_layout_cb(int free_w, lm_layout_t *o) {
    /* The mock-up's weights as the repo's fonts, as sprint 044 mapped them:
     * 700 20 px and 600 20 px are bold 20; the 700 22 px name is bold 24,
     * the nearest generated size at or above it. */
    static const uint8_t FONT[] = {[PDP8_F_ROW] = LM_FONT_20, [PDP8_F_NAME] = LM_FONT_24,
                                   [PDP8_F_SIDE] = LM_FONT_20};
    pdp8_layout_t L;
    pdp8_layout(free_w, &L);
    memset(o, 0, sizeof(*o));
    o->drawable = L.mode != PDP8_MODE_NONE;
    o->radius = PDP8_LAMP_R;
    for (int i = 0; i < L.nlamps; i++) {
        const pdp8_lamp_t *l = &L.lamps[i];
        o->lamps[o->nlamps++] = (lm_lamp_t){(int16_t)l->x, (int16_t)l->y, (int16_t)l->w,
                                            (int16_t)l->h, (uint8_t)l->id,
                                            (uint8_t)pdp8_colour(l->id)};
    }
    for (int i = 0; i < L.nlabels; i++) {
        const pdp8_label_t *b = &L.labels[i];
        add_label(o, b->text, b->x, b->base, FONT[b->font], false, b->rgb);
    }
}

static const lm_machine_t PDP8 = {
    .name = "PDP-8/I",
    .nlamps = PDP8_LAMPS,
    .ncolours = PDP8_NCOLOURS,
    .colours = {PDP8_RED_RGB, PDP8_YELLOW_RGB, PDP8_GREEN_RGB, PDP8_BLUE_RGB},
    .max_brightness = PDP8_MAX_BRIGHTNESS,
    .card_rgb = PDP8_PANEL_RGB,
    .reset = pdp8_reset_cb,
    .advance = pdp8_advance_cb,
    .layout = pdp8_layout_cb,
};

/* ---- The one-tape machine (sprint 053) ---- */

static tape_t g_tape;
static tape_layout_t g_tape_lay;
static uint64_t g_tape_persisted; /* what Redis holds, as far as the poll knows */
static bool g_tape_loaded;        /* the poll has read the key at least once */
static bool g_tape_dirty;         /* counted past g_tape_persisted */

static void tape_reset_cb(void) {
    /* On screen again: carry on from the persisted count (Ken: it counts only
     * while it is on screen). */
    tape_restore(&g_tape, g_tape_persisted);
    g_tape_dirty = false;
}

static void tape_advance_cb(uint32_t ms, float *frac) {
    (void)frac;
    uint64_t before = g_tape.count;
    tape_advance(&g_tape, ms);
    if (g_tape.count != before)
        g_tape_dirty = true;
}

static void tape_layout_cb(int free_w, lm_layout_t *o) {
    memset(o, 0, sizeof(*o));
    tape_layout(free_w, &g_tape_lay);
    o->drawable = g_tape_lay.mode != TAPE_MODE_NONE;
}

static void tape_scene_cb(lm_scene_t *out) { tape_scene(&g_tape, &g_tape_lay, out); }

static uint32_t tape_redraw_cb(void) { return TAPE_STEP_MS; }

static bool tape_available_cb(void) { return g_tape_loaded; }

void lm_tape_loaded(uint64_t count) {
    if (g_tape_dirty)
        return;
    g_tape_persisted = count;
    g_tape_loaded = true;
}

bool lm_tape_pending(uint64_t *count) {
    if (!g_tape_dirty)
        return false;
    *count = g_tape.count;
    return true;
}

void lm_tape_written(uint64_t count) {
    g_tape_persisted = count;
    if (count == g_tape.count)
        g_tape_dirty = false;
}

static const lm_machine_t TAPE = {
    .name = "One-tape machine",
    .card_rgb = TAPE_BG_RGB,
    .reset = tape_reset_cb,
    .advance = tape_advance_cb,
    .layout = tape_layout_cb,
    .scene = tape_scene_cb,
    .redraw_ms = tape_redraw_cb,
    .available = tape_available_cb,
};

/* ---- the-signal's panel (sprint 054), behind the same interface ----
 *
 * The record arrives through the poll (sig_observe in redis.c); the machine
 * only lays out and draws what is there. Its motion clock runs while it is
 * on screen, and resetting it on each showing would make a scene restart
 * every time it comes round, so `reset` leaves it alone. */

static int g_sig_w;

static void sig_reset_cb(void) {}

static void sig_advance_cb(uint32_t ms, float *frac) {
    (void)frac;
    sig_advance(ms);
}

static void sig_layout_cb(int free_w, lm_layout_t *o) {
    memset(o, 0, sizeof(*o));
    g_sig_w = free_w;
    o->drawable = sig_drawable(free_w);
}

static void sig_scene_cb(lm_scene_t *out) { sig_scene(g_sig_w, out, NULL); }

static bool sig_available_cb(void) { return sig_record() != NULL; }

static const lm_machine_t SIGNAL = {
    .name = "the-signal",
    .card_rgb = SIG_BG_RGB,
    .reset = sig_reset_cb,
    .advance = sig_advance_cb,
    .layout = sig_layout_cb,
    .scene = sig_scene_cb,
    .redraw_ms = sig_redraw_ms,
    .available = sig_available_cb,
};

const lm_machine_t *const LM_MACHINES[LM_NMACHINES] = {
    [LM_ALTAIR] = &ALTAIR, [LM_PDP8] = &PDP8, [LM_TAPE] = &TAPE, [LM_SIGNAL] = &SIGNAL};

/* ---- Rotation ---- */

void lm_rotation_init(lm_rotation_t *r) {
    r->cur = -1;
    r->since = 0;
}

bool lm_rotation_tick(lm_rotation_t *r, uint32_t now, int period_s,
                      const bool drawable[LM_NMACHINES]) {
    if (period_s < LM_PERIOD_MIN_S)
        period_s = LM_PERIOD_MIN_S;
    if (r->cur >= 0 && drawable[r->cur]) {
        if (now - r->since < (uint32_t)period_s * 1000u)
            return false;
        for (int k = 1; k < LM_NMACHINES; k++) {
            int i = (r->cur + k) % LM_NMACHINES;
            if (drawable[i]) {
                r->cur = i;
                r->since = now;
                return true;
            }
        }
        /* The only one that fits: it stays, and keeps running. */
        r->since = now;
        return false;
    }
    int start = r->cur < 0 ? 0 : r->cur + 1;
    for (int k = 0; k < LM_NMACHINES; k++) {
        int i = (start + k) % LM_NMACHINES;
        if (drawable[i]) {
            r->cur = i;
            r->since = now;
            return true;
        }
    }
    if (r->cur < 0)
        return false;
    r->cur = -1;
    return true;
}
