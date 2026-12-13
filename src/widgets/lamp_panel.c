/* lamp_panel.c — the footer's lamp panel: the Altair 8800 (WI #4777, sprint
 * 044), the PDP-8/I (WI #4783, sprint 045) and the one-tape machine (WI
 * #5381, sprint 053), one at a time. See the header; the machines and the
 * rotation are src/lampmach.c. */
#include "widgets/lamp_panel.h"

#include <string.h>

#include "lampmach.h"
#include "widgets/common.h"

/* The mock-ups' weights as the repo's fonts (lampmach.c maps each machine's
 * labels onto these two). */
static const lv_font_t *font_of(int f) {
    switch (f) {
    case LM_FONT_24: return &lv_font_montserrat_bold_24;
    case LM_FONT_14: return &lv_font_montserrat_bold_14;
    case LM_FONT_16: return &lv_font_montserrat_bold_16;
    case LM_FONT_36: return &lv_font_montserrat_bold_36;
    default: return &lv_font_montserrat_bold_20;
    }
}

/* lampmach's text measure, installed at create (sprint 054): the real width,
 * so the-signal's header and log line lay out as they will draw. */
static int text_width(const char *text, int font, int letter_space) {
    return (int)lv_text_get_width(text, (uint32_t)strlen(text), font_of(font), letter_space);
}

/* One panel on the screen, so its state is file-static. */
static lm_layout_t g_lay[LM_NMACHINES];               /* each machine at the current width */
static lv_color_t g_pal[LM_NMACHINES][LM_MAX_COLOURS][LM_LEVELS]; /* mixed once */
static lv_obj_t *g_lamp[LM_MAX_LAMPS];                 /* by layout index */
static int8_t g_shown[LM_MAX_LAMPS];
static float g_frac[LM_MAX_LAMPS];
static lm_rotation_t g_rot;
static int g_period_s = LM_PERIOD_DEFAULT_S;
static int32_t g_w = -1;
static uint32_t g_last_tick;
static lv_timer_t *g_timer;
static uint32_t g_period_ms = LM_REDRAW_MS;    /* the machine on screen's redraw period */

/* A self-drawing machine's picture: the one on screen and the one before, so
 * a redraw repaints only what differs. Two, swapped, rather than copied. */
static lm_scene_t g_scenes[2];
static lm_scene_t *g_scene = &g_scenes[0], *g_prev = &g_scenes[1];
static lv_obj_t *g_canvas; /* the one callback-drawn object */

static void no_scroll(lv_obj_t *o) {
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
}

/* A label whose baseline is at `base` (the mock-ups place text by its
 * baseline), left-aligned at `x` or centred on it. */
static void label(lv_obj_t *parent, const lm_label_t *b) {
    const lv_font_t *font = font_of(b->font);
    lv_obj_t *l = lv_label_create(parent);
    no_scroll(l);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(b->rgb), 0);
    lv_label_set_text_static(l, b->text);
    int32_t x = b->x;
    if (b->centre)
        x -= lv_text_get_width(b->text, (uint32_t)strlen(b->text), font, 0) / 2;
    lv_obj_set_pos(l, x, b->base - (font->line_height - font->base_line));
}

/* ---- A self-drawing machine's scene ---- */

static lv_color_t hex(uint32_t rgb) { return lv_color_hex(rgb); }

static bool meet(lv_area_t *out, const lv_area_t *a, const lv_area_t *b) {
    out->x1 = LV_MAX(a->x1, b->x1), out->y1 = LV_MAX(a->y1, b->y1);
    out->x2 = LV_MIN(a->x2, b->x2), out->y2 = LV_MIN(a->y2, b->y2);
    return out->x1 <= out->x2 && out->y1 <= out->y2;
}

/* One UTF-8 character at t[*i], advancing *i (the feed's text is valid
 * UTF-8; libkdash decoded it from JSON). */
static uint32_t utf8_next(const char *t, uint32_t *i) {
    const unsigned char *u = (const unsigned char *)t + *i;
    uint32_t c = u[0];
    int n = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    if (n)
        c &= 0x3Fu >> n;
    for (int k = 1; k <= n && u[k]; k++)
        c = c << 6 | (u[k] & 0x3Fu);
    *i += 1;
    while (n-- > 0 && t[*i])
        *i += 1;
    return c;
}

/* One primitive, offset to the object's absolute position. `glow` draws the
 * shared glow pass instead: the same stroke LM_GLOW_EXTRA wider, its colour
 * LM_GLOW_MIX percent over the card, all opaque. */
static void draw_prim(lv_layer_t *layer, const lm_scene_t *s, const lm_prim_t *p, int ox, int oy,
                      uint32_t card, bool glow) {
    int w = p->width + (glow ? LM_GLOW_EXTRA : 0);
    lv_color_t col = hex(glow ? lm_glow_rgb(card, p->rgb) : p->rgb);
    switch (p->kind) {
    case LM_P_LINE: {
        lv_draw_line_dsc_t d;
        lv_draw_line_dsc_init(&d);
        d.p1.x = ox + p->x0, d.p1.y = oy + p->y0;
        d.p2.x = ox + p->x1, d.p2.y = oy + p->y1;
        d.width = w;
        d.color = col;
        d.opa = LV_OPA_COVER;
        d.round_start = d.round_end = glow;
        lv_draw_line(layer, &d);
        break;
    }
    case LM_P_RECT: {
        /* LVGL draws a border inward from the area; the scene gives the
         * outline's centre line. */
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.bg_opa = LV_OPA_TRANSP;
        d.border_width = w;
        d.border_color = col;
        d.border_opa = LV_OPA_COVER;
        d.radius = glow ? w / 2 : 0;
        int out = w / 2;
        lv_area_t a = {ox + p->x0 - out, oy + p->y0 - out, ox + p->x1 + (w - out) - 1,
                       oy + p->y1 + (w - out) - 1};
        lv_draw_rect(layer, &d, &a);
        break;
    }
    case LM_P_ARC: {
        lv_draw_arc_dsc_t d;
        lv_draw_arc_dsc_init(&d);
        d.center.x = ox + p->x0, d.center.y = oy + p->y0;
        d.radius = (uint16_t)(p->r + (w + 1) / 2); /* the outer edge */
        d.width = w;
        d.start_angle = p->a0;
        d.end_angle = p->a1;
        d.color = col;
        d.opa = LV_OPA_COVER;
        d.rounded = glow;
        lv_draw_arc(layer, &d);
        break;
    }
    case LM_P_TRI: {
        lv_draw_triangle_dsc_t d;
        lv_draw_triangle_dsc_init(&d);
        d.p[0].x = ox + p->x0, d.p[0].y = oy + p->y0;
        d.p[1].x = ox + p->x1, d.p[1].y = oy + p->y1;
        d.p[2].x = ox + p->x2, d.p[2].y = oy + p->y2;
        d.bg_color = col;
        d.bg_opa = LV_OPA_COVER;
        lv_draw_triangle(layer, &d);
        break;
    }
    case LM_P_POLY: {
        /* Segment by segment, round at the corners and butt at the ends: a
         * canvas path with lineJoin round. A closed path is round
         * everywhere. */
        const int16_t (*xy)[2] = lm_prim_pts(s, p);
        int n = p->npts, segs = p->close ? n : n - 1;
        lv_draw_line_dsc_t d;
        lv_draw_line_dsc_init(&d);
        d.width = w;
        d.color = col;
        d.opa = LV_OPA_COVER;
        for (int k = 0; k < segs; k++) {
            int j = (k + 1) % n;
            d.p1.x = ox + xy[k][0], d.p1.y = oy + xy[k][1];
            d.p2.x = ox + xy[j][0], d.p2.y = oy + xy[j][1];
            d.round_start = p->close || k > 0;
            d.round_end = p->close || k < segs - 1;
            lv_draw_line(layer, &d);
        }
        break;
    }
    case LM_P_DOT: {
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.bg_color = col;
        d.bg_opa = LV_OPA_COVER;
        d.radius = LV_RADIUS_CIRCLE;
        int x = ox + p->x0 - p->r / 2, y = oy + p->y0 - p->r / 2;
        lv_area_t a = {x, y, x + p->r - 1, y + p->r - 1};
        lv_draw_rect(layer, &d, &a);
        break;
    }
    case LM_P_CELLS: {
        /* One glyph per cell, each centred in its own; only the cells the
         * area being drawn touches. */
        const lv_font_t *font = font_of(p->font);
        lv_draw_label_dsc_t d;
        lv_draw_label_dsc_init(&d);
        d.font = font;
        d.color = col;
        d.opa = LV_OPA_COVER;
        int32_t lh = lv_font_get_line_height(font), top = oy + p->y0 - lh / 2;
        const lv_area_t *clip = &layer->_clip_area;
        if (top > clip->y2 || top + lh < clip->y1)
            break;
        uint32_t i = 0;
        const char *t = lm_prim_text(s, p);
        for (int k = 0; t[i]; k++) {
            uint32_t ch = utf8_next(t, &i);
            if (ch == ' ')
                continue;
            int32_t cx = ox + lm_cell_x(p, k), half = p->r / 32 + 2;
            if (cx + half < clip->x1 || cx - half > clip->x2)
                continue;
            lv_point_t at = {cx - (int32_t)lv_font_get_glyph_width(font, ch, 0) / 2, top};
            lv_draw_character(layer, &d, &at, ch);
        }
        break;
    }
    case LM_P_TEXT: {
        const lv_font_t *font = font_of(p->font);
        lv_draw_label_dsc_t d;
        lv_draw_label_dsc_init(&d);
        d.text = lm_prim_text(s, p);
        d.font = font;
        d.color = col;
        d.opa = LV_OPA_COVER;
        d.letter_space = p->letter_space;
        int32_t top = oy + p->y0 - (font->line_height - font->base_line);
        int32_t x = ox + p->x0, span = 2000;
        lv_area_t a = {x, top, x + span, top + font->line_height - 1};
        d.align = LV_TEXT_ALIGN_LEFT;
        if (p->align == LM_AL_CENTRE) {
            a.x1 = x - span / 2, a.x2 = x + span / 2;
            d.align = LV_TEXT_ALIGN_CENTER;
        } else if (p->align == LM_AL_RIGHT) {
            a.x1 = x - span, a.x2 = x;
            d.align = LV_TEXT_ALIGN_RIGHT;
        }
        lv_draw_label(layer, &d, &a);
        break;
    }
    default: break;
    }
}

/* The scene's primitives, offset by (ox, oy), into `layer` within its clip
 * area. `only` > 0 draws only primitives clipped to that clip id; `skip` > 0
 * draws all but those. Two passes: every glow first, then every primitive,
 * so a glow always sits under the strokes, as the mock-ups draw it. Drawn per
 * primitive, a multi-segment line's next glow painted over the previous
 * segment's stroke at every joint, and a lit curve read as dashed (WI #5419). */
static void draw_prims(lv_layer_t *layer, const lm_scene_t *s, int ox, int oy, uint32_t card,
                       int only, int skip) {
    const lv_area_t clip0 = layer->_clip_area;
    for (int pass = 0; pass < 2; pass++) {
        bool glow = pass == 0;
        for (int i = 0; i < s->nprims; i++) {
            const lm_prim_t *p = &s->prims[i];
            if ((glow && !p->glow) || (only && p->clip != only) || (skip && p->clip == skip))
                continue;
            /* Skip what the area being drawn does not touch: a step repaints
             * a strip, not the card. */
            lm_rect_t b = lm_prim_bbox(s, p);
            lv_area_t ba = {ox + b.x, oy + b.y, ox + b.x + b.w - 1, oy + b.y + b.h - 1};
            lv_area_t clip;
            if (b.w <= 0 || b.h <= 0 || !meet(&clip, &ba, &clip0))
                continue;
            layer->_clip_area = clip; /* the primitive's own clip, too, via its box */
            draw_prim(layer, s, p, ox, oy, card, glow);
        }
    }
    layer->_clip_area = clip0;
}

/* ---- The off-screen rectangle (sprint 054) ----
 *
 * A scene may name one clip rectangle (lm_scene_t.offscreen) whose primitives
 * are drawn into a canvas in ordinary RAM and copied to the screen as an
 * opaque image. On rpi53 the display buffer IS the DRM framebuffer, so every
 * anti-aliased glyph edge drawn straight to it blends against slow memory;
 * drawn here it blends in cached RAM and reaches the framebuffer as a plain
 * copy. the-signal's scene box uses it. One buffer, static, allocated once
 * with the process: the widest panel (3792 px) by the scene box (120 px). */
#define OFF_MAX_W 3792
#define OFF_MAX_H 120
static uint32_t g_off_px[OFF_MAX_W * OFF_MAX_H]; /* XRGB8888, 1,820,160 bytes */
static lv_draw_buf_t g_off_buf;
static lv_obj_t *g_off;     /* the canvas, or NULL: everything drawn directly */
static lm_rect_t g_off_rect; /* where, in the card's frame */
static int g_off_clip;       /* the clip id whose primitives it holds */

/* Draw the off-screen primitives touching `area` (card frame; NULL: all)
 * into the canvas, on the card's colour. The canvas invalidates itself. */
static void off_render(const lm_scene_t *s, const lm_rect_t *area, uint32_t card) {
    lv_area_t a = {0, 0, g_off_rect.w - 1, g_off_rect.h - 1};
    if (area) {
        lv_area_t d = {area->x - g_off_rect.x, area->y - g_off_rect.y,
                       area->x - g_off_rect.x + area->w - 1, area->y - g_off_rect.y + area->h - 1};
        lv_area_t all = a;
        if (!meet(&a, &d, &all))
            return;
    }
    lv_layer_t layer;
    lv_canvas_init_layer(g_off, &layer);
    layer._clip_area = a;
    lv_draw_rect_dsc_t bg;
    lv_draw_rect_dsc_init(&bg);
    bg.bg_color = hex(card);
    bg.bg_opa = LV_OPA_COVER;
    lv_draw_rect(&layer, &bg, &a);
    draw_prims(&layer, s, -g_off_rect.x, -g_off_rect.y, card, g_off_clip, 0);
    lv_canvas_finish_layer(g_off, &layer);
}

/* The canvas for a scene that names an off-screen rectangle that fits. */
static void off_create(lv_obj_t *panel, const lm_scene_t *s, uint32_t card) {
    if (!s->offscreen || s->offscreen > s->nclips)
        return;
    lm_rect_t r = s->clips[s->offscreen - 1];
    if (r.w <= 0 || r.h <= 0 || r.w > OFF_MAX_W || r.h > OFF_MAX_H)
        return; /* drawn directly, as before */
    if (lv_draw_buf_init(&g_off_buf, (uint32_t)r.w, (uint32_t)r.h, LV_COLOR_FORMAT_XRGB8888,
                         (uint32_t)r.w * 4, g_off_px, sizeof(g_off_px)) != LV_RESULT_OK)
        return;
    g_off = lv_canvas_create(panel);
    no_scroll(g_off);
    lv_obj_set_pos(g_off, r.x, r.y);
    lv_canvas_set_draw_buf(g_off, &g_off_buf);
    g_off_rect = r;
    g_off_clip = s->offscreen;
    off_render(s, NULL, card);
}

static void scene_draw_cb(lv_event_t *e) {
    if (g_rot.cur < 0)
        return;
    lv_obj_t *obj = lv_event_get_target(e);
    lv_area_t c;
    lv_obj_get_coords(obj, &c);
    draw_prims(lv_event_get_layer(e), g_scene, c.x1, c.y1, LM_MACHINES[g_rot.cur]->card_rgb, 0,
               g_off ? g_off_clip : 0);
}

/* Ask the machine for its picture and repaint what changed. */
static void paint_scene(const lm_machine_t *M) {
    lm_scene_t *t = g_prev;
    g_prev = g_scene;
    g_scene = t;
    M->scene(g_scene);
    lm_rect_t dirty[LM_MAX_DIRTY];
    int n = lm_scene_diff(g_prev, g_scene, dirty, LM_MAX_DIRTY);
    lv_area_t c;
    lv_obj_get_coords(g_canvas, &c);
    bool off = false;
    lm_rect_t ou = {0, 0, 0, 0}; /* the dirty boxes' union inside the canvas */
    for (int i = 0; i < n; i++) {
        lv_area_t a = {c.x1 + dirty[i].x, c.y1 + dirty[i].y, c.x1 + dirty[i].x + dirty[i].w - 1,
                       c.y1 + dirty[i].y + dirty[i].h - 1};
        lv_obj_invalidate_area(g_canvas, &a);
        if (g_off) {
            int x0 = dirty[i].x, y0 = dirty[i].y, x1 = x0 + dirty[i].w, y1 = y0 + dirty[i].h;
            if (off) {
                x0 = LV_MIN(x0, ou.x), y0 = LV_MIN(y0, ou.y);
                x1 = LV_MAX(x1, ou.x + ou.w), y1 = LV_MAX(y1, ou.y + ou.h);
            }
            ou = (lm_rect_t){(int16_t)x0, (int16_t)y0, (int16_t)(x1 - x0), (int16_t)(y1 - y0)};
            off = true;
        }
    }
    if (off)
        off_render(g_scene, &ou, M->card_rgb);
}

static void paint(void) {
    if (g_rot.cur < 0)
        return;
    const lm_machine_t *M = LM_MACHINES[g_rot.cur];
    if (M->scene) {
        if (g_canvas)
            paint_scene(M);
        return;
    }
    const lm_layout_t *L = &g_lay[g_rot.cur];
    for (int i = 0; i < L->nlamps; i++) {
        int lv = lm_level(g_frac[L->lamps[i].id]);
        if (g_shown[i] == lv)
            continue; /* repaint only lamps whose level changed */
        g_shown[i] = (int8_t)lv;
        lv_obj_set_style_bg_color(g_lamp[i], g_pal[g_rot.cur][L->lamps[i].pal][lv], 0);
    }
}

/* Clear the card and draw the machine on screen: a plain cut. */
static void build(lv_obj_t *panel) {
    lv_obj_clean(panel);
    g_canvas = NULL;
    g_off = NULL;
    memset(g_lamp, 0, sizeof(g_lamp));
    memset(g_shown, -1, sizeof(g_shown));
    if (g_rot.cur < 0) {
        lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    const lm_machine_t *M = LM_MACHINES[g_rot.cur];
    const lm_layout_t *L = &g_lay[g_rot.cur];
    lv_obj_set_width(panel, g_w);
    lv_obj_set_style_bg_color(panel, lv_color_hex(M->card_rgb), 0);
    if (M->scene) {
        /* One object the size of the card, drawn from the scene. */
        g_canvas = lv_obj_create(panel);
        lv_obj_remove_style_all(g_canvas);
        no_scroll(g_canvas);
        lv_obj_set_pos(g_canvas, 0, 0);
        lv_obj_set_size(g_canvas, g_w, LAMP_PANEL_H);
        lv_obj_add_event_cb(g_canvas, scene_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
        lm_scene_clear(g_scene);
        paint_scene(M); /* the new object is invalid already; this fills g_scene */
        off_create(panel, g_scene, M->card_rgb); /* above g_canvas, if the scene names one */
        lv_obj_clear_flag(panel, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    for (int i = 0; i < L->nlamps; i++) {
        const lm_lamp_t *l = &L->lamps[i];
        lv_obj_t *o = lv_obj_create(panel);
        no_scroll(o);
        lv_obj_set_pos(o, l->x, l->y);
        lv_obj_set_size(o, l->w, l->h);
        lv_obj_set_style_radius(o, L->radius, 0);
        lv_obj_set_style_border_width(o, 0, 0);
        lv_obj_set_style_pad_all(o, 0, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(o, g_pal[g_rot.cur][l->pal][0], 0);
        g_lamp[i] = o;
    }
    for (int i = 0; i < L->nlabels; i++)
        label(panel, &L->labels[i]);
    paint();
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_HIDDEN);
}

/* Let the rotation decide what is on screen; on a change, start the new
 * machine from reset and redraw. `relaid` forces the redraw (the width
 * changed under the machine that stays). */
static void rotate(lv_obj_t *panel, bool relaid) {
    bool drawable[LM_NMACHINES];
    for (int i = 0; i < LM_NMACHINES; i++)
        drawable[i] = g_lay[i].drawable &&
                      (!LM_MACHINES[i]->available || LM_MACHINES[i]->available());
    bool changed = lm_rotation_tick(&g_rot, lv_tick_get(), g_period_s, drawable);
    if (changed && g_rot.cur >= 0) {
        LM_MACHINES[g_rot.cur]->reset();
        memset(g_frac, 0, sizeof(g_frac));
    }
    if (changed || relaid)
        build(panel);
}

void lamp_panel_advance(lv_obj_t *panel, uint32_t ms) {
    if (!panel || g_rot.cur < 0 || lv_obj_has_flag(panel, LV_OBJ_FLAG_HIDDEN))
        return;
    LM_MACHINES[g_rot.cur]->advance(ms, g_frac);
    paint();
}

/* The machine on screen chooses how often it is redrawn (the lamp machines
 * LM_REDRAW_MS; a self-drawing one its own, read every tick). */
static void set_period(void) {
    uint32_t ms = LM_REDRAW_MS;
    if (g_rot.cur >= 0 && LM_MACHINES[g_rot.cur]->redraw_ms)
        ms = LM_MACHINES[g_rot.cur]->redraw_ms();
    if (ms < 50)
        ms = 50;
    if (ms != g_period_ms) {
        g_period_ms = ms;
        if (g_timer)
            lv_timer_set_period(g_timer, ms);
    }
}

static void tick_cb(lv_timer_t *t) {
    lv_obj_t *panel = (lv_obj_t *)lv_timer_get_user_data(t);
    uint32_t el = lv_tick_elaps(g_last_tick);
    g_last_tick = lv_tick_get();
    rotate(panel, false);
    set_period();
    /* A stalled loop does not owe the machine a burst (the mock-ups cap the
     * catch-up at 0.6 s of a 0.5 s redraw; lm_catchup_ms keeps that ratio). */
    uint32_t cap = lm_catchup_ms(g_period_ms);
    lamp_panel_advance(panel, el > cap ? cap : el);
}

lv_obj_t *lamp_panel_create(lv_obj_t *parent) {
    lm_set_text_width(text_width);
    for (int m = 0; m < LM_NMACHINES; m++) {
        const lm_machine_t *M = LM_MACHINES[m];
        for (int c = 0; c < M->ncolours; c++) {
            uint32_t pal[LM_LEVELS];
            lm_palette(M->card_rgb, M->colours[c], M->max_brightness, pal);
            for (int i = 0; i < LM_LEVELS; i++)
                g_pal[m][c][i] = lv_color_hex(pal[i]);
        }
        g_lay[m].drawable = false;
    }
    lm_rotation_init(&g_rot);
    memset(g_frac, 0, sizeof(g_frac));
    g_w = -1;

    lv_obj_t *p = lv_obj_create(parent);
    no_scroll(p);
    lv_obj_set_size(p, 0, LAMP_PANEL_H);
    lv_obj_set_style_bg_color(p, lv_color_hex(LM_MACHINES[0]->card_rgb), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, LAMP_PANEL_R, 0);
    lv_obj_set_style_border_width(p, 0, 0);
    lv_obj_set_style_pad_all(p, 0, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);

    g_last_tick = lv_tick_get();
    g_period_ms = LM_REDRAW_MS;
    g_timer = lv_timer_create(tick_cb, LM_REDRAW_MS, p);
    return p;
}

void lamp_panel_place(lv_obj_t *panel, int32_t x, int32_t w) {
    if (!panel)
        return;
    if (lv_obj_get_x(panel) != x)
        lv_obj_set_x(panel, x);
    if (w == g_w)
        return;
    g_w = w;
    for (int m = 0; m < LM_NMACHINES; m++)
        LM_MACHINES[m]->layout((int)w, &g_lay[m]);
    rotate(panel, true);
}

void lamp_panel_set_period(lv_obj_t *panel, int period_s) {
    (void)panel;
    /* Zero is a dev-command state that never saw a poll, not a period. */
    g_period_s = period_s > 0 ? period_s : LM_PERIOD_DEFAULT_S;
}

void lamp_panel_show(lv_obj_t *panel, int machine) {
    if (!panel || machine < 0 || machine >= LM_NMACHINES || !g_lay[machine].drawable)
        return;
    if (g_rot.cur == machine)
        return;
    g_rot.cur = machine;
    g_rot.since = lv_tick_get();
    LM_MACHINES[machine]->reset();
    memset(g_frac, 0, sizeof(g_frac));
    build(panel);
    set_period();
}

uint32_t lamp_panel_period_ms(void) { return g_period_ms; }

void lamp_panel_offscreen(int *x, int *y, int *w, int *h) {
    *x = g_off ? g_off_rect.x : 0, *y = g_off ? g_off_rect.y : 0;
    *w = g_off ? g_off_rect.w : 0, *h = g_off ? g_off_rect.h : 0;
}
