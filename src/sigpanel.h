#ifndef KPIDASH_SIGPANEL_H
#define KPIDASH_SIGPANEL_H

/**
 * sigpanel.h — the-signal's panel, the lamp panel's fourth machine (WI #5405,
 * sprint 054).
 *
 * Drawn from one Redis record, kdash:signal:panel (kdashdata CD-35, parsed by
 * libkdash's kdash_parse_signal_panel): finished words (title, act, decisions
 * waiting, headline, ruler, log line) and a `scene` of lines, rings, dots and
 * texts in layers that drift, repeat, turn and blink. This is a renderer and
 * knows nothing about the story; later acts change the picture with no
 * release here.
 *
 * The specification is the approved mock-up's reference renderer,
 * sprints/planning/signal-panel-mockup.html (everything above "the page"),
 * and the-signal's docs/panel.md. The constants below are its numbers.
 *
 * Three clocks, kept apart on purpose:
 *   - the WALL clock, from the poll (sig_set_now), judges staleness only;
 *   - the MOTION clock runs while the panel is on screen and the record is
 *     fresh (sig_advance), restarts when scene.id changes, and is read in
 *     steps of the scene's redraw period, so each redraw of the String moves
 *     exactly one cell, as the mock-up does;
 *   - the header's diamond blinks on the motion clock read in whole panel
 *     ticks, so it keeps a one-second rhythm whatever the scene asks.
 * Off screen the motion clock pauses. Motion is "a function of the time since
 * scene.id changed" in on-screen time, which nobody watching can tell from
 * wall time, and keeps all of this pure.
 *
 * Pure — no LVGL, no Redis, no ambient clock — so all of it is reachable
 * from the gate.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <kdash/kdash_payload.h>

#include "lampmach.h"

#define SIG_H 240
#define SIG_MIN_W 360   /* under this: not drawable */
#define SIG_PAD 20
#define SIG_SCENE_X 4   /* the scene's box: x 4 .. w - 4, y 38 .. 158, clipped */
#define SIG_SCENE_Y 38
#define SIG_SCENE_H 120
#define SIG_GAUGE_Y 170
#define SIG_HEAD_BASE 30
#define SIG_STRIP_BASE 219
#define SIG_TITLE_SPACE 4 /* the title's letter spacing */

#define SIG_STALE_MIX 35  /* stale: everything this percent over the background */
#define SIG_FRAME_MIX 45  /* the frame line: the accent this percent ... */
#define SIG_FRAME_MIX_STALE 20 /* ... and this when stale */

/* The scene's redraw_ms is the fastest worth drawing (50 .. 60000 on the
 * wire). Under SIG_REDRAW_MIN_MS the panel draws at that instead and motion
 * moves in coarser steps (sprint 054; see the sprint record for the CPU
 * measurement that picked 250).
 * The panel itself ticks at least every SIG_TICK_MAX_MS so the diamond keeps
 * its rhythm and a stale age stays current; an unchanged scene repaints
 * nothing between its own steps. */
#define SIG_REDRAW_MIN_MS 250
#define SIG_TICK_MAX_MS 1000

/* the-signal's colours: the mock-up's BG, MUTED, FAINT, ORANGE, GREEN */
#define SIG_BG_RGB 0x06080Cu
#define SIG_MUTED_RGB 0x8AA3B2u
#define SIG_FAINT_RGB 0x2A3D47u
#define SIG_ORANGE_RGB 0xFF9A2Eu
#define SIG_GREEN_RGB 0x7DFF6Au
#define SIG_WHITE_RGB 0xFFFFFFu
/* the log line, by kind; an unknown kind is MUTED */
#define SIG_LOG_AI_RGB 0x8FE9EEu
#define SIG_LOG_SIG_RGB 0xFF4FD8u
#define SIG_LOG_YOU_RGB 0xC8D6DEu
#define SIG_LOG_SYS_RGB 0x8AA3B2u

/* ---- The record ---- */

/* The poll read the key's value. Parsed into a scratch, so a rejected record
 * leaves the last good one up. 1: adopted (changed); 0: unchanged or NULL;
 * -1: rejected by libkdash. An unchanged value costs one strcmp. A new
 * scene.id restarts the motion clock; a changed vx or spin under the same id
 * carries on from where the layer is (per-layer bases, matched by index). */
int sig_observe(const char *json);
/* The record, or NULL when none has been adopted in this run (the rotation
 * skips the panel: "never seen in this run" is not drawable). */
const kdash_signal_panel_t *sig_record(void);
/* Forget everything (tests). */
void sig_reset(void);

/* The wall clock, unix seconds, from the poll. */
void sig_set_now(long long now);
/* ts older than expected_refresh_s plus KDASH_CADENCE_GRACE_S. */
bool sig_stale(void);
/* Seconds since the record's ts (0 when there is none). */
long long sig_age_s(void);

/* ---- Motion ---- */

/* Run the motion clock `ms` (no-op while stale or with no record). */
void sig_advance(uint32_t ms);
/* The motion step: the scene's redraw_ms, at least SIG_REDRAW_MIN_MS. */
uint32_t sig_step_ms(void);
/* How often the panel ticks: the step, at most SIG_TICK_MAX_MS. */
uint32_t sig_redraw_ms(void);
/* Motion time, seconds, read in whole steps. */
double sig_time_s(void);

/* ---- Layout and picture ---- */

bool sig_drawable(int w);

typedef struct {
    int layers_drawn; /* layers not blinked off */
    int copies;       /* layer copies inside the box, wraps included */
    int dropped;      /* primitives that did not fit the scene (overflow) */
} sig_stats_t;

/* The whole panel at width `w`, in the card's frame, for the record now.
 * The words, frame and ruler go in first and the scene after, back to
 * front, so a scene too big for lm_scene_t loses its FRONT layers' last
 * primitives and never the words (they do not overlap the scene's box, so
 * the order changes no pixel). `stats` may be NULL. */
void sig_scene(int w, lm_scene_t *out, sig_stats_t *stats);

/* ---- Pieces, exposed for the gate ---- */

/* "14 min", "3 h", "2 days": the mock-up's ago(). */
void sig_ago(long long s, char *out, size_t n);
/* ASCII and Latin-1 upper case, the title's. */
void sig_upper(const char *in, char *out, size_t n);

#define SIG_LINE_MAX (KDASH_SIGNAL_LOG_MAX + 8)
/* The mock-up's wrapText: `s` into at most `n` (<= 2) lines `w` px wide in
 * `font`; what is left over becomes an ellipsis. Returns the line count. */
int sig_wrap(const char *s, int w, int font, char out[][SIG_LINE_MAX], int n);

#endif /* KPIDASH_SIGPANEL_H */
