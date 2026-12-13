/* test_tape.c — the one-tape machine (WI #5381, sprint 053), and the scene
 * interface a self-drawing lamp-panel machine is drawn through.
 *
 * The machine against the-signal's transition table and against binary
 * counting; restoring from a count; the step timing; the layout and scene at
 * every panel width; the scene diff; the count's persistence rules; and the
 * rotation with three machines. */
#include "tape.h"

#include <stdio.h>
#include <string.h>

#include "lampmach.h"

static int passed = 0;
static int failed = 0;

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #expr);                      \
            failed++;                                                                              \
        } else {                                                                                   \
            passed++;                                                                              \
        }                                                                                          \
    } while (0)

static tape_t T;
static lm_scene_t S, S2;

/* The tape as a binary number: the contiguous 0/1 cells ending at cell 0. */
static uint64_t tape_value(const tape_t *t) {
    if (tape_read(t, 0) == TAPE_BLANK)
        return 0; /* the fresh tape */
    uint64_t v = 0;
    int p = 0;
    while (tape_read(t, p - 1) != TAPE_BLANK)
        p--;
    for (; p <= 0; p++) {
        int s = tape_read(t, p);
        if (s == TAPE_BLANK)
            return UINT64_MAX; /* a hole: not a number */
        v = v * 2 + (uint64_t)s;
    }
    return v;
}

/* ---- The transition table, row by row ---- */

static void test_table(void) {
    /* q1 reads 1: write 0, left, stay q1 */
    tape_restore(&T, 0);
    T.cell[TAPE_LEFT] = 1;
    T.st = TAPE_Q1;
    tape_step(&T);
    CHECK(tape_read(&T, 0) == 0 && T.pos == -1 && T.st == TAPE_Q1 && T.edge == TAPE_E_11 &&
          T.count == 0);

    /* q1 reads 0: write 1, right, q0, count */
    tape_restore(&T, 0);
    T.cell[TAPE_LEFT] = 0;
    tape_step(&T);
    CHECK(tape_read(&T, 0) == 1 && T.pos == 1 && T.st == TAPE_Q0 && T.edge == TAPE_E_10 &&
          T.count == 1);

    /* q1 reads blank: the same */
    tape_restore(&T, 0);
    tape_step(&T);
    CHECK(tape_read(&T, 0) == 1 && T.pos == 1 && T.st == TAPE_Q0 && T.count == 1);

    /* q0 reads 0 or 1: unchanged, right, stay q0 */
    for (int sym = 0; sym <= 1; sym++) {
        tape_restore(&T, 0);
        T.cell[TAPE_LEFT] = (uint8_t)sym;
        T.st = TAPE_Q0;
        tape_step(&T);
        CHECK(tape_read(&T, 0) == sym && T.pos == 1 && T.st == TAPE_Q0 && T.edge == TAPE_E_00);
    }

    /* q0 reads blank: left, q1 */
    tape_restore(&T, 0);
    T.st = TAPE_Q0;
    tape_step(&T);
    CHECK(tape_read(&T, 0) == TAPE_BLANK && T.pos == -1 && T.st == TAPE_Q1 &&
          T.edge == TAPE_E_01);
}

/* ---- Counting ---- */

static void test_count(void) {
    /* By hand (the work item): the first three increments read 1, 10, 11. */
    tape_restore(&T, 0);
    CHECK(T.st == TAPE_Q1 && T.pos == 0 && T.count == 0 && tape_value(&T) == 0);
    uint64_t want[3] = {1, 2, 3};
    for (int i = 0; i < 3; i++) {
        uint64_t c = T.count;
        while (T.count == c)
            tape_step(&T);
        CHECK(T.count == want[i] && tape_value(&T) == want[i]);
    }

    /* To 5000: every increment leaves binary(count) on the tape. From the
     * increment that wrote c to the one that writes c + 1 is t(c - 1) + t(c)
     * + 2 transitions, t being the trailing ones: q0 walks back over the t(c
     * - 1) cells the last carry cleared and turns at the blank, then q1
     * carries over c's t(c) ones and writes. About four an increment (the
     * work item estimated five). */
    tape_restore(&T, 0);
    tape_step(&T);
    int bad = 0;
    uint64_t total = 0;
    while (T.count < 5000) {
        uint64_t c = T.count;
        int k = 0, k1 = 0;
        while ((c >> k) & 1)
            k++;
        while (((c - 1) >> k1) & 1)
            k1++;
        uint32_t s0 = T.steps;
        while (T.count == c)
            tape_step(&T);
        bad += T.steps - s0 != (uint32_t)(k + k1 + 2);
        bad += tape_value(&T) != T.count;
        total += T.steps - s0;
    }
    CHECK(bad == 0);
    CHECK(total > 39 * 4999 / 10 && total < 41 * 4999 / 10);
}

static void test_restore(void) {
    /* Restored: the tape reads the count, head on cell 0, in q0. */
    static const uint64_t N[] = {1, 2, 3, 11, 1000003, 6300000, 0xFFFFFFFFull, 1ull << 62};
    for (size_t i = 0; i < sizeof(N) / sizeof(N[0]); i++) {
        tape_restore(&T, N[i]);
        CHECK(tape_value(&T) == N[i] && T.pos == 0 && T.st == TAPE_Q0 && T.count == N[i] &&
              T.steps == 0 && T.edge == TAPE_E_NONE);
        /* and carries on: the next increment gives N + 1 */
        while (T.count == N[i])
            tape_step(&T);
        CHECK(T.count == N[i] + 1 && tape_value(&T) == N[i] + 1);
    }

    /* Restoring is the same machine as never stopping. Counting up to 37
     * from a fresh tape writes the carry into cell 0 and leaves the head on
     * cell 1 in q0; a machine restored at 37 is there after one step. From
     * then on the two agree at every step. */
    tape_t a, b;
    tape_restore(&a, 0);
    while (a.count < 37)
        tape_step(&a);
    tape_restore(&b, 37);
    tape_step(&b);
    CHECK(memcmp(a.cell, b.cell, sizeof(a.cell)) == 0 && a.pos == b.pos && a.st == b.st &&
          a.pos == 1 && a.st == TAPE_Q0);
    int diff = 0;
    for (int i = 0; i < 2000; i++) {
        tape_step(&a);
        tape_step(&b);
        diff += memcmp(a.cell, b.cell, sizeof(a.cell)) != 0 || a.pos != b.pos || a.st != b.st ||
                a.count != b.count;
    }
    CHECK(diff == 0);

    /* 0 is the fresh tape */
    tape_restore(&T, 0);
    int blanks = 0;
    for (int p = -TAPE_LEFT; p < TAPE_RIGHT; p++)
        blanks += tape_read(&T, p) == TAPE_BLANK;
    CHECK(blanks == TAPE_CELLS && T.st == TAPE_Q1);

    /* Off either end reads blank; writing there is dropped, not a crash. */
    CHECK(tape_read(&T, -TAPE_LEFT - 1) == TAPE_BLANK && tape_read(&T, TAPE_RIGHT) == TAPE_BLANK);
    tape_restore(&T, UINT64_MAX);
    CHECK(tape_value(&T) == UINT64_MAX);
}

static void test_advance(void) {
    tape_restore(&T, 5);
    CHECK(tape_advance(&T, 0) == 0);
    CHECK(tape_advance(&T, 1000) == 1 && T.steps == 1);
    CHECK(tape_advance(&T, 950) == 1); /* within the slack: steps */
    CHECK(tape_advance(&T, 500) == 0);
    CHECK(tape_advance(&T, 500) == 1);
    /* A long stall owes at most two, and the rest is forgiven. */
    uint32_t s = T.steps;
    CHECK(tape_advance(&T, 60000) == 2 && T.steps == s + 2);
    CHECK(tape_advance(&T, 1000) == 1);
    /* A steady 1 s tick steps once a tick, over an hour. */
    tape_restore(&T, 5);
    int odd = 0;
    for (int i = 0; i < 3600; i++)
        odd += tape_advance(&T, 1000) != 1;
    CHECK(odd == 0 && T.steps == 3600);
    /* A jittery one (lv_timer: 995 .. 1010) keeps the average. */
    tape_restore(&T, 5);
    uint32_t elapsed = 0;
    for (int i = 0; i < 3600; i++) {
        uint32_t ms = 995 + (uint32_t)(i * 7 % 16);
        elapsed += ms;
        tape_advance(&T, ms);
    }
    CHECK(T.steps + 1 >= elapsed / 1000 && T.steps <= elapsed / 1000 + 1);
}

static void test_fmt(void) {
    char b[32];
    tape_fmt_count(0, b, sizeof(b));
    CHECK(strcmp(b, "0") == 0);
    tape_fmt_count(999, b, sizeof(b));
    CHECK(strcmp(b, "999") == 0);
    tape_fmt_count(1000, b, sizeof(b));
    CHECK(strcmp(b, "1,000") == 0);
    tape_fmt_count(1000003, b, sizeof(b));
    CHECK(strcmp(b, "1,000,003") == 0);
    tape_fmt_count(UINT64_MAX, b, sizeof(b));
    CHECK(strcmp(b, "18,446,744,073,709,551,615") == 0);
}

/* ---- Layout and scene ---- */

static int find_text(const lm_scene_t *s, const char *t) {
    for (int i = 0; i < s->nprims; i++)
        if (s->prims[i].kind == LM_P_TEXT && strcmp(lm_prim_text(s, &s->prims[i]), t) == 0)
            return i;
    return -1;
}

static void test_layout_every_width(void) {
    tape_layout_t L;
    int bad_mode = 0, bad_scene = 0, bad_box = 0, last_mode = -1;
    tape_restore(&T, 6300000);
    for (int i = 0; i < 7; i++)
        tape_step(&T);
    for (int w = 0; w <= 3792; w++) {
        tape_layout(w, &L);
        int want = w < TAPE_MIN_W ? TAPE_MODE_NONE
                   : w < TAPE_FULL_W ? TAPE_MODE_TAPE
                                     : TAPE_MODE_FULL;
        bad_mode += L.mode != want || L.mode < last_mode;
        last_mode = L.mode;
        tape_scene(&T, &L, &S);
        if (L.mode == TAPE_MODE_NONE) {
            bad_scene += S.nprims != 0;
            continue;
        }
        bad_scene += S.overflow;
        /* Everything inside the card. */
        for (int i = 0; i < S.nprims; i++) {
            lm_rect_t b = lm_prim_bbox(&S, &S.prims[i]);
            if (b.w <= 0)
                continue;
            bad_box += b.x < 0 || b.y < 0 || b.x + b.w > w || b.y + b.h > TAPE_H;
        }
        /* The head is centred on the tape area, and the diagram (when shown)
         * sits right of it, inside the card's padding. */
        bad_mode += L.cx != TAPE_PAD + (L.tw + 1) / 2 && L.cx != TAPE_PAD + L.tw / 2;
        if (L.mode == TAPE_MODE_FULL)
            bad_mode += L.dw > TAPE_DIAG_MAX || L.q0x <= TAPE_PAD + L.tw ||
                        L.q1x + TAPE_R + 20 > w - TAPE_PAD + 20 || L.q1x - L.q0x < 2 * TAPE_R + 40;
    }
    CHECK(bad_mode == 0);
    CHECK(bad_scene == 0);
    CHECK(bad_box == 0);

    /* The mock-up's widths (cards 6, 12, 14, 15). */
    tape_layout(2424, &L);
    CHECK(L.mode == TAPE_MODE_FULL && L.dw == 315);
    tape_layout(1056, &L);
    CHECK(L.mode == TAPE_MODE_FULL && L.dw == 315 && L.tw == 1056 - 44 - 315 - 16);
    tape_layout(828, &L);
    CHECK(L.mode == TAPE_MODE_FULL && L.dw == 298);
    tape_layout(600, &L);
    CHECK(L.mode == TAPE_MODE_TAPE && L.tw == 556);
    tape_layout(372, &L);
    CHECK(L.mode == TAPE_MODE_TAPE);
    tape_layout(319, &L);
    CHECK(L.mode == TAPE_MODE_NONE);
    tape_layout(144, &L); /* 16 cards */
    CHECK(L.mode == TAPE_MODE_NONE);
}

static void test_scene(void) {
    tape_layout_t L;
    tape_layout(1056, &L);
    tape_restore(&T, 1000003);
    tape_scene(&T, &L, &S);
    CHECK(find_text(&S, "ONE-TAPE MACHINE") >= 0 && find_text(&S, "count 1,000,003") >= 0 &&
          find_text(&S, "EMULATED") >= 0 && find_text(&S, "HEAD") >= 0 &&
          find_text(&S, "RETURN") >= 0 && find_text(&S, "CARRY") >= 0);
    /* The count on the right, title on the left, same baseline. */
    int c = find_text(&S, "count 1,000,003"), t = find_text(&S, "ONE-TAPE MACHINE");
    CHECK(S.prims[c].align == LM_AL_RIGHT && S.prims[c].x0 == 1056 - TAPE_PAD &&
          S.prims[c].y0 == S.prims[t].y0 && S.prims[t].letter_space == 5);

    /* In q0: q0's circle cyan and glowing, q1's idle orange and flat. */
    int q0 = -1, q1 = -1;
    for (int i = 0; i < S.nprims; i++)
        if (S.prims[i].kind == LM_P_ARC && S.prims[i].r == TAPE_R)
            *(S.prims[i].x0 == L.q0x ? &q0 : &q1) = i;
    CHECK(q0 >= 0 && q1 >= 0);
    CHECK(S.prims[q0].rgb == TAPE_CY_RGB && S.prims[q0].glow);
    CHECK(S.prims[q1].rgb != TAPE_CY_RGB && !S.prims[q1].glow);

    /* The cell under the head is full orange and glows; the others do not. */
    int head_cells = 0, glow_cells = 0, cells = 0;
    for (int i = 0; i < S.nprims; i++) {
        const lm_prim_t *p = &S.prims[i];
        if (p->kind != LM_P_RECT || p->clip == 0)
            continue;
        cells++;
        glow_cells += p->glow;
        head_cells += p->rgb == TAPE_OR_RGB && (p->x0 + p->x1) / 2 == L.cx;
    }
    CHECK(head_cells == 1 && glow_cells == 1 && cells >= L.tw / TAPE_CS);

    /* Narrow: the count under the title, no diagram, no EMULATED. */
    tape_layout(372, &L);
    tape_scene(&T, &L, &S);
    c = find_text(&S, "count 1,000,003");
    CHECK(c >= 0 && S.prims[c].align == LM_AL_LEFT && S.prims[c].y0 > TAPE_TITLE_BASE);
    CHECK(find_text(&S, "RETURN") < 0 && find_text(&S, "EMULATED") < 0);

    /* Fresh tape: blanks as the middle dot. */
    tape_restore(&T, 0);
    tape_layout(1056, &L);
    tape_scene(&T, &L, &S);
    CHECK(find_text(&S, "\xC2\xB7") >= 0 && find_text(&S, "count 0") >= 0);
}

/* The edge just taken is white, and stays white until the next step. */
static void test_edge_flash(void) {
    tape_layout_t L;
    tape_layout(1056, &L);
    tape_restore(&T, 0);
    int seen[5] = {0};
    for (int i = 0; i < 40; i++) {
        tape_step(&T);
        tape_scene(&T, &L, &S);
        int white_lines = 0, white_arcs = 0;
        for (int k = 0; k < S.nprims; k++) {
            const lm_prim_t *p = &S.prims[k];
            if (p->rgb == TAPE_WHITE_RGB && p->glow)
                (*(p->kind == LM_P_ARC ? &white_arcs : &white_lines))++;
        }
        bool loop = T.edge == TAPE_E_00 || T.edge == TAPE_E_11;
        seen[T.edge]++;
        CHECK(loop ? white_arcs == 1 && white_lines == 0 : white_arcs == 0 && white_lines == 10);
    }
    CHECK(seen[TAPE_E_00] && seen[TAPE_E_01] && seen[TAPE_E_10] && seen[TAPE_E_11]);
}

/* ---- The scene helpers and the diff ---- */

static void test_scene_helpers(void) {
    lm_scene_clear(&S);
    for (int i = 0; i < LM_MAX_PRIMS; i++)
        if (!lm_scene_line(&S, 0, 0, 1, 1, 1, 0, false))
            break;
    CHECK(S.nprims == LM_MAX_PRIMS && !S.overflow);
    CHECK(lm_scene_line(&S, 0, 0, 1, 1, 1, 0, false) == NULL && S.overflow);

    lm_scene_clear(&S);
    char big[LM_TEXT_POOL];
    memset(big, 'x', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    CHECK(lm_scene_text(&S, big, 0, 0, LM_FONT_16, LM_AL_LEFT, 0, 0) != NULL);
    CHECK(lm_scene_text(&S, "y", 0, 0, LM_FONT_16, LM_AL_LEFT, 0, 0) == NULL && S.overflow);

    lm_scene_clear(&S);
    for (int i = 0; i < LM_MAX_CLIPS; i++)
        CHECK(lm_scene_clip(&S, 0, 0, 10, 10) == i + 1);
    CHECK(lm_scene_clip(&S, 0, 0, 10, 10) == 0 && S.overflow);

    /* A clipped primitive's box is cut to its clip. */
    lm_scene_clear(&S);
    int c = lm_scene_clip(&S, 100, 0, 50, 240);
    lm_prim_t *p = lm_scene_rect(&S, 80, 10, 120, 50, 2, 0xFF0000, true);
    p->clip = (uint8_t)c;
    lm_rect_t b = lm_prim_bbox(&S, p);
    CHECK(b.x == 100 && b.x + b.w <= 150 && b.y < 10 && b.y + b.h > 50);
    p->clip = 0;
    b = lm_prim_bbox(&S, p);
    CHECK(b.x <= 80 - 4); /* the glow widens it */

    CHECK(lm_glow_rgb(0x000000, 0xFFFFFF) == 0x474747); /* 28 % */
    CHECK(lm_catchup_ms(LM_REDRAW_MS) == LM_CATCHUP_MS && lm_catchup_ms(1000) == 1200);
    CHECK(lm_font_px(LM_FONT_14) == 14 && lm_font_px(LM_FONT_16) == 16 &&
          lm_font_px(LM_FONT_20) == 20 && lm_font_px(LM_FONT_24) == 24);
}

static void test_diff(void) {
    tape_layout_t L;
    tape_layout(1056, &L);
    tape_restore(&T, 1000003);
    tape_scene(&T, &L, &S);
    lm_rect_t r[LM_MAX_DIRTY];

    /* Nothing changed: nothing to repaint. */
    tape_scene(&T, &L, &S2);
    CHECK(lm_scene_diff(&S, &S2, r, LM_MAX_DIRTY) == 0);

    /* No previous scene: everything. */
    int n = lm_scene_diff(NULL, &S2, r, LM_MAX_DIRTY);
    CHECK(n >= 1);

    /* One step without a carry: the tape and the diagram, never the frame
     * or the title, and less than the card. */
    tape_restore(&T, 1000003);
    tape_scene(&T, &L, &S);
    tape_step(&T); /* q0 on a 1: moves right */
    tape_scene(&T, &L, &S2);
    n = lm_scene_diff(&S, &S2, r, LM_MAX_DIRTY);
    long area = 0;
    int frame = 0;
    for (int i = 0; i < n; i++) {
        area += (long)r[i].w * r[i].h;
        frame += r[i].y < 12 || r[i].y + r[i].h > TAPE_H - 12 || r[i].x < 12;
    }
    CHECK(n >= 1 && n <= LM_MAX_DIRTY && frame == 0);
    CHECK(area < 1056L * TAPE_H / 2);

    /* Every changed primitive is covered by some dirty rectangle. */
    int uncovered = 0;
    for (int i = 0; i < S2.nprims; i++) {
        if (i < S.nprims) {
            lm_prim_t a = S.prims[i], b2 = S2.prims[i];
            a.text = b2.text = 0; /* pool offsets may differ for equal text */
            if (memcmp(&a, &b2, sizeof(a)) == 0 &&
                (a.kind != LM_P_TEXT ||
                 strcmp(lm_prim_text(&S, &S.prims[i]), lm_prim_text(&S2, &S2.prims[i])) == 0))
                continue;
        }
        lm_rect_t b = lm_prim_bbox(&S2, &S2.prims[i]);
        if (b.w <= 0)
            continue;
        int in = 0;
        for (int k = 0; k < n; k++)
            in |= b.x >= r[k].x && b.y >= r[k].y && b.x + b.w <= r[k].x + r[k].w &&
                  b.y + b.h <= r[k].y + r[k].h;
        uncovered += !in;
    }
    CHECK(uncovered == 0);

    /* A shorter list: the dropped primitives are repainted too. */
    lm_scene_clear(&S);
    lm_scene_line(&S, 10, 10, 20, 10, 2, 1, false);
    lm_scene_line(&S, 300, 100, 310, 100, 2, 1, false);
    lm_scene_clear(&S2);
    lm_scene_line(&S2, 10, 10, 20, 10, 2, 1, false);
    n = lm_scene_diff(&S, &S2, r, LM_MAX_DIRTY);
    CHECK(n == 1 && r[0].x <= 300 && r[0].x + r[0].w >= 310);

    /* More changes than rectangles: merged, never dropped. */
    lm_scene_clear(&S);
    lm_scene_clear(&S2);
    for (int i = 0; i < 40; i++)
        lm_scene_line(&S2, i * 50, 100, i * 50 + 5, 100, 1, 1, false);
    n = lm_scene_diff(&S, &S2, r, 4);
    CHECK(n == 4);
    int lost = 0;
    for (int i = 0; i < 40; i++) {
        int x = i * 50, in = 0;
        for (int k = 0; k < n; k++)
            in |= x >= r[k].x && x + 5 <= r[k].x + r[k].w;
        lost += !in;
    }
    CHECK(lost == 0);
}

/* ---- The count's persistence ---- */

static void test_persistence(void) {
    const lm_machine_t *M = LM_MACHINES[LM_TAPE];
    uint64_t n;
    CHECK(M->scene && M->redraw_ms && M->available && M->nlamps == 0);
    CHECK(M->redraw_ms() == TAPE_STEP_MS);

    /* Not available until the poll has read the key. */
    CHECK(!M->available());
    CHECK(!lm_tape_pending(&n));
    lm_tape_loaded(41);
    CHECK(M->available());

    /* Rotated in: carries on from the loaded count. */
    static lm_layout_t lay;
    M->layout(1056, &lay);
    CHECK(lay.drawable && lay.nlamps == 0 && lay.nlabels == 0);
    M->reset();
    M->scene(&S);
    CHECK(find_text(&S, "count 41") >= 0);
    CHECK(!lm_tape_pending(&n));

    /* Counting: pending until written; a read meanwhile is ignored. */
    float f[1];
    for (int i = 0; i < 40 && !lm_tape_pending(&n); i++)
        M->advance(1000, f);
    CHECK(lm_tape_pending(&n) && n == 42);
    lm_tape_loaded(41); /* the stale value Redis still holds */
    M->scene(&S);
    CHECK(find_text(&S, "count 42") >= 0);
    lm_tape_written(42);
    CHECK(!lm_tape_pending(&n));

    /* Written while it counted on: still pending, with the newer count. */
    for (int i = 0; i < 40; i++) {
        M->advance(1000, f);
        if (lm_tape_pending(&n) && n == 43)
            break;
    }
    CHECK(lm_tape_pending(&n) && n == 43);
    lm_tape_written(42);
    CHECK(lm_tape_pending(&n) && n == 43);
    lm_tape_written(43);
    CHECK(!lm_tape_pending(&n));

    /* Off screen, Ken sets the key by hand: the next showing starts there. */
    lm_tape_loaded(1000);
    M->reset();
    M->scene(&S);
    CHECK(find_text(&S, "count 1,000") >= 0);
    CHECK(!lm_tape_pending(&n));

    /* Too narrow: not drawable. */
    M->layout(200, &lay);
    CHECK(!lay.drawable);
}

/* ---- Rotation with three machines ---- */

static void test_rotation_three(void) {
    const bool all[LM_NMACHINES] = {true, true, true};
    const bool no_tape[LM_NMACHINES] = {true, true, false};
    const bool tape_only[LM_NMACHINES] = {false, false, true};
    lm_rotation_t r;
    lm_rotation_init(&r);
    CHECK(LM_NMACHINES == 3);
    CHECK(lm_rotation_tick(&r, 0, 60, all) && r.cur == LM_ALTAIR);
    CHECK(lm_rotation_tick(&r, 60000, 60, all) && r.cur == LM_PDP8);
    CHECK(lm_rotation_tick(&r, 120000, 60, all) && r.cur == LM_TAPE);
    CHECK(!lm_rotation_tick(&r, 179999, 60, all));
    CHECK(lm_rotation_tick(&r, 180000, 60, all) && r.cur == LM_ALTAIR);
    /* Not available (count not loaded yet): skipped. */
    CHECK(lm_rotation_tick(&r, 240000, 60, no_tape) && r.cur == LM_PDP8);
    CHECK(lm_rotation_tick(&r, 300000, 60, no_tape) && r.cur == LM_ALTAIR);
    /* Only the tape fits (or is available): it stays. */
    CHECK(lm_rotation_tick(&r, 300500, 60, tape_only) && r.cur == LM_TAPE);
    CHECK(!lm_rotation_tick(&r, 400000, 60, tape_only) && r.cur == LM_TAPE);
}

int main(void) {
    test_table();
    test_count();
    test_restore();
    test_advance();
    test_fmt();
    test_layout_every_width();
    test_scene();
    test_edge_flash();
    test_scene_helpers();
    test_diff();
    test_persistence();
    test_rotation_three();
    printf("test_tape: %d passed, %d failed\n", passed, failed);
    return failed > 0 ? 1 : 0;
}
