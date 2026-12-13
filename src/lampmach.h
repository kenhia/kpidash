#ifndef LAMPMACH_H
#define LAMPMACH_H

/**
 * lampmach.h — the lamp panel's machines, and the rotation between them
 * (WI #4783, sprint 045).
 *
 * Sprint 044 built the footer's lamp panel for one machine, the Altair
 * (src/altair.h), and left it open for more. With the PDP-8/I
 * (src/pdp8.h) there are two, and the shape a machine needs is known:
 *
 *   - a layout: free width in; lamps out, each with a position, a size and
 *     a palette index, plus labels; or "nothing" when it does not fit;
 *   - a step-and-sample function: run some milliseconds, return each lamp's
 *     on-fraction since the last call;
 *   - a reset, because a machine starts again each time it comes on screen;
 *   - its lamp colours, each mixed into LM_LEVELS opaque fills once.
 *
 * Kept that small on purpose. The widget (src/widgets/lamp_panel.c) knows
 * nothing about either machine; everything machine-shaped is here or behind
 * these pointers.
 *
 * Sprint 053 (WI #5381) added the first machine that is not lamps, the
 * one-tape machine (src/tape.h), and with it the self-drawing machine: one
 * that has no lamps and instead describes its whole picture as a scene, a
 * display list of lines, rectangles, arcs, triangles and text (lm_scene_t).
 * The widget draws the scene in one callback-drawn object, and compares it
 * with the previous one so only what changed is repainted (lm_scene_diff).
 * Such a machine also chooses its own redraw period, and may say it is not
 * available right now, which the rotation treats like not fitting.
 *
 * Sprint 054 (WI #5405) added the second, the-signal's panel (src/sigpanel.h),
 * drawn from a Redis record. For it the scene gained polylines, filled dots
 * and one-character-per-cell text, larger caps, the 36 px font, and a text
 * measure a machine can lay words out with (lm_text_width).
 *
 * The rotation shows one machine at a time, each for a period Ken sets
 * through Redis (KPIDASH_KEY_CMD_LAMP_PERIOD, parsed in redis.c).
 *
 * Pure — no LVGL, no clock — so all of it is reachable from the gate.
 */

#include <stdbool.h>
#include <stdint.h>

#define LM_LEVELS 16        /* brightness levels, off included: both machines' */
#define LM_OFF_MIX 10       /* off lamp: the card mixed this percent toward the lamp */
#define LM_MAX_COLOURS 4
#define LM_MAX_LAMPS 89     /* the PDP-8 */
#define LM_MAX_LABELS 40    /* the Altair per lamp: 36 and its name */
#define LM_REDRAW_MS 500    /* the lamp machines redraw twice a second */
#define LM_CATCHUP_MS 600   /* a stalled loop owes the emulator at most this */

/* A stalled loop owes a machine at most 6/5 of its redraw period: the lamp
 * machines' LM_CATCHUP_MS at their LM_REDRAW_MS, and the same proportion for
 * a machine that chooses its own period. */
uint32_t lm_catchup_ms(uint32_t redraw_ms);

/* Label fonts; the widget maps them to the repo's generated fonts (Montserrat
 * Bold at the size in the name). 14 and 16 came with sprint 053, 36 with 054
 * (the-signal's headline value). */
enum { LM_FONT_20, LM_FONT_24, LM_FONT_14, LM_FONT_16, LM_FONT_36, LM_NFONTS };

/* Each font's pixel size. */
int lm_font_px(int font);

/* How wide `text` draws in `font`, px, with `letter_space` between
 * characters. A machine that lays text out against the width it has (the-
 * signal's header and log line, sprint 054) asks this. The widget installs
 * LVGL's own measure at create; until then, and in the gate, an estimate
 * from the font size is used, so layout stays pure and deterministic. */
typedef int (*lm_text_width_fn)(const char *text, int font, int letter_space);
void lm_set_text_width(lm_text_width_fn fn);
int lm_text_width(const char *text, int font, int letter_space);

typedef struct {
    int16_t x, y, w, h;  /* in the card's frame */
    uint8_t id;          /* index into the machine's fractions */
    uint8_t pal;         /* index into the machine's colours */
} lm_lamp_t;

typedef struct {
    const char *text;    /* static storage */
    int16_t x, base;     /* left edge (or centre) and baseline */
    uint8_t font;        /* LM_FONT_* */
    bool centre;         /* x is the centre, not the left edge */
    uint32_t rgb;
} lm_label_t;

typedef struct {
    bool drawable;       /* false: too narrow, nothing is drawn */
    int radius;          /* every lamp's corner radius */
    int nlamps;
    lm_lamp_t lamps[LM_MAX_LAMPS];
    int nlabels;
    lm_label_t labels[LM_MAX_LABELS];
} lm_layout_t;

/* ---- Scenes: what a self-drawing machine draws (sprint 053) ---- */

enum { LM_P_LINE, LM_P_RECT, LM_P_ARC, LM_P_TRI, LM_P_TEXT, LM_P_POLY, LM_P_DOT, LM_P_CELLS };
enum { LM_AL_LEFT, LM_AL_CENTRE, LM_AL_RIGHT };

/* Sprint 054 raised the caps for the-signal's panel, whose scene at the
 * String's density is ~1,300 glyphs in ~20 cell runs and whose sketches of
 * later acts reach ~300 dots. A scene is ~120 KB, so the widget's two and
 * any test's are static, never on the stack. Past a cap the primitive is
 * dropped whole and `overflow` set: the-signal's degradation rule
 * (src/signal.h) decides what is dropped first. */
#define LM_MAX_PRIMS 2048
#define LM_TEXT_POOL 16384
#define LM_POINT_POOL 8192 /* polyline points, x and y each */
#define LM_MAX_CLIPS 4
#define LM_MAX_DIRTY 8
#define LM_GLOW_EXTRA 6 /* the glow pass is this much wider than the stroke */
#define LM_GLOW_MIX 28  /* and this percent of the stroke's colour over the card */

typedef struct {
    int16_t x, y, w, h;
} lm_rect_t;

/* One primitive, in the card's frame. Every colour is opaque: translucency is
 * pre-mixed against the card (see the CLAUDE.md note on fills). Built only
 * through the lm_scene_* helpers, which zero it first, so two equal
 * primitives compare equal byte for byte. */
typedef struct {
    uint8_t kind;        /* LM_P_* */
    uint8_t width;       /* stroke, px (lines, rectangle outlines, arcs) */
    uint8_t font;        /* LM_FONT_* (text) */
    uint8_t align;       /* LM_AL_* (text): x0 is the left edge, centre or right edge */
    uint8_t glow;        /* draw the glow pass under it first (strokes only) */
    uint8_t clip;        /* 0: none; n: clipped to the scene's clips[n - 1] */
    int8_t letter_space; /* text */
    uint8_t close;       /* POLY: join the last point to the first */
    uint32_t rgb;
    /* LINE: x0,y0 to x1,y1. RECT: the outline's centre line, corners x0,y0 and
     * x1,y1. ARC: centre x0,y0, centre-line radius r, clockwise from a0 to a1
     * degrees (0 is three o'clock). TRI (filled): x0,y0 x1,y1 x2,y2. TEXT:
     * anchor x0, baseline y0.
     * Sprint 054: POLY: `npts` points from the point pool at `pts`, joined
     * round at every interior corner (and every corner when `close`), ends
     * butt, as a canvas path with lineJoin round. DOT (filled circle):
     * centre x0,y0, diameter r. CELLS: one character per cell, each centred
     * in it; x0 is cell 0's centre, y0 the characters' middle, r the pitch in
     * 1/16 px, `text` the characters. */
    int16_t x0, y0, x1, y1, x2, y2;
    int16_t r, a0, a1;
    uint16_t text;       /* TEXT, CELLS: offset into the scene's pool */
    uint16_t pts, npts;  /* POLY: offset into the point pool, and count */
} lm_prim_t;

typedef struct {
    int nprims;
    lm_prim_t prims[LM_MAX_PRIMS];
    int nclips;
    lm_rect_t clips[LM_MAX_CLIPS];
    int pool_used;
    char pool[LM_TEXT_POOL];
    int pts_used;
    int16_t pts[LM_POINT_POOL][2];
    bool overflow;       /* something did not fit and was dropped */
    /* Sprint 054: 0, or a clip id whose rectangle the widget draws off-screen,
     * in ordinary RAM, and copies out opaque. For a region that repaints a lot
     * of anti-aliased text: on rpi53 that blending is otherwise done against
     * the DRM framebuffer. Only primitives clipped to it are drawn there. */
    uint8_t offscreen;
} lm_scene_t;

void lm_scene_clear(lm_scene_t *s);
/* A clip rectangle for the primitives that follow; returns its `clip` value
 * (0 when there is no room, which means unclipped). */
int lm_scene_clip(lm_scene_t *s, int x, int y, int w, int h);
/* Each returns the primitive, or NULL when the scene is full. */
lm_prim_t *lm_scene_line(lm_scene_t *s, int x0, int y0, int x1, int y1, int width, uint32_t rgb,
                         bool glow);
lm_prim_t *lm_scene_rect(lm_scene_t *s, int x0, int y0, int x1, int y1, int width, uint32_t rgb,
                         bool glow);
lm_prim_t *lm_scene_arc(lm_scene_t *s, int cx, int cy, int r, int a0, int a1, int width,
                        uint32_t rgb, bool glow);
lm_prim_t *lm_scene_tri(lm_scene_t *s, int x0, int y0, int x1, int y1, int x2, int y2,
                        uint32_t rgb);
lm_prim_t *lm_scene_text(lm_scene_t *s, const char *text, int x, int base, int font, int align,
                         int letter_space, uint32_t rgb);
/* Sprint 054. `xy` is npts x, y pairs; 2 to LM_POINT_POOL points. */
lm_prim_t *lm_scene_poly(lm_scene_t *s, const int16_t (*xy)[2], int npts, bool close, int width,
                         uint32_t rgb, bool glow);
lm_prim_t *lm_scene_dot(lm_scene_t *s, int cx, int cy, int diameter, uint32_t rgb);
/* `pitch16` is the cell pitch in 1/16 px; `cx0` cell 0's centre; `mid` the
 * characters' middle. Spaces are empty cells. */
lm_prim_t *lm_scene_cells(lm_scene_t *s, const char *text, int cx0, int mid, int pitch16,
                          int font, uint32_t rgb);
static inline const char *lm_prim_text(const lm_scene_t *s, const lm_prim_t *p) {
    return s->pool + p->text;
}
static inline const int16_t (*lm_prim_pts(const lm_scene_t *s, const lm_prim_t *p))[2] {
    return (const int16_t (*)[2])s->pts[p->pts];
}
/* A CELLS primitive's cell k centre, px. */
static inline int lm_cell_x(const lm_prim_t *p, int k) {
    return p->x0 + (k * p->r + 8) / 16;
}

/* `b` mixed `percent` of the way from `a`, per channel, rounded half up: the
 * mock-ups' mix(). Sprint 054 made it public for the-signal's dim and frame. */
uint32_t lm_mix(uint32_t a, uint32_t b, int percent);

/* The glow pass's colour: the stroke LM_GLOW_MIX percent over the card. */
uint32_t lm_glow_rgb(uint32_t card, uint32_t rgb);

/* Everything a primitive can touch, glow included, clipped to its clip
 * rectangle. Text is estimated generously from the font size, which only
 * ever repaints a little more than needed. Empty (w or h 0) when clipped
 * away. */
lm_rect_t lm_prim_bbox(const lm_scene_t *s, const lm_prim_t *p);

/* What to repaint between two scenes: the boxes of every primitive that
 * differs (by position in the list), merged into at most `max` rectangles.
 * `old` NULL means everything in `cur`. Returns the count. */
int lm_scene_diff(const lm_scene_t *old, const lm_scene_t *cur, lm_rect_t *out, int max);

typedef struct {
    const char *name;
    int nlamps;                          /* the fractions' length; 0 for a self-drawing machine */
    int ncolours;
    uint32_t colours[LM_MAX_COLOURS];    /* full-brightness lamp colours */
    int max_brightness;                  /* percent */
    uint32_t card_rgb;
    void (*reset)(void);
    void (*advance)(uint32_t ms, float *frac); /* run, then sample and reset */
    void (*layout)(int free_w, lm_layout_t *out);
    /* Self-drawing machines only (all NULL for the lamp machines). `scene`
     * describes the picture now, at the width the last `layout` was given;
     * that layout's lamps and labels are empty and only `drawable` counts. */
    void (*scene)(lm_scene_t *out);
    /* Optional: the redraw period it wants now, ms. NULL: LM_REDRAW_MS. Read
     * at every tick, so it may change while the machine is on screen. */
    uint32_t (*redraw_ms)(void);
    /* Optional: false while it has nothing to show (its data is not loaded
     * yet), and the rotation skips it as if it did not fit. NULL: always. */
    bool (*available)(void);
} lm_machine_t;

enum { LM_ALTAIR, LM_PDP8, LM_TAPE, LM_SIGNAL, LM_NMACHINES };
extern const lm_machine_t *const LM_MACHINES[LM_NMACHINES];

/* ---- The one-tape machine's count (sprint 053) ----
 *
 * The count lives in Redis (KPIDASH_KEY_LAMPS_TAPE_COUNT). The poll, not the
 * machine, does the I/O, once a second: while a count is pending it writes
 * it, otherwise it reads the key back. Until the first read the machine is
 * not available, so a dashboard that has not heard from Redis never starts
 * counting from zero over a count it could not see. */

/* The poll read the key: `count` (0 when the key is absent). Ignored while a
 * count is pending, so a stale read cannot roll the machine back. */
void lm_tape_loaded(uint64_t count);
/* True, with the count to write, when the machine has counted past what the
 * poll last wrote or read. */
bool lm_tape_pending(uint64_t *count);
/* The poll wrote `count`. */
void lm_tape_written(uint64_t count);

/* `colour`'s LM_LEVELS fills as 0xRRGGBB, dark to bright, mixed as both
 * mock-ups do: off is the card LM_OFF_MIX percent toward the lamp, and the
 * levels run from off to off mixed `max_brightness` percent to the lamp. */
void lm_palette(uint32_t card, uint32_t colour, int max_brightness, uint32_t out[LM_LEVELS]);

/* A fraction as a level, 0 .. LM_LEVELS - 1. */
int lm_level(float frac);

/* ---- Rotation ---- */

#define LM_PERIOD_DEFAULT_S 900 /* each machine 15 minutes */
#define LM_PERIOD_MIN_S 10      /* a typo cannot make it strobe */
#define LM_PERIOD_MAX_S 86400   /* a day; also keeps period × 1000 inside 32 bits */

typedef struct {
    int cur;        /* the machine on screen, -1 for none */
    uint32_t since; /* ms timestamp it came on */
} lm_rotation_t;

void lm_rotation_init(lm_rotation_t *r);

/* Decide which machine is on screen at `now` (ms, any epoch; wraps safely).
 * `drawable[i]` says whether machine i fits the current width. The machine
 * on screen stays until it has had `period_s`, then the next one that fits
 * takes over; one that stops fitting is replaced at once. The period is read
 * on every call, so a change applies at the next call. Returns true when the
 * machine on screen changed (to another, to none, or from none): the caller
 * resets the new machine and redraws. */
bool lm_rotation_tick(lm_rotation_t *r, uint32_t now, int period_s,
                      const bool drawable[LM_NMACHINES]);

#endif /* LAMPMACH_H */
