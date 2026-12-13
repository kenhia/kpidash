/* tape.c — the one-tape machine (WI #5381, sprint 053). See tape.h. */
#include "tape.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define TAPE_PI 3.14159265358979323846

/* ---- The machine ---- */

int tape_read(const tape_t *t, int p) {
    int i = p + TAPE_LEFT;
    return i < 0 || i >= TAPE_CELLS ? TAPE_BLANK : t->cell[i];
}

static void put(tape_t *t, int p, int sym) {
    int i = p + TAPE_LEFT;
    if (i >= 0 && i < TAPE_CELLS)
        t->cell[i] = (uint8_t)sym;
}

void tape_restore(tape_t *t, uint64_t count) {
    memset(t, 0, sizeof(*t));
    memset(t->cell, TAPE_BLANK, sizeof(t->cell));
    t->st = TAPE_Q1; /* a fresh tape starts carrying into cell 0 */
    t->edge = TAPE_E_NONE;
    t->count = count;
    if (count == 0)
        return;
    for (int k = 0; count; k++, count >>= 1)
        put(t, -k, (int)(count & 1));
    t->st = TAPE_Q0; /* walk right to the blank, turn, carry */
}

void tape_step(tape_t *t) {
    int sym = tape_read(t, t->pos);
    if (t->st == TAPE_Q1) {
        if (sym == 1) {
            put(t, t->pos, 0);
            t->pos--;
            t->edge = TAPE_E_11;
        } else {
            put(t, t->pos, 1);
            t->pos++;
            t->st = TAPE_Q0;
            t->count++;
            t->edge = TAPE_E_10;
        }
    } else if (sym == TAPE_BLANK) {
        t->pos--;
        t->st = TAPE_Q1;
        t->edge = TAPE_E_01;
    } else {
        t->pos++;
        t->edge = TAPE_E_00;
    }
    t->steps++;
}

int tape_advance(tape_t *t, uint32_t ms) {
    if (ms > 10 * TAPE_STEP_MS)
        ms = 10 * TAPE_STEP_MS;
    t->acc += (int32_t)ms;
    int n = 0;
    while (t->acc + TAPE_SLACK_MS >= TAPE_STEP_MS && n < 2) {
        tape_step(t);
        t->acc -= TAPE_STEP_MS;
        n++;
    }
    if (t->acc > TAPE_STEP_MS) /* a long stall is not owed */
        t->acc = 0;
    return n;
}

void tape_fmt_count(uint64_t n, char *out, size_t size) {
    char digits[24];
    int len = snprintf(digits, sizeof(digits), "%llu", (unsigned long long)n);
    char buf[32];
    int j = 0;
    for (int i = 0; i < len; i++) {
        if (i > 0 && (len - i) % 3 == 0)
            buf[j++] = ',';
        buf[j++] = digits[i];
    }
    buf[j] = '\0';
    snprintf(out, size, "%s", buf);
}

/* ---- Layout ---- */

void tape_layout(int free_w, tape_layout_t *o) {
    memset(o, 0, sizeof(*o));
    o->w = free_w;
    if (free_w < TAPE_MIN_W) {
        o->mode = TAPE_MODE_NONE;
        return;
    }
    int inner = free_w - 2 * TAPE_PAD;
    if (free_w >= TAPE_FULL_W) {
        o->mode = TAPE_MODE_FULL;
        o->dw = (int)lround(inner * 0.38);
        if (o->dw > TAPE_DIAG_MAX)
            o->dw = TAPE_DIAG_MAX;
        o->tw = inner - o->dw - TAPE_DIAG_GAP;
        int ox = TAPE_PAD + o->tw + TAPE_DIAG_GAP;
        o->q0x = (int)lround(ox + o->dw * 0.26);
        o->q1x = (int)lround(ox + o->dw * 0.74);
    } else {
        o->mode = TAPE_MODE_TAPE;
        o->tw = inner;
    }
    o->cx = TAPE_PAD + (int)lround(o->tw / 2.0);
}

/* ---- Picture ---- */

static uint32_t mixc(uint32_t a, uint32_t b, double t) {
    uint32_t out = 0;
    for (int s = 16; s >= 0; s -= 8) {
        double ca = (double)(a >> s & 0xff), cb = (double)(b >> s & 0xff);
        out |= (uint32_t)floor(ca + (cb - ca) * t + 0.5) << s;
    }
    return out;
}

/* The mock-up places most text by its middle (canvas textBaseline "middle");
 * for Montserrat that is a baseline this far below. */
static int mid_base(int y, int font) { return y + (int)lround(lm_font_px(font) * 0.36); }

/* Montserrat Bold 16's advances, 1/16 px (fonts/lv_font_montserrat_bold_16.c),
 * for the characters the edge labels use. */
static int adv16(char c) {
    switch (c) {
    case '0': return 174;
    case '1': return 100;
    case '|': return 79;
    case ',': return 67;
    case 'L': return 155;
    case 'R': return 188;
    default: return 160;
    }
}

#define GLYPH_ARROW_W 16 /* → drawn as lines */
#define GLYPH_BLANK_W 13 /* ␣ drawn as lines */

/* An edge label centred on (cx, cy), 16 px. '>' in `spec` is drawn as an
 * arrow and '_' as the blank symbol: neither is in the repo's fonts. */
static void edge_label(lm_scene_t *s, const char *spec, int cx, int cy, uint32_t rgb) {
    int w16 = 0;
    for (const char *c = spec; *c; c++)
        w16 += *c == '>' ? GLYPH_ARROW_W * 16 : *c == '_' ? GLYPH_BLANK_W * 16 : adv16(*c);
    double x = cx - w16 / 32.0;
    int base = mid_base(cy, LM_FONT_16);
    char run[16];
    int n = 0;
    for (const char *c = spec;; c++) {
        if (*c && *c != '>' && *c != '_' && n < (int)sizeof(run) - 1) {
            run[n++] = *c;
            continue;
        }
        if (n) {
            run[n] = '\0';
            lm_scene_text(s, run, (int)lround(x), base, LM_FONT_16, LM_AL_LEFT, 0, rgb);
            for (int i = 0; i < n; i++)
                x += adv16(run[i]) / 16.0;
            n = 0;
        }
        if (!*c)
            break;
        int xi = (int)lround(x);
        if (*c == '>') {
            lm_scene_line(s, xi + 1, cy, xi + 13, cy, 2, rgb, false);
            lm_scene_line(s, xi + 8, cy - 4, xi + 13, cy, 2, rgb, false);
            lm_scene_line(s, xi + 8, cy + 4, xi + 13, cy, 2, rgb, false);
            x += GLYPH_ARROW_W;
        } else {
            lm_scene_line(s, xi + 1, cy + 1, xi + 1, cy + 5, 2, rgb, false);
            lm_scene_line(s, xi + 1, cy + 5, xi + 11, cy + 5, 2, rgb, false);
            lm_scene_line(s, xi + 11, cy + 5, xi + 11, cy + 1, 2, rgb, false);
            x += GLYPH_BLANK_W;
        }
    }
}

/* A small filled arrowhead with its tip at (x, y), pointing along `ang`. */
static void arrowhead(lm_scene_t *s, double x, double y, double ang, uint32_t rgb) {
    lm_scene_tri(s, (int)lround(x), (int)lround(y), (int)lround(x - 9 * cos(ang - 0.45)),
                 (int)lround(y - 9 * sin(ang - 0.45)), (int)lround(x - 9 * cos(ang + 0.45)),
                 (int)lround(y - 9 * sin(ang + 0.45)), rgb);
}

/* A quadratic curve as line segments. */
static void quad(lm_scene_t *s, double x0, double y0, double qx, double qy, double x1, double y1,
                 uint32_t rgb, bool glow) {
    enum { SEG = 10 };
    double px = x0, py = y0;
    for (int i = 1; i <= SEG; i++) {
        double t = (double)i / SEG, u = 1 - t;
        double nx = u * u * x0 + 2 * u * t * qx + t * t * x1;
        double ny = u * u * y0 + 2 * u * t * qy + t * t * y1;
        lm_scene_line(s, (int)lround(px), (int)lround(py), (int)lround(nx), (int)lround(ny), 2,
                      rgb, glow);
        px = nx;
        py = ny;
    }
}

static void diagram(const tape_t *t, const tape_layout_t *L, lm_scene_t *s) {
    const uint32_t idle = mixc(TAPE_BG_RGB, TAPE_OR_RGB, 0.6);
    const int qx[2] = {L->q0x, L->q1x}, qy = TAPE_QY, R = TAPE_R;
    const double mx = (qx[0] + qx[1]) / 2.0;

    /* Self-loops above each state, the arrowhead back onto the circle. */
    static const char *const loop_lab[2] = {"0|1,R", "1>0,L"};
    static const int loop_edge[2] = {TAPE_E_00, TAPE_E_11};
    for (int i = 0; i < 2; i++) {
        bool on = t->edge == loop_edge[i];
        uint32_t col = on ? TAPE_WHITE_RGB : idle;
        int lx = qx[i], ly = qy - R - 13;
        lm_scene_arc(s, lx, ly, 15, 135, 45, 2, col, on);
        double end = 2.25 * TAPE_PI;
        arrowhead(s, lx + 15 * cos(end), ly + 15 * sin(end), end + TAPE_PI / 2 + 0.35, col);
        edge_label(s, loop_lab[i], lx, qy - R - 42, on ? TAPE_WHITE_RGB : TAPE_EDGE_TX_RGB);
    }

    /* q0 -> q1 across the top, q1 -> q0 across the bottom. */
    {
        bool on = t->edge == TAPE_E_01;
        uint32_t col = on ? TAPE_WHITE_RGB : idle;
        double ax = qx[1] - R, ay = qy - 9, cy = qy - 33;
        quad(s, qx[0] + R, qy - 9, mx, cy, ax, ay, col, on);
        arrowhead(s, ax, ay, atan2(ay - cy, ax - mx), col);
        edge_label(s, "_,L", (int)lround(mx), qy - 36, on ? TAPE_WHITE_RGB : TAPE_EDGE_TX_RGB);
    }
    {
        bool on = t->edge == TAPE_E_10;
        uint32_t col = on ? TAPE_WHITE_RGB : idle;
        double bx = qx[0] + R, by = qy + 9, cy = qy + 33;
        quad(s, qx[1] - R, qy + 9, mx, cy, bx, by, col, on);
        arrowhead(s, bx, by, atan2(by - cy, bx - mx), col);
        edge_label(s, "0|_>1,R", (int)lround(mx), qy + 38,
                   on ? TAPE_WHITE_RGB : TAPE_EDGE_TX_RGB);
    }

    static const char *const name[2] = {"q0", "q1"}, *const sub[2] = {"RETURN", "CARRY"};
    for (int i = 0; i < 2; i++) {
        bool on = t->st == i;
        lm_scene_arc(s, qx[i], qy, R, 0, 360, 2, on ? TAPE_CY_RGB : idle, on);
        lm_scene_text(s, name[i], qx[i], mid_base(qy + 1, LM_FONT_20), LM_FONT_20, LM_AL_CENTRE,
                      0, on ? TAPE_WHITE_RGB : TAPE_STATE_TX_RGB);
        lm_scene_text(s, sub[i], qx[i], mid_base(qy + R + 36, LM_FONT_14), LM_FONT_14,
                      LM_AL_CENTRE, 0, TAPE_DIM_RGB);
    }
}

void tape_scene(const tape_t *t, const tape_layout_t *L, lm_scene_t *s) {
    lm_scene_clear(s);
    if (L->mode == TAPE_MODE_NONE)
        return;
    const int w = L->w, CS = TAPE_CS, CY = TAPE_CY;

    /* the-signal's frame: a 1 px border and two heavier corner brackets */
    lm_scene_rect(s, 6, 6, w - 7, TAPE_H - 7, 1, mixc(TAPE_BG_RGB, TAPE_OR_RGB, 0.6), false);
    lm_scene_line(s, 6, 25, 6, 6, 3, TAPE_OR_RGB, false);
    lm_scene_line(s, 6, 6, 25, 6, 3, TAPE_OR_RGB, false);
    lm_scene_line(s, w - 25, TAPE_H - 6, w - 6, TAPE_H - 6, 3, TAPE_OR_RGB, false);
    lm_scene_line(s, w - 6, TAPE_H - 6, w - 6, TAPE_H - 25, 3, TAPE_OR_RGB, false);

    lm_scene_text(s, "ONE-TAPE MACHINE", TAPE_PAD, TAPE_TITLE_BASE, LM_FONT_16, LM_AL_LEFT, 5,
                  TAPE_OR_RGB);
    char cnt[40], num[32];
    tape_fmt_count(t->count, num, sizeof(num));
    snprintf(cnt, sizeof(cnt), "count %s", num);
    if (L->mode == TAPE_MODE_FULL) {
        lm_scene_text(s, cnt, w - TAPE_PAD, TAPE_TITLE_BASE, LM_FONT_16, LM_AL_RIGHT, 0,
                      TAPE_DIM_RGB);
        lm_scene_text(s, "EMULATED", TAPE_PAD, TAPE_TITLE_BASE + 22, LM_FONT_14, LM_AL_LEFT, 0,
                      TAPE_DIM_RGB);
    } else {
        lm_scene_text(s, cnt, TAPE_PAD, TAPE_TITLE_BASE + 24, LM_FONT_16, LM_AL_LEFT, 0,
                      TAPE_DIM_RGB);
    }

    /* The tape slides under the fixed head; cells past the tape area are cut
     * off by its clip. */
    const uint32_t cell_idle = mixc(TAPE_BG_RGB, TAPE_OR_RGB, 0.55);
    int clip = lm_scene_clip(s, TAPE_PAD, 0, L->tw, TAPE_H);
    int half = L->tw / CS / 2 + 2;
    for (int p = t->pos - half; p <= t->pos + half; p++) {
        int px = L->cx + (p - t->pos) * CS;
        if (px + CS / 2 < TAPE_PAD || px - CS / 2 > TAPE_PAD + L->tw)
            continue;
        bool head = p == t->pos;
        int sym = tape_read(t, p);
        lm_prim_t *r = lm_scene_rect(s, px - CS / 2 + 3, CY - CS / 2 + 3, px + CS / 2 - 3,
                                     CY + CS / 2 - 3, 2, head ? TAPE_OR_RGB : cell_idle, head);
        lm_prim_t *x = lm_scene_text(s, sym == TAPE_BLANK ? "\xC2\xB7" : sym ? "1" : "0", px,
                                     mid_base(CY + 1, LM_FONT_24), LM_FONT_24, LM_AL_CENTRE, 0,
                                     sym == TAPE_BLANK ? TAPE_BLANK_RGB : TAPE_WHITE_RGB);
        if (r)
            r->clip = (uint8_t)clip;
        if (x)
            x->clip = (uint8_t)clip;
    }

    /* The head: a box round the centre cell, a triangle under it, HEAD. */
    const int cx = L->cx, ty0 = CY + CS / 2 + 8, ty1 = CY + CS / 2 + 30;
    lm_scene_rect(s, cx - CS / 2 - 3, CY - CS / 2 - 3, cx + CS / 2 + 3, CY + CS / 2 + 3, 2,
                  TAPE_CY_RGB, true);
    lm_scene_line(s, cx, ty0, cx - 13, ty1, 2, TAPE_CY_RGB, true);
    lm_scene_line(s, cx - 13, ty1, cx + 13, ty1, 2, TAPE_CY_RGB, true);
    lm_scene_line(s, cx + 13, ty1, cx, ty0, 2, TAPE_CY_RGB, true);
    lm_scene_text(s, "HEAD", cx, mid_base(CY + CS / 2 + 50, LM_FONT_14), LM_FONT_14,
                  LM_AL_CENTRE, 0, TAPE_DIM_RGB);

    if (L->mode == TAPE_MODE_FULL)
        diagram(t, L, s);
}
