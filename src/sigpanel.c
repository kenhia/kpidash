/* sigpanel.c — the-signal's panel (WI #5405, sprint 054). See the header. */
#include "sigpanel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <kdash/kdash_freshness.h>

#define SIG_PI 3.14159265358979323846

/* ---- The record ---- */

/* The one instance and a scratch to parse into, so a rejected record never
 * touches it. 90,312 bytes each on aarch64: static, never on the stack. */
static kdash_signal_panel_t g_rec, g_scratch;
static bool g_have;
static char *g_raw; /* the last value seen, so an unchanged poll is a strcmp */
static long long g_now;

/* Per-layer motion: the offset and angle at t0, and the speeds since. */
typedef struct {
    float vx, spin;
    double t0, x0, a0;
} sig_mo_t;

static sig_mo_t g_mo[KDASH_SIGNAL_LAYERS_MAX];
static int g_mo_n;
static char g_mo_id[KDASH_SIGNAL_ID_MAX];
static uint64_t g_clock_ms; /* motion clock since scene.id changed */

static double mo_x(const sig_mo_t *m, double t) { return m->x0 + m->vx * (t - m->t0); }
static double mo_a(const sig_mo_t *m, double t) { return m->a0 + m->spin * (t - m->t0); }

static void adopt_motion(const kdash_signal_panel_t *r) {
    if (strcmp(r->scene_id, g_mo_id) != 0) {
        snprintf(g_mo_id, sizeof(g_mo_id), "%s", r->scene_id);
        g_clock_ms = 0;
        g_mo_n = 0;
    }
    double t = sig_time_s();
    for (int i = 0; i < r->layers_count; i++) {
        const kdash_signal_layer_t *l = &r->layers[i];
        sig_mo_t *m = &g_mo[i];
        if (i >= g_mo_n) { /* new: as if it had moved since the id changed */
            *m = (sig_mo_t){l->vx, l->spin, 0, 0, 0};
        } else if (m->vx != l->vx || m->spin != l->spin) {
            /* carry on from where the layer is; do not jump */
            m->x0 = mo_x(m, t);
            m->a0 = mo_a(m, t);
            m->t0 = t;
            m->vx = l->vx;
            m->spin = l->spin;
        }
    }
    g_mo_n = r->layers_count;
}

int sig_observe(const char *json) {
    if (!json)
        return 0;
    if (g_raw && strcmp(json, g_raw) == 0)
        return 0;
    free(g_raw);
    g_raw = strdup(json);
    if (!kdash_parse_signal_panel(json, strlen(json), &g_scratch))
        return -1;
    if (g_have && memcmp(&g_scratch, &g_rec, sizeof(g_rec)) == 0)
        return 0;
    g_rec = g_scratch;
    g_have = true;
    adopt_motion(&g_rec);
    return 1;
}

const kdash_signal_panel_t *sig_record(void) { return g_have ? &g_rec : NULL; }

void sig_reset(void) {
    free(g_raw);
    g_raw = NULL;
    memset(&g_rec, 0, sizeof(g_rec));
    g_have = false;
    g_now = 0;
    g_mo_n = 0;
    g_mo_id[0] = '\0';
    g_clock_ms = 0;
}

void sig_set_now(long long now) { g_now = now; }

bool sig_stale(void) {
    return g_have &&
           kdash_cadence_stale(g_rec.ts, g_rec.expected_refresh_s, g_now, KDASH_CADENCE_GRACE_S);
}

long long sig_age_s(void) {
    if (!g_have)
        return 0;
    long long a = g_now - (long long)floor(g_rec.ts);
    return a > 0 ? a : 0;
}

/* ---- Motion ---- */

uint32_t sig_step_ms(void) {
    uint32_t ms = g_have && g_rec.redraw_ms > 0 ? (uint32_t)g_rec.redraw_ms : SIG_TICK_MAX_MS;
    return ms < SIG_REDRAW_MIN_MS ? SIG_REDRAW_MIN_MS : ms;
}

uint32_t sig_redraw_ms(void) {
    uint32_t ms = sig_step_ms();
    return ms > SIG_TICK_MAX_MS ? SIG_TICK_MAX_MS : ms;
}

void sig_advance(uint32_t ms) {
    if (g_have && !sig_stale())
        g_clock_ms += ms;
}

double sig_time_s(void) {
    uint64_t step = sig_step_ms();
    return (double)(g_clock_ms / step * step) / 1000.0;
}

/* The diamond's clock: the motion clock in whole panel ticks. */
static double tick_time_s(void) {
    uint64_t step = sig_redraw_ms();
    return (double)(g_clock_ms / step * step) / 1000.0;
}

/* ---- Pieces ---- */

void sig_ago(long long s, char *out, size_t n) {
    if (s < 0)
        s = 0;
    if (s < 5400)
        snprintf(out, n, "%lld min", (s + 30) / 60);
    else if (s < 172800)
        snprintf(out, n, "%lld h", (s + 1800) / 3600);
    else
        snprintf(out, n, "%lld days", (s + 43200) / 86400);
}

void sig_upper(const char *in, char *out, size_t n) {
    size_t i = 0;
    if (!n)
        return;
    for (; in[i] && i + 1 < n; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c >= 'a' && c <= 'z')
            c -= 32;
        /* Latin-1 à..þ (UTF-8 C3 A0..BE), not ÷ (C3 B7): minus 0x20 */
        else if (i > 0 && (unsigned char)in[i - 1] == 0xC3 && c >= 0xA0 && c <= 0xBE && c != 0xB7)
            c -= 0x20;
        out[i] = (char)c;
    }
    out[i] = '\0';
}

static int u8_chars(const char *s) {
    int n = 0;
    for (; *s; s++)
        n += ((unsigned char)*s & 0xC0) != 0x80;
    return n;
}

/* Byte length after dropping the last character of s[0..len). */
static size_t u8_drop_last(const char *s, size_t len) {
    while (len > 0) {
        len--;
        if (((unsigned char)s[len] & 0xC0) != 0x80)
            break;
    }
    return len;
}

static const char ELLIPSIS[] = "\xE2\x80\xA6"; /* U+2026, in the fonts' range */

/* The mock-up's `l.replace(/.…?$/, '…')`: an ellipsis replaces the last
 * character, and the one before it if the line already ends in one. */
static void shorten(char *l) {
    size_t len = strlen(l), el = sizeof(ELLIPSIS) - 1;
    if (len >= el && memcmp(l + len - el, ELLIPSIS, el) == 0)
        len -= el;
    len = u8_drop_last(l, len);
    memcpy(l + len, ELLIPSIS, el + 1);
}

/* dst = a, then " " and b[0..bl) if a is not empty, cut to fit SIG_LINE_MAX. */
static void join_word(char *dst, const char *a, const char *b, size_t bl) {
    size_t al = strlen(a), at = 0;
    if (al > SIG_LINE_MAX - 1)
        al = SIG_LINE_MAX - 1;
    memmove(dst, a, al);
    at = al;
    if (al && at < SIG_LINE_MAX - 1)
        dst[at++] = ' ';
    if (bl > SIG_LINE_MAX - 1 - at)
        bl = SIG_LINE_MAX - 1 - at;
    memcpy(dst + at, b, bl);
    dst[at + bl] = '\0';
}

int sig_wrap(const char *s, int w, int font, char out[][SIG_LINE_MAX], int n) {
    if (n <= 0)
        return 0;
    char line[SIG_LINE_MAX] = "", longer[SIG_LINE_MAX];
    int count = 0; /* lines finished, kept or not */
    const char *p = s;
    for (;;) {
        const char *sp = strchr(p, ' ');
        size_t wl = sp ? (size_t)(sp - p) : strlen(p);
        join_word(longer, line, p, wl);
        if (!line[0] || lm_text_width(longer, font, 0) <= w) {
            memcpy(line, longer, sizeof(line));
        } else {
            if (count < n)
                memcpy(out[count], line, SIG_LINE_MAX);
            count++;
            join_word(line, "", p, wl);
        }
        if (!sp)
            break;
        p = sp + 1;
    }
    if (count < n)
        memcpy(out[count], line, SIG_LINE_MAX);
    count++;
    if (count > n) {
        count = n;
        size_t len = strlen(out[n - 1]);
        if (len + sizeof(ELLIPSIS) <= SIG_LINE_MAX)
            memcpy(out[n - 1] + len, ELLIPSIS, sizeof(ELLIPSIS));
    }
    for (int i = 0; i < count; i++)
        while (u8_chars(out[i]) > 2 && lm_text_width(out[i], font, 0) > w)
            shorten(out[i]);
    return count;
}

/* ---- Layout and picture ---- */

bool sig_drawable(int w) { return w >= SIG_MIN_W; }

/* Pixels: round to the nearest, and keep inside int16 (the scene's type).
 * A coordinate past ±16000 is a writer's error, far outside any panel. */
static int px(double v) {
    v = floor(v + 0.5);
    return v < -16000 ? -16000 : v > 16000 ? 16000 : (int)v;
}

typedef struct {
    lm_scene_t *s;
    bool stale;
    int clip; /* the scene box's clip id */
    int dropped;
} ctx_t;

static uint32_t paint(const ctx_t *c, uint32_t rgb) {
    return c->stale ? lm_mix(SIG_BG_RGB, rgb, SIG_STALE_MIX) : rgb;
}

static int stroke_w(float w) {
    int v = px(w);
    return v < 1 ? 1 : v;
}

static void count(ctx_t *c, const lm_prim_t *p) {
    if (!p)
        c->dropped++;
}

static void text(ctx_t *c, const char *t, int x, int base, int font, int align, int space,
                 uint32_t rgb) {
    if (t && *t)
        count(c, lm_scene_text(c->s, t, x, base, font, align, space, rgb));
}

static void poly2(ctx_t *c, int x0, int y0, int x1, int y1, int w, uint32_t rgb, bool glow) {
    const int16_t xy[2][2] = {{(int16_t)x0, (int16_t)y0}, {(int16_t)x1, (int16_t)y1}};
    count(c, lm_scene_poly(c->s, xy, 2, false, w, rgb, glow));
}

static void frame(ctx_t *c, const kdash_signal_panel_t *r, int w) {
    uint32_t a = paint(c, r->accent);
    count(c, lm_scene_rect(c->s, 1, 1, w - 1, SIG_H - 1, 2,
                           lm_mix(SIG_BG_RGB, r->accent,
                                  c->stale ? SIG_FRAME_MIX_STALE : SIG_FRAME_MIX),
                           false));
    const int16_t tl[3][2] = {{2, 30}, {2, 2}, {30, 2}};
    const int16_t br[3][2] = {{(int16_t)(w - 2), SIG_H - 30},
                              {(int16_t)(w - 2), SIG_H - 2},
                              {(int16_t)(w - 30), SIG_H - 2}};
    count(c, lm_scene_poly(c->s, tl, 3, false, 4, a, false));
    count(c, lm_scene_poly(c->s, br, 3, false, 4, a, false));
}

static void header(ctx_t *c, const kdash_signal_panel_t *r, int w) {
    char title[KDASH_SIGNAL_SHORT_MAX], right[KDASH_SIGNAL_LONG_MAX + 32];
    sig_upper(r->title, title, sizeof(title));
    /* A canvas spaces after every character, the last included; LVGL only
     * between them. The mock-up's measure is the canvas's, so add the one
     * space back: at 15 cards (372 px) it decides whether the title stays. */
    int title_w = lm_text_width(title, LM_FONT_20, SIG_TITLE_SPACE) + SIG_TITLE_SPACE;
#define FITS(str) (SIG_PAD + title_w + 30 + lm_text_width((str), LM_FONT_20, 0) + 30 + SIG_PAD <= w)
    uint32_t colour = SIG_MUTED_RGB;
    int n = r->waiting;
    if (c->stale) {
        char ago[32];
        sig_ago(sig_age_s(), ago, sizeof(ago));
        snprintf(right, sizeof(right), "NO SIGNAL \xC2\xB7 %s", ago);
        colour = SIG_ORANGE_RGB;
    } else if (n) {
        if (n == 1)
            snprintf(right, sizeof(right), "1 DECISION WAITING");
        else
            snprintf(right, sizeof(right), "%d DECISIONS WAITING", n);
        if (!FITS(right))
            snprintf(right, sizeof(right), "%d WAITING", n);
        colour = SIG_ORANGE_RGB;
    } else {
        snprintf(right, sizeof(right), "%s", FITS(r->act) ? r->act : "");
    }
    int rw = right[0] ? lm_text_width(right, LM_FONT_20, 0) : 0;
    text(c, right, w - SIG_PAD, SIG_HEAD_BASE, LM_FONT_20, LM_AL_RIGHT, 0, colour);
    if (n && !c->stale) { /* a lit diamond, filled every other second */
        int x = w - SIG_PAD - rw - 18, y = 23;
        if (fmod(tick_time_s(), 2.0) < 1.0) {
            count(c, lm_scene_tri(c->s, x - 9, y, x, y - 9, x + 9, y, SIG_ORANGE_RGB));
            count(c, lm_scene_tri(c->s, x - 9, y, x + 9, y, x, y + 9, SIG_ORANGE_RGB));
        }
        const int16_t d[4][2] = {{(int16_t)(x - 9), (int16_t)y},
                                 {(int16_t)x, (int16_t)(y - 9)},
                                 {(int16_t)(x + 9), (int16_t)y},
                                 {(int16_t)x, (int16_t)(y + 9)}};
        count(c, lm_scene_poly(c->s, d, 4, true, 2, SIG_ORANGE_RGB, false));
    }
    if (!right[0] || FITS(right))
        text(c, title, SIG_PAD, SIG_HEAD_BASE, LM_FONT_20, LM_AL_LEFT, SIG_TITLE_SPACE,
             paint(c, r->accent));
#undef FITS
}

static void ruler(ctx_t *c, const kdash_signal_panel_t *r, int w) {
    int x0 = SIG_PAD, x1 = w - SIG_PAD, y = SIG_GAUGE_Y;
    poly2(c, x0, y, x1, y, 2, SIG_FAINT_RGB, false);
    if (!r->has_gauge || !(r->gauge_of > 0))
        return;
    double of = r->gauge_of, at = r->gauge_at;
#define GX(v) px(x0 + (x1 - x0) * (v) / of)
    for (int d = 0; d <= (int)floor(of); d++) {
        int big = d % 3 == 0 ? 8 : 4;
        poly2(c, GX(d), y - big, GX(d), y + big, 2,
              d <= at ? paint(c, SIG_GREEN_RGB) : SIG_FAINT_RGB, false);
    }
    int xa = GX(at);
    if (xa > x0)
        poly2(c, x0, y, xa, y, 3, paint(c, SIG_GREEN_RGB), !c->stale);
    count(c, lm_scene_dot(c->s, xa, y, 12, paint(c, SIG_GREEN_RGB)));
#undef GX
}

static uint32_t log_rgb(const char *kind) {
    if (strcmp(kind, "ai") == 0)
        return SIG_LOG_AI_RGB;
    if (strcmp(kind, "sig") == 0)
        return SIG_LOG_SIG_RGB;
    if (strcmp(kind, "you") == 0)
        return SIG_LOG_YOU_RGB;
    if (strcmp(kind, "sys") == 0)
        return SIG_LOG_SYS_RGB;
    return SIG_MUTED_RGB;
}

static void strip(ctx_t *c, const kdash_signal_panel_t *r, int w) {
    int x = SIG_PAD, base = SIG_STRIP_BASE;
    if (r->headline_value[0]) {
        int lw = lm_text_width(r->headline_label, LM_FONT_20, 0);
        int vw = lm_text_width(r->headline_value, LM_FONT_36, 0);
        if (SIG_PAD + lw + 14 + vw + SIG_PAD <= w) {
            text(c, r->headline_label, x, base, LM_FONT_20, LM_AL_LEFT, 0,
                 paint(c, SIG_MUTED_RGB));
            x += lw + 14;
        }
        text(c, r->headline_value, x, base, LM_FONT_36, LM_AL_LEFT, 0, paint(c, SIG_WHITE_RGB));
        x += vw + 32;
        int nw = lm_text_width(r->headline_note, LM_FONT_20, 0);
        if (r->has_log ? w - SIG_PAD - x - nw - 32 >= 520 : x + nw + SIG_PAD <= w) {
            text(c, r->headline_note, x, base, LM_FONT_20, LM_AL_LEFT, 0,
                 paint(c, SIG_MUTED_RGB));
            x += nw + 32;
        }
    }
    int room = w - SIG_PAD - x;
    if (r->has_log && room >= 300) {
        static char lines[2][SIG_LINE_MAX];
        int n = sig_wrap(r->log_text, room, LM_FONT_20, lines, 2);
        uint32_t col = paint(c, log_rgb(r->log_kind));
        for (int i = 0; i < n; i++)
            text(c, lines[i], w - SIG_PAD - room, n == 1 ? base : 206 + 24 * i, LM_FONT_20,
                 LM_AL_LEFT, 0, col);
    }
}

/* ---- The scene ---- */

/* A layer's points turned by the layer's angle: the mock-up's `turned`. */
typedef struct {
    double cos, sin;
    bool spin;
} turn_t;

static void turn(const turn_t *T, double x, double y, double *ox, double *oy) {
    if (!T->spin) {
        *ox = x, *oy = y;
        return;
    }
    *ox = x * T->cos - y * T->sin;
    *oy = x * T->sin + y * T->cos;
}

/* The layer's extent along x after turning, so a wrap copy wholly outside
 * the box costs nothing. */
static void layer_extent(const kdash_signal_panel_t *r, const kdash_signal_layer_t *l,
                         const turn_t *T, double *lo, double *hi) {
    double a = INFINITY, b = -INFINITY, x, y;
#define TAKE(v, m)                                                                                 \
    do {                                                                                           \
        if ((v) - (m) < a)                                                                         \
            a = (v) - (m);                                                                         \
        if ((v) + (m) > b)                                                                         \
            b = (v) + (m);                                                                         \
    } while (0)
    for (int i = 0; i < l->line_count; i++) {
        const kdash_signal_line_t *ln = &r->lines[l->line_first + i];
        const float *p = kdash_signal_points(r, ln->p_first);
        for (int k = 0; k < ln->p_points; k++) {
            turn(T, p[2 * k], p[2 * k + 1], &x, &y);
            TAKE(x, ln->w + 6);
        }
    }
    for (int i = 0; i < l->ring_count; i++) {
        const kdash_signal_ring_t *g = &r->rings[l->ring_first + i];
        turn(T, g->x, g->y, &x, &y);
        TAKE(x, g->r + g->w + 6);
    }
    for (int i = 0; i < l->dot_count; i++) {
        const kdash_signal_dot_t *d = &r->dots[l->dot_first + i];
        const float *p = kdash_signal_points(r, d->p_first);
        for (int k = 0; k < d->p_points; k++) {
            turn(T, p[2 * k], p[2 * k + 1], &x, &y);
            TAKE(x, d->r);
        }
    }
    for (int i = 0; i < l->text_count; i++) { /* text moves but never turns */
        const kdash_signal_text_t *t = &r->texts[l->text_first + i];
        int n = u8_chars(kdash_signal_text(r, t));
        TAKE(t->x, 0);
        TAKE(t->x + n * t->pitch, 0);
    }
#undef TAKE
    *lo = a, *hi = b;
}

/* One copy of a layer, its origin at (ox, oy) in the box's frame. */
static void layer_copy(ctx_t *c, const kdash_signal_panel_t *r, const kdash_signal_layer_t *l,
                       const turn_t *T, double ox, double oy, int W) {
    const int bx = SIG_SCENE_X, by = SIG_SCENE_Y;
    double x, y;
    for (int i = 0; i < l->line_count; i++) {
        const kdash_signal_line_t *ln = &r->lines[l->line_first + i];
        const float *p = kdash_signal_points(r, ln->p_first);
        int16_t xy[KDASH_SIGNAL_NUMS_MAX / 2][2];
        for (int k = 0; k < ln->p_points; k++) {
            turn(T, p[2 * k], p[2 * k + 1], &x, &y);
            xy[k][0] = (int16_t)px(bx + ox + x), xy[k][1] = (int16_t)px(by + oy + y);
        }
        lm_prim_t *q = lm_scene_poly(c->s, (const int16_t (*)[2])xy, ln->p_points, ln->close,
                                     stroke_w(ln->w), paint(c, ln->c), ln->glow);
        count(c, q);
        if (q)
            q->clip = (uint8_t)c->clip;
    }
    for (int i = 0; i < l->ring_count; i++) {
        const kdash_signal_ring_t *g = &r->rings[l->ring_first + i];
        turn(T, g->x, g->y, &x, &y);
        lm_prim_t *q = lm_scene_arc(c->s, px(bx + ox + x), px(by + oy + y), px(g->r), 0, 360,
                                    stroke_w(g->w), paint(c, g->c), g->glow);
        count(c, q);
        if (q)
            q->clip = (uint8_t)c->clip;
    }
    for (int i = 0; i < l->dot_count; i++) {
        const kdash_signal_dot_t *d = &r->dots[l->dot_first + i];
        const float *p = kdash_signal_points(r, d->p_first);
        int dia = px(2.0 * d->r);
        for (int k = 0; k < d->p_points; k++) {
            turn(T, p[2 * k], p[2 * k + 1], &x, &y);
            int cx = px(bx + ox + x), cy = px(by + oy + y);
            if (cx < bx - dia || cx > bx + W + dia) /* outside the box: no primitive */
                continue;
            lm_prim_t *q = lm_scene_dot(c->s, cx, cy, dia, paint(c, d->c));
            count(c, q);
            if (q)
                q->clip = (uint8_t)c->clip;
        }
    }
    for (int i = 0; i < l->text_count; i++) {
        const kdash_signal_text_t *t = &r->texts[l->text_first + i];
        const char *s = kdash_signal_text(r, t);
        /* Keep only the characters whose cell centre is within a pitch of
         * the box (the mock-up's cull), and trim spaces off both ends. */
        char run[KDASH_SIGNAL_TEXT_CHARS * 4 + 1];
        size_t used = 0;
        int first = -1, k = 0;
        for (const char *q = s; *q; k++) {
            size_t len = 1;
            while (((unsigned char)q[len] & 0xC0) == 0x80)
                len++;
            double cx = ox + t->x + (k + 0.5) * t->pitch;
            bool in = cx > -t->pitch && cx < W + t->pitch;
            if (in && (first >= 0 || *q != ' ')) {
                if (first < 0)
                    first = k;
                memcpy(run + used, q, len);
                used += len;
            }
            q += len;
        }
        while (used > 0 && run[used - 1] == ' ')
            used--;
        if (first < 0 || used == 0)
            continue;
        run[used] = '\0';
        lm_prim_t *q = lm_scene_cells(c->s, run, px(bx + ox + t->x + (first + 0.5) * t->pitch),
                                      px(by + oy + t->y), px(t->pitch * 16.0), LM_FONT_20,
                                      paint(c, t->c));
        count(c, q);
        if (q)
            q->clip = (uint8_t)c->clip;
    }
}

static void scene(ctx_t *c, const kdash_signal_panel_t *r, int w, sig_stats_t *st) {
    const int W = w - 2 * SIG_SCENE_X;
    c->clip = lm_scene_clip(c->s, SIG_SCENE_X, SIG_SCENE_Y, W, SIG_SCENE_H);
    /* the scene box is drawn off-screen (sprint 054's rpi53 measurement) */
    c->s->offscreen = (uint8_t)c->clip;
    double t = sig_time_s();
    for (int i = 0; i < r->layers_count; i++) {
        const kdash_signal_layer_t *l = &r->layers[i];
        if (l->blink > 0 && fmod(t / l->blink, 1.0) >= 0.5)
            continue;
        st->layers_drawn++;
        const sig_mo_t *m = i < g_mo_n ? &g_mo[i] : NULL;
        double ang = m ? mo_a(m, t) : l->spin * t;
        turn_t T = {cos(ang * SIG_PI / 180.0), sin(ang * SIG_PI / 180.0), l->spin != 0 || ang != 0};
        double ox = l->at * W + l->x + (m ? mo_x(m, t) : l->vx * t), last = ox;
        double wrap = l->wrap;
        if (wrap > 0) { /* enough copies to cover the box */
            ox = fmod(fmod(ox, wrap) + wrap, wrap) - wrap;
            last = W + wrap;
        }
        double lo, hi;
        layer_extent(r, l, &T, &lo, &hi);
        for (int copies = 0; ox <= last && copies < 4096; copies++) {
            if (ox + hi >= -1 && ox + lo <= W + 1) {
                st->copies++;
                layer_copy(c, r, l, &T, ox, l->y, W);
            }
            if (!(wrap > 0))
                break;
            ox += wrap;
        }
    }
}

void sig_scene(int w, lm_scene_t *out, sig_stats_t *stats) {
    sig_stats_t st = {0, 0, 0};
    lm_scene_clear(out);
    const kdash_signal_panel_t *r = sig_record();
    if (r && sig_drawable(w)) {
        ctx_t c = {out, sig_stale(), 0, 0};
        frame(&c, r, w);
        header(&c, r, w);
        ruler(&c, r, w);
        strip(&c, r, w);
        scene(&c, r, w, &st);
        st.dropped = c.dropped;
    }
    if (stats)
        *stats = st;
}
