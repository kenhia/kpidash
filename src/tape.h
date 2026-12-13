#ifndef KPIDASH_TAPE_H
#define KPIDASH_TAPE_H

/**
 * tape.h — the one-tape machine, the lamp panel's third machine (WI #5381,
 * sprint 053).
 *
 * the-signal's binary counter, transition for transition (its prototype's
 * `tmStep`): two states, alphabet {0, 1, blank}, the count in binary with the
 * least significant bit at cell 0 and higher bits to the left.
 *
 *   q1 CARRY   reads 1           writes 0, moves L, stays q1
 *   q1 CARRY   reads 0 or blank  writes 1, moves R, goes q0   (count += 1)
 *   q0 RETURN  reads 0 or 1      moves R, stays q0
 *   q0 RETURN  reads blank       moves L, goes q1
 *
 * It counts only while on screen (Ken, 2026-12-12) and keeps the count in
 * Redis, so it carries on after a restart; restoring writes binary(count)
 * onto a fresh tape with the head on cell 0 in q0.
 *
 * Also its layout and its picture, as a scene (lampmach.h). The approved
 * mock-up, sprints/planning/tape-mockups.html, is the specification; the
 * constants below are its numbers.
 *
 * Pure — no LVGL, no clock, no Redis — so all of it is reachable from the gate.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lampmach.h"

#define TAPE_BLANK 2
#define TAPE_LEFT 66   /* cells -66 .. -1: room for every bit of a uint64_t count */
#define TAPE_RIGHT 6   /* cells 0 .. 5 */
#define TAPE_CELLS (TAPE_LEFT + TAPE_RIGHT)

#define TAPE_STEP_MS 1000 /* one transition a second, on the panel's redraw */
#define TAPE_SLACK_MS 100 /* a tick this early still steps */

enum { TAPE_Q0, TAPE_Q1 };                                  /* RETURN, CARRY */
enum { TAPE_E_NONE, TAPE_E_00, TAPE_E_01, TAPE_E_10, TAPE_E_11 }; /* edge just taken */

typedef struct {
    uint8_t cell[TAPE_CELLS]; /* 0, 1 or TAPE_BLANK, cell p at [p + TAPE_LEFT] */
    int pos;                  /* the head's cell */
    int st;                   /* TAPE_Q0, TAPE_Q1 */
    int edge;                 /* TAPE_E_*: the transition just taken (from, to) */
    uint64_t count;
    uint32_t steps;           /* since the last restore */
    int32_t acc;              /* ms owed towards the next step */
} tape_t;

/* A fresh tape (count 0, q1 on an empty tape) or one restored from `count`. */
void tape_restore(tape_t *t, uint64_t count);

/* The symbol at cell `p`; TAPE_BLANK off either end. */
int tape_read(const tape_t *t, int p);

/* One transition. */
void tape_step(tape_t *t);

/* Run `ms`: one step per TAPE_STEP_MS, a tick up to TAPE_SLACK_MS early
 * counting, at most two steps per call. Returns the steps taken. */
int tape_advance(tape_t *t, uint32_t ms);

/* `n` with thousands separators, as the header shows it. */
void tape_fmt_count(uint64_t n, char *out, size_t size);

/* ---- Layout and picture ---- */

#define TAPE_H 240        /* the lamp panel's height */
#define TAPE_MIN_W 320    /* under this: not drawable (the title needs ~300) */
#define TAPE_FULL_W 730   /* from this: the state diagram as well */
#define TAPE_PAD 22
#define TAPE_CS 42        /* cell size and pitch */
#define TAPE_CY 118       /* the tape's centre line */
#define TAPE_R 28         /* state circles */
#define TAPE_QY 126       /* the states' centre line */
#define TAPE_TITLE_BASE 40
#define TAPE_DIAG_GAP 16
#define TAPE_DIAG_MAX 315

/* the-signal's colours, and the mock-up's opaque mixes of them */
#define TAPE_BG_RGB 0x06080Cu
#define TAPE_OR_RGB 0xFF9A2Eu
#define TAPE_CY_RGB 0x29E0E6u
#define TAPE_WHITE_RGB 0xFFFFFFu
#define TAPE_DIM_RGB 0x6C8696u
#define TAPE_BLANK_RGB 0x3A4A52u
#define TAPE_EDGE_TX_RGB 0x8A6A45u
#define TAPE_STATE_TX_RGB 0xB98A55u

enum { TAPE_MODE_NONE, TAPE_MODE_TAPE, TAPE_MODE_FULL };

typedef struct {
    int mode;     /* TAPE_MODE_* */
    int w;        /* the card's width */
    int tw;       /* the tape area's width, from x TAPE_PAD */
    int cx;       /* the head's x */
    int dw;       /* the diagram's width (full mode) */
    int q0x, q1x; /* the states' centres (full mode) */
} tape_layout_t;

void tape_layout(int free_w, tape_layout_t *out);

/* The picture of `t` at layout `L`, in the card's frame. */
void tape_scene(const tape_t *t, const tape_layout_t *L, lm_scene_t *out);

#endif /* KPIDASH_TAPE_H */
