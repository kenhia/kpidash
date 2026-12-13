/* test_signal.c — the-signal's panel (WI #5405, sprint 054), and the scene
 * primitives it added to the lamp panel's interface.
 *
 * The record: adoption, a rejected record keeping the last good one, every
 * mock-up sample and every schema example. Staleness against the wall clock.
 * The motion clock: steps, a new scene.id restarting it, a changed vx or spin
 * carrying on, the stale freeze. The words against the mock-up's rules. The
 * scene's whole vocabulary — lines, rings, dots, cell texts; drift, wrap,
 * spin, blink, close — at every width, the capacity rule, and the diff. */
#include "sigpanel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <kdash/kdash_freshness.h>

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

static lm_scene_t S, S2;
static char J[KDASH_SIGNAL_RECORD_MAX * 4];

static const char *SAMPLES[] = {"quiet", "first", "layer1", "calc", "engine",
                                "done",  "grid",  "belt",   "swarm", "live-string"};
#define NSAMPLES (int)(sizeof(SAMPLES) / sizeof(SAMPLES[0]))

static char *slurp(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    size_t got = fread(b, 1, (size_t)n, f);
    fclose(f);
    b[got] = '\0';
    return b;
}

static char *sample(const char *name) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.json", SIGNAL_FIXTURES, name);
    return slurp(path);
}

/* Load a sample fresh: reset, clock at its ts. */
static bool load(const char *name) {
    sig_reset();
    char *j = sample(name);
    bool ok = j && sig_observe(j) == 1;
    if (ok)
        sig_set_now((long long)sig_record()->ts);
    free(j);
    return ok;
}

static bool load_json(const char *j) {
    sig_reset();
    bool ok = sig_observe(j) == 1;
    if (ok)
        sig_set_now((long long)sig_record()->ts);
    return ok;
}

static int find_text(const lm_scene_t *s, int kind, const char *t) {
    for (int i = 0; i < s->nprims; i++)
        if (s->prims[i].kind == kind && strcmp(lm_prim_text(s, &s->prims[i]), t) == 0)
            return i;
    return -1;
}

static int count_kind(const lm_scene_t *s, int kind) {
    int n = 0;
    for (int i = 0; i < s->nprims; i++)
        n += s->prims[i].kind == kind;
    return n;
}

/* Every primitive inside the card. A box pads each stroke by half its width
 * plus 2 px (lm_prim_bbox), so the frame drawn on the card's edge reaches 3
 * px past it on paper; the pixels themselves are checked by
 * render_lamp_panel, which fails on anything drawn outside the panel. */
static bool inside(const lm_scene_t *s, int w) {
    for (int i = 0; i < s->nprims; i++) {
        const lm_prim_t *p = &s->prims[i];
        if (p->kind == LM_P_TEXT) { /* the box is an estimate: measure as the layout did */
            int tw = lm_text_width(lm_prim_text(s, p), p->font, p->letter_space);
            int x = p->align == LM_AL_LEFT ? p->x0 : p->align == LM_AL_RIGHT ? p->x0 - tw : p->x0 - tw / 2;
            if (x < 0 || x + tw > w || p->y0 > SIG_H) {
                fprintf(stderr, "  text '%s' at %d..%d outside %d\n", lm_prim_text(s, p), x, x + tw, w);
                return false;
            }
            continue;
        }
        lm_rect_t b = lm_prim_bbox(s, p);
        if (b.w <= 0 || b.h <= 0)
            continue; /* clipped away entirely */
        if (b.x < -3 || b.y < -3 || b.x + b.w > w + 3 || b.y + b.h > SIG_H + 3) {
            fprintf(stderr, "  prim %d kind %d box %d,%d %dx%d outside %d\n", i,
                    s->prims[i].kind, b.x, b.y, b.w, b.h, w);
            return false;
        }
    }
    return true;
}

/* ---- the record ---- */

static void test_samples_adopt(void) {
    for (int i = 0; i < NSAMPLES; i++) {
        CHECK(load(SAMPLES[i]));
        const kdash_signal_panel_t *r = sig_record();
        CHECK(r && r->layers_count > 0 && r->layers_skipped == 0 && r->prims_skipped == 0);
    }
}

static void test_schema_examples(void) {
    /* The contract's own examples are records the panel must take. */
    char *schema = slurp(KDASH_SCHEMA_DIR "/kdash-signal-panel.schema.json");
    CHECK(schema != NULL);
    if (!schema)
        return;
    /* Each example is an object in the top-level "examples" array; the parser
     * is handed each by finding its braces. */
    char *ex = strstr(schema, "\"examples\"");
    CHECK(ex != NULL);
    int found = 0;
    for (char *p = ex ? strchr(ex, '[') + 1 : NULL; p && *p;) {
        while (*p && *p != '{' && *p != ']')
            p++;
        if (*p != '{')
            break;
        int depth = 0;
        bool str = false;
        char *q = p;
        for (; *q; q++) {
            if (str) {
                if (*q == '\\')
                    q++;
                else if (*q == '"')
                    str = false;
            } else if (*q == '"')
                str = true;
            else if (*q == '{')
                depth++;
            else if (*q == '}' && --depth == 0)
                break;
        }
        char save = q[1];
        q[1] = '\0';
        CHECK(load_json(p));
        sig_set_now((long long)sig_record()->ts);
        sig_scene(1056, &S, NULL);
        CHECK(!S.overflow && inside(&S, 1056));
        q[1] = save;
        p = q + 1;
        found++;
    }
    CHECK(found >= 1);
    free(schema);
}

static void test_observe(void) {
    sig_reset();
    CHECK(sig_record() == NULL);
    CHECK(!LM_MACHINES[LM_SIGNAL]->available()); /* never seen: skipped */
    char *quiet = sample("quiet"), *calc = sample("calc");
    CHECK(sig_observe(quiet) == 1);
    CHECK(LM_MACHINES[LM_SIGNAL]->available());
    CHECK(sig_observe(quiet) == 0); /* unchanged: a strcmp */
    CHECK(sig_observe(NULL) == 0);
    CHECK(sig_observe("{\"ts\":") == -1); /* rejected ... */
    CHECK(sig_record() && strcmp(sig_record()->title, "Nothing unusual") == 0); /* ... last kept */
    CHECK(sig_observe("{}") == -1);
    CHECK(strcmp(sig_record()->title, "Nothing unusual") == 0);
    CHECK(sig_observe(calc) == 1);
    CHECK(strcmp(sig_record()->title, "The String") == 0 && sig_record()->waiting == 1);
    free(quiet);
    free(calc);
}

static void test_stale(void) {
    CHECK(load("quiet"));
    long long ts = (long long)sig_record()->ts; /* expected_refresh_s 15 */
    sig_set_now(ts + 15 + KDASH_CADENCE_GRACE_S);
    CHECK(!sig_stale());
    sig_set_now(ts + 15 + KDASH_CADENCE_GRACE_S + 2);
    CHECK(sig_stale());
    sig_set_now(ts + 840);
    CHECK(sig_age_s() == 840);
    char b[32];
    sig_ago(840, b, sizeof(b));
    CHECK(strcmp(b, "14 min") == 0);
    sig_ago(5399, b, sizeof(b));
    CHECK(strcmp(b, "90 min") == 0);
    sig_ago(5400, b, sizeof(b));
    CHECK(strcmp(b, "2 h") == 0);
    sig_ago(172800, b, sizeof(b));
    CHECK(strcmp(b, "2 days") == 0);
    sig_ago(29, b, sizeof(b));
    CHECK(strcmp(b, "0 min") == 0);

    /* Stale: nothing moves, everything dim, NO SIGNAL and the age. */
    double t0 = sig_time_s();
    sig_advance(5000);
    CHECK(sig_time_s() == t0);
    sig_scene(1056, &S, NULL);
    CHECK(find_text(&S, LM_P_TEXT, "NO SIGNAL \xC2\xB7 14 min") >= 0);
    int t = find_text(&S, LM_P_TEXT, "NOTHING UNUSUAL");
    CHECK(t >= 0 && S.prims[t].rgb == lm_mix(SIG_BG_RGB, 0x29E0E6, SIG_STALE_MIX));
    /* the scene's line, dimmed */
    bool dim = false;
    for (int i = 0; i < S.nprims; i++)
        if (S.prims[i].kind == LM_P_POLY && S.prims[i].clip)
            dim = S.prims[i].rgb == lm_mix(SIG_BG_RGB, 0x29E0E6, SIG_STALE_MIX);
    CHECK(dim);
    /* fresh again: it moves again */
    sig_set_now(ts);
    sig_advance(1000);
    CHECK(sig_time_s() == t0 + 1.0);
}

/* ---- motion ---- */

static void test_clock(void) {
    /* Asks 250: drawn at the floor, SIG_REDRAW_MIN_MS (1000 since the
     * sprint 054 measurement on rpi53). */
    const double step = SIG_REDRAW_MIN_MS / 1000.0;
    CHECK(load("quiet"));
    CHECK(sig_step_ms() == SIG_REDRAW_MIN_MS && sig_redraw_ms() == SIG_REDRAW_MIN_MS);
    sig_advance(SIG_REDRAW_MIN_MS + 10);
    CHECK(fabs(sig_time_s() - step) < 1e-9);
    sig_advance(10);
    CHECK(fabs(sig_time_s() - step) < 1e-9); /* read in whole steps */
    sig_advance(SIG_REDRAW_MIN_MS - 20);
    CHECK(fabs(sig_time_s() - 2 * step) < 1e-9);

    CHECK(load("layer1")); /* asks 500 */
    CHECK(sig_step_ms() == (500 > SIG_REDRAW_MIN_MS ? 500 : SIG_REDRAW_MIN_MS));

    /* the floor and the ceiling */
    CHECK(load("belt")); /* asks 100 */
    CHECK(sig_step_ms() == SIG_REDRAW_MIN_MS && sig_redraw_ms() == SIG_REDRAW_MIN_MS);
    static char j[1024];
    snprintf(j, sizeof(j),
             "{\"ts\":1797142232,\"expected_refresh_s\":15,\"title\":\"T\",\"accent\":\"#29e0e6\","
             "\"act\":\"\",\"waiting\":0,\"headline\":{\"label\":\"\",\"value\":\"\",\"note\":\"\"},"
             "\"gauge\":null,\"log\":null,\"scene\":{\"id\":\"slow\",\"redraw_ms\":5000,"
             "\"layers\":[]}}");
    CHECK(load_json(j));
    CHECK(sig_step_ms() == 5000 && sig_redraw_ms() == SIG_TICK_MAX_MS);
}

/* A record with one layer, for the motion and vocabulary tests. */
static void one_layer(char *out, size_t n, const char *id, const char *layer, int redraw) {
    snprintf(out, n,
             "{\"ts\":1797142232,\"expected_refresh_s\":15,\"title\":\"T\",\"accent\":\"#29e0e6\","
             "\"act\":\"\",\"waiting\":0,\"headline\":{\"label\":\"\",\"value\":\"\",\"note\":\"\"},"
             "\"gauge\":null,\"log\":null,\"scene\":{\"id\":\"%s\",\"redraw_ms\":%d,"
             "\"layers\":[%s]}}",
             id, redraw, layer);
}

/* The first clipped POLY's first point. */
static bool first_pt(const lm_scene_t *s, int *x, int *y) {
    for (int i = 0; i < s->nprims; i++)
        if (s->prims[i].kind == LM_P_POLY && s->prims[i].clip) {
            *x = lm_prim_pts(s, &s->prims[i])[0][0];
            *y = lm_prim_pts(s, &s->prims[i])[0][1];
            return true;
        }
    return false;
}

static void test_drift_and_carry_on(void) {
    static char j[1024];
    int x, y, w = 1056;
    one_layer(j, sizeof(j), "a",
              "{\"x\":500,\"vx\":-32,\"lines\":[{\"c\":\"#ffffff\",\"w\":2,\"p\":[0,10,40,10]}]}",
              250);
    CHECK(load_json(j));
    sig_scene(w, &S, NULL);
    CHECK(first_pt(&S, &x, &y) && x == SIG_SCENE_X + 500 && y == SIG_SCENE_Y + 10);
    /* the scene's box is the clip drawn off-screen (the widget's RAM canvas) */
    CHECK(S.offscreen > 0 && S.offscreen <= S.nclips);
    if (S.offscreen > 0 && S.offscreen <= S.nclips) {
        lm_rect_t c = S.clips[S.offscreen - 1];
        CHECK(c.x == SIG_SCENE_X && c.y == SIG_SCENE_Y && c.w == w - 2 * SIG_SCENE_X &&
              c.h == SIG_SCENE_H);
    }
    sig_advance(1000);
    sig_scene(w, &S, NULL);
    CHECK(first_pt(&S, &x, &y) && x == SIG_SCENE_X + 468);

    /* vx changes under the same id: no jump, then the new speed */
    one_layer(j, sizeof(j), "a",
              "{\"x\":500,\"vx\":-64,\"lines\":[{\"c\":\"#ffffff\",\"w\":2,\"p\":[0,10,40,10]}]}",
              250);
    CHECK(sig_observe(j) == 1);
    sig_scene(w, &S, NULL);
    CHECK(first_pt(&S, &x, &y) && x == SIG_SCENE_X + 468);
    sig_advance(1000);
    sig_scene(w, &S, NULL);
    CHECK(first_pt(&S, &x, &y) && x == SIG_SCENE_X + 404);

    /* a new id: motion restarts from the layer's own origin */
    one_layer(j, sizeof(j), "b",
              "{\"x\":500,\"vx\":-64,\"lines\":[{\"c\":\"#ffffff\",\"w\":2,\"p\":[0,10,40,10]}]}",
              250);
    CHECK(sig_observe(j) == 1);
    CHECK(sig_time_s() == 0);
    sig_scene(w, &S, NULL);
    CHECK(first_pt(&S, &x, &y) && x == SIG_SCENE_X + 500);

    /* rounding: to the nearest pixel, half up */
    one_layer(j, sizeof(j), "c",
              "{\"x\":10.5,\"y\":0.49,\"lines\":[{\"c\":\"#ffffff\",\"w\":2,\"p\":[0,0,40,0]}]}",
              250);
    CHECK(load_json(j));
    sig_scene(w, &S, NULL);
    CHECK(first_pt(&S, &x, &y) && x == SIG_SCENE_X + 11 && y == SIG_SCENE_Y);
    /* `at` is a fraction of the box's width */
    one_layer(j, sizeof(j), "d",
              "{\"at\":0.5,\"lines\":[{\"c\":\"#ffffff\",\"w\":2,\"p\":[0,0,40,0]}]}", 250);
    CHECK(load_json(j));
    sig_scene(w, &S, NULL);
    CHECK(first_pt(&S, &x, &y) && x == SIG_SCENE_X + (w - 2 * SIG_SCENE_X) / 2);
}

static void test_spin(void) {
    static char j[1024];
    int w = 1056;
    one_layer(j, sizeof(j), "s",
              "{\"x\":100,\"y\":60,\"spin\":90,\"lines\":[{\"c\":\"#ffffff\",\"w\":2,"
              "\"p\":[0,0,10,0]}]}",
              250);
    CHECK(load_json(j));
    sig_advance(1000); /* a quarter turn, clockwise */
    sig_scene(w, &S, NULL);
    const lm_prim_t *p = NULL;
    for (int i = 0; i < S.nprims; i++)
        if (S.prims[i].kind == LM_P_POLY && S.prims[i].clip)
            p = &S.prims[i];
    CHECK(p != NULL);
    if (p) {
        const int16_t (*xy)[2] = lm_prim_pts(&S, p);
        CHECK(xy[0][0] == SIG_SCENE_X + 100 && xy[0][1] == SIG_SCENE_Y + 60);
        CHECK(xy[1][0] == SIG_SCENE_X + 100 && xy[1][1] == SIG_SCENE_Y + 70);
    }
    /* spin changes under the same id: the angle carries on */
    one_layer(j, sizeof(j), "s",
              "{\"x\":100,\"y\":60,\"spin\":-90,\"lines\":[{\"c\":\"#ffffff\",\"w\":2,"
              "\"p\":[0,0,10,0]}]}",
              250);
    CHECK(sig_observe(j) == 1);
    sig_scene(w, &S, NULL);
    for (int i = 0; i < S.nprims; i++)
        if (S.prims[i].kind == LM_P_POLY && S.prims[i].clip)
            p = &S.prims[i];
    CHECK(lm_prim_pts(&S, p)[1][1] == SIG_SCENE_Y + 70);
    sig_advance(1000); /* and turns back */
    sig_scene(w, &S, NULL);
    for (int i = 0; i < S.nprims; i++)
        if (S.prims[i].kind == LM_P_POLY && S.prims[i].clip)
            p = &S.prims[i];
    CHECK(lm_prim_pts(&S, p)[1][0] == SIG_SCENE_X + 110 && lm_prim_pts(&S, p)[1][1] == SIG_SCENE_Y + 60);
}

static void test_wrap(void) {
    static char j[1024];
    int w = 1056, W = w - 2 * SIG_SCENE_X;
    one_layer(j, sizeof(j), "w",
              "{\"wrap\":100,\"vx\":-10,\"lines\":[{\"c\":\"#ffffff\",\"w\":2,\"p\":[0,0,10,0]}]}",
              250);
    CHECK(load_json(j));
    sig_stats_t st;
    sig_scene(w, &S, &st);
    /* copies from the first whose stroke reaches the box to the last */
    CHECK(st.copies >= W / 100 && st.copies <= W / 100 + 2);
    int polys = 0;
    for (int i = 0; i < S.nprims; i++)
        polys += S.prims[i].kind == LM_P_POLY && S.prims[i].clip;
    CHECK(polys == st.copies);
    /* the copies are a wrap apart, and drift */
    sig_advance(1000);
    int x, y;
    sig_scene(w, &S, NULL);
    CHECK(first_pt(&S, &x, &y) && ((x - SIG_SCENE_X) % 100 + 100) % 100 == 90);
}

static void test_blink(void) {
    static char j[1024];
    one_layer(j, sizeof(j), "b",
              "{\"blink\":2,\"dots\":[{\"c\":\"#ffffff\",\"r\":3,\"p\":[10,10,20,20]}]}", 250);
    CHECK(load_json(j));
    sig_scene(1056, &S, NULL);
    CHECK(count_kind(&S, LM_P_DOT) == 2);
    sig_advance(1000); /* half a blink: off */
    sig_scene(1056, &S, NULL);
    CHECK(count_kind(&S, LM_P_DOT) == 0);
    sig_advance(1000); /* lit again */
    sig_scene(1056, &S, NULL);
    CHECK(count_kind(&S, LM_P_DOT) == 2);
    /* a dot's diameter is 2r, rounded */
    for (int i = 0; i < S.nprims; i++)
        if (S.prims[i].kind == LM_P_DOT)
            CHECK(S.prims[i].r == 6);
}

static void test_vocabulary(void) {
    /* Every kind the feed has, from the mock-up's sketches of later acts. */
    CHECK(load("belt")); /* lines with close, spin, blink, dots */
    sig_scene(1056, &S, NULL);
    bool closed = false;
    for (int i = 0; i < S.nprims; i++)
        closed |= S.prims[i].kind == LM_P_POLY && S.prims[i].close && S.prims[i].glow;
    CHECK(closed);
    CHECK(count_kind(&S, LM_P_DOT) > 20);

    CHECK(load("swarm")); /* rings, spinning dot rings */
    sig_scene(1056, &S, NULL);
    CHECK(count_kind(&S, LM_P_ARC) >= 3);
    CHECK(count_kind(&S, LM_P_DOT) > 100);

    CHECK(load("grid")); /* blinking rings and dots */
    sig_scene(1056, &S, NULL);
    CHECK(count_kind(&S, LM_P_ARC) > 0);

    CHECK(load("layer1")); /* cell texts */
    sig_scene(1056, &S, NULL);
    CHECK(count_kind(&S, LM_P_CELLS) >= 5);
    int W = 1056 - 2 * SIG_SCENE_X;
    for (int i = 0; i < S.nprims; i++) {
        const lm_prim_t *p = &S.prims[i];
        if (p->kind != LM_P_CELLS)
            continue;
        CHECK(p->r == 16 * 16); /* pitch 16 */
        /* culled to the box, give or take a pitch, and trimmed */
        const char *t = lm_prim_text(&S, p);
        CHECK(t[0] != ' ' && t[strlen(t) - 1] != ' ');
        CHECK(p->x0 > SIG_SCENE_X - 16 && lm_cell_x(p, (int)strlen(t) - 1) < SIG_SCENE_X + W + 16);
    }
    /* "quiet": the heartbeat line, glowing */
    CHECK(load("quiet"));
    sig_scene(1056, &S, NULL);
    bool glow = false;
    for (int i = 0; i < S.nprims; i++)
        glow |= S.prims[i].kind == LM_P_POLY && S.prims[i].clip && S.prims[i].glow &&
                S.prims[i].npts == 8;
    CHECK(glow);
}

/* ---- the words ---- */

static void test_header(void) {
    CHECK(load("quiet"));
    sig_scene(1056, &S, NULL);
    CHECK(find_text(&S, LM_P_TEXT, "NOTHING UNUSUAL") >= 0);
    CHECK(find_text(&S, LM_P_TEXT, "ACT 1 \xC2\xB7 a homelab rack") >= 0);
    CHECK(count_kind(&S, LM_P_TRI) == 0);

    CHECK(load("first")); /* one decision waiting */
    sig_scene(1056, &S, NULL);
    int t = find_text(&S, LM_P_TEXT, "1 DECISION WAITING");
    CHECK(t >= 0 && S.prims[t].rgb == SIG_ORANGE_RGB && S.prims[t].align == LM_AL_RIGHT);
    CHECK(find_text(&S, LM_P_TEXT, "ACT 1 \xC2\xB7 a homelab rack") < 0);
    CHECK(count_kind(&S, LM_P_TRI) == 2); /* the diamond, filled at t 0 */
    sig_advance(1000);
    sig_scene(1056, &S, NULL);
    CHECK(count_kind(&S, LM_P_TRI) == 0); /* and outlined only the next second */
    sig_advance(1000);
    sig_scene(1056, &S, NULL);
    CHECK(count_kind(&S, LM_P_TRI) == 2);

    /* Narrow: the title goes before the count. */
    sig_scene(SIG_MIN_W, &S, NULL);
    CHECK(find_text(&S, LM_P_TEXT, "NOTHING UNUSUAL") < 0);
    CHECK(find_text(&S, LM_P_TEXT, "1 DECISION WAITING") >= 0 ||
          find_text(&S, LM_P_TEXT, "1 WAITING") >= 0);

    char u[64];
    sig_upper("The String", u, sizeof(u));
    CHECK(strcmp(u, "THE STRING") == 0);
    sig_upper("caf\xC3\xA9 \xC3\xB7", u, sizeof(u)); /* é up, ÷ not */
    CHECK(strcmp(u, "CAF\xC3\x89 \xC3\xB7") == 0);
}

static void test_strip(void) {
    CHECK(load("calc"));
    sig_scene(3792 - 6 * 228, &S, NULL); /* wide: 6 cards */
    CHECK(find_text(&S, LM_P_TEXT, "FINISHES IN") >= 0);
    int v = find_text(&S, LM_P_TEXT, "15.8 years");
    CHECK(v >= 0 && S.prims[v].font == LM_FONT_36 && S.prims[v].rgb == SIG_WHITE_RGB);
    CHECK(find_text(&S, LM_P_TEXT, "8.00M of 1.00P \xC2\xB7 2.00M/s") >= 0);
    int l = find_text(&S, LM_P_TEXT, "Decision waiting: How far in");
    CHECK(l >= 0 && S.prims[l].rgb == SIG_LOG_SYS_RGB && S.prims[l].y0 == SIG_STRIP_BASE);

    /* 15 cards leave 372 px: the value, no note, no room for the log */
    sig_scene(372, &S, NULL);
    CHECK(find_text(&S, LM_P_TEXT, "15.8 years") >= 0);
    CHECK(find_text(&S, LM_P_TEXT, "8.00M of 1.00P \xC2\xB7 2.00M/s") < 0);
    CHECK(find_text(&S, LM_P_TEXT, "Decision waiting: How far in") < 0);

    /* the ruler: 16 ticks for of 15, lit up to at 6.9 (0..6) */
    sig_scene(1056, &S, NULL);
    int lit = 0, ticks = 0;
    for (int i = 0; i < S.nprims; i++) {
        const lm_prim_t *p = &S.prims[i];
        if (p->kind == LM_P_POLY && !p->clip && p->npts == 2 && p->x0 == p->x1) {
            ticks++;
            lit += p->rgb == SIG_GREEN_RGB;
        }
    }
    CHECK(ticks == 16 && lit == 7);
    CHECK(count_kind(&S, LM_P_DOT) == 1); /* the gauge's head */

    /* the log wraps to two lines and ends in an ellipsis when it must */
    static char lines[2][SIG_LINE_MAX];
    int n = sig_wrap("one two three four five six seven eight nine ten", 120, LM_FONT_20, lines, 2);
    CHECK(n == 2);
    CHECK(lm_text_width(lines[0], LM_FONT_20, 0) <= 120);
    CHECK(lm_text_width(lines[1], LM_FONT_20, 0) <= 120);
    size_t len = strlen(lines[1]);
    CHECK(len >= 3 && strcmp(lines[1] + len - 3, "\xE2\x80\xA6") == 0);
    n = sig_wrap("short", 300, LM_FONT_20, lines, 2);
    CHECK(n == 1 && strcmp(lines[0], "short") == 0);
    /* a single word too long for the width is shortened with an ellipsis */
    n = sig_wrap("abcdefghijklmnopqrstuvwxyz", 100, LM_FONT_20, lines, 2);
    CHECK(n == 1 && lm_text_width(lines[0], LM_FONT_20, 0) <= 100);

    /* a two-line log sits at 206 and 230 */
    CHECK(load("swarm"));
    sig_scene(1056, &S, NULL);
    int y206 = 0, y230 = 0;
    for (int i = 0; i < S.nprims; i++)
        if (S.prims[i].kind == LM_P_TEXT && S.prims[i].rgb == SIG_LOG_AI_RGB) {
            y206 += S.prims[i].y0 == 206;
            y230 += S.prims[i].y0 == 230;
        }
    CHECK(y206 == 1 && y230 == 1);
}

/* ---- every width, every sample ---- */

static void test_every_width(void) {
    for (int i = 0; i < NSAMPLES; i++) {
        CHECK(load(SAMPLES[i]));
        sig_advance(3000);
        bool ok = true;
        for (int w = 0; w <= 3792; w += 7) {
            sig_stats_t st;
            sig_scene(w, &S, &st);
            if (w < SIG_MIN_W) {
                ok &= S.nprims == 0;
                continue;
            }
            ok &= !S.overflow && st.dropped == 0 && inside(&S, w);
        }
        CHECK(ok);
    }
    CHECK(!LM_MACHINES[LM_SIGNAL]->redraw_ms || LM_MACHINES[LM_SIGNAL]->redraw_ms() > 0);
    lm_layout_t L;
    LM_MACHINES[LM_SIGNAL]->layout(SIG_MIN_W - 1, &L);
    CHECK(!L.drawable);
    LM_MACHINES[LM_SIGNAL]->layout(SIG_MIN_W, &L);
    CHECK(L.drawable);
}

/* ---- capacity ---- */

static void test_capacity(void) {
    /* The contract's caps: 32 layers of 16 lines of 64 points, repeating
     * every 64 px. Far past what a scene holds: the front is dropped whole,
     * and the words, which go in first, are never what is lost. The record
     * would be far over 16 KB, so build one at 16 KB instead. */
    size_t n = 0;
    n += (size_t)snprintf(J + n, sizeof(J) - n,
                          "{\"ts\":1797142232,\"expected_refresh_s\":15,\"title\":\"Full\","
                          "\"accent\":\"#29e0e6\",\"act\":\"A\",\"waiting\":0,\"headline\":{"
                          "\"label\":\"L\",\"value\":\"V\",\"note\":\"N\"},\"gauge\":{\"at\":1,"
                          "\"of\":3},\"log\":{\"kind\":\"ai\",\"text\":\"log\"},\"scene\":{\"id\":"
                          "\"full\",\"redraw_ms\":250,\"layers\":[");
    for (int l = 0; l < 32 && n < KDASH_SIGNAL_RECORD_MAX - 600; l++) {
        n += (size_t)snprintf(J + n, sizeof(J) - n, "%s{\"wrap\":64,\"lines\":[", l ? "," : "");
        for (int i = 0; i < 2 && n < KDASH_SIGNAL_RECORD_MAX - 600; i++) {
            n += (size_t)snprintf(J + n, sizeof(J) - n, "%s{\"c\":\"#ffffff\",\"w\":1,\"p\":[",
                                  i ? "," : "");
            for (int k = 0; k < 64; k++)
                n += (size_t)snprintf(J + n, sizeof(J) - n, "%s%d,%d", k ? "," : "", k % 9,
                                      (k * 7) % 100);
            n += (size_t)snprintf(J + n, sizeof(J) - n, "]}");
        }
        n += (size_t)snprintf(J + n, sizeof(J) - n, "]}");
    }
    n += (size_t)snprintf(J + n, sizeof(J) - n, "]}}");
    CHECK(n <= KDASH_SIGNAL_RECORD_MAX);
    CHECK(load_json(J));
    sig_stats_t st;
    sig_scene(3792 - 6 * 228, &S, &st);
    CHECK(S.overflow && st.dropped > 0);
    CHECK(find_text(&S, LM_P_TEXT, "FULL") >= 0);
    CHECK(find_text(&S, LM_P_TEXT, "V") >= 0);
    CHECK(count_kind(&S, LM_P_DOT) == 1);
    CHECK(inside(&S, 3792 - 6 * 228));
}

/* ---- the new primitives and the diff ---- */

static void test_primitives(void) {
    lm_scene_clear(&S);
    const int16_t a[3][2] = {{10, 10}, {50, 30}, {90, 10}};
    lm_prim_t *p = lm_scene_poly(&S, a, 3, false, 2, 0xFFFFFF, true);
    CHECK(p && p->npts == 3 && p->x0 == 10 && p->y0 == 10 && p->x1 == 90 && p->y1 == 30);
    CHECK(lm_scene_poly(&S, a, 1, false, 2, 0xFFFFFF, false) == NULL); /* one point: no line */
    lm_rect_t b = lm_prim_bbox(&S, p);
    CHECK(b.x <= 10 - 4 && b.x + b.w >= 90 + 4 && b.y <= 10 - 4 && b.y + b.h >= 30 + 4);
    p = lm_scene_dot(&S, 100, 100, 5, 0xFFFFFF);
    b = lm_prim_bbox(&S, p);
    CHECK(b.x <= 98 && b.x + b.w >= 103 && b.y <= 98 && b.y + b.h >= 103);
    p = lm_scene_cells(&S, "0101", 20, 60, 16 * 16, LM_FONT_20, 0xFFFFFF);
    CHECK(p && p->kind == LM_P_CELLS && lm_cell_x(p, 3) == 20 + 48);
    b = lm_prim_bbox(&S, p);
    CHECK(b.x <= 12 && b.x + b.w >= 76 && b.y <= 50 && b.y + b.h >= 70);

    /* the diff sees points, not just the box */
    lm_scene_clear(&S2);
    const int16_t c[3][2] = {{10, 10}, {50, 20}, {90, 10}};
    S2 = S;
    lm_rect_t d[LM_MAX_DIRTY];
    CHECK(lm_scene_diff(&S, &S2, d, LM_MAX_DIRTY) == 0);
    lm_scene_clear(&S2);
    lm_scene_poly(&S2, c, 3, false, 2, 0xFFFFFF, true);
    lm_scene_dot(&S2, 100, 100, 5, 0xFFFFFF);
    lm_scene_cells(&S2, "0101", 20, 60, 16 * 16, LM_FONT_20, 0xFFFFFF);
    /* same box (90 wide, 10..30 vs 10..20 is not), so make it the same box */
    lm_scene_clear(&S2);
    const int16_t e[4][2] = {{10, 10}, {50, 30}, {70, 20}, {90, 10}};
    lm_scene_poly(&S2, e, 4, false, 2, 0xFFFFFF, true);
    lm_scene_dot(&S2, 100, 100, 5, 0xFFFFFF);
    lm_scene_cells(&S2, "0110", 20, 60, 16 * 16, LM_FONT_20, 0xFFFFFF);
    CHECK(S2.prims[0].x0 == S.prims[0].x0 && S2.prims[0].y1 == S.prims[0].y1);
    int nd = lm_scene_diff(&S, &S2, d, LM_MAX_DIRTY);
    CHECK(nd >= 1);
    /* the dot did not change: nothing dirty covers it alone */
    bool dot_only = false;
    for (int i = 0; i < nd; i++)
        dot_only |= d[i].x >= 95 && d[i].y >= 95;
    CHECK(!dot_only);

    /* the point pool's cap */
    lm_scene_clear(&S);
    static int16_t big[LM_POINT_POOL][2];
    CHECK(lm_scene_poly(&S, (const int16_t (*)[2])big, LM_POINT_POOL, false, 1, 0, false) != NULL);
    CHECK(lm_scene_poly(&S, a, 2, false, 1, 0, false) == NULL && S.overflow);
}

static void test_repaint(void) {
    /* What a String step repaints: only the scene's box, never the words. */
    CHECK(load("layer1"));
    int w = 1056;
    sig_scene(w, &S, NULL);
    sig_scene(w, &S2, NULL);
    lm_rect_t d[LM_MAX_DIRTY];
    CHECK(lm_scene_diff(&S, &S2, d, LM_MAX_DIRTY) == 0); /* unchanged: nothing */
    sig_advance(sig_step_ms());
    sig_scene(w, &S2, NULL);
    int n = lm_scene_diff(&S, &S2, d, LM_MAX_DIRTY);
    CHECK(n >= 1);
    long area = 0;
    for (int i = 0; i < n; i++) {
        CHECK(d[i].x >= SIG_SCENE_X && d[i].y >= SIG_SCENE_Y &&
              d[i].x + d[i].w <= w - SIG_SCENE_X && d[i].y + d[i].h <= SIG_SCENE_Y + SIG_SCENE_H);
        area += (long)d[i].w * d[i].h;
    }
    CHECK(area <= (long)(w - 2 * SIG_SCENE_X) * SIG_SCENE_H);
    printf("  a String step at %d px repaints %d rect(s), %ld px (the scene box is %d)\n", w, n,
           area, (w - 2 * SIG_SCENE_X) * SIG_SCENE_H);

    /* a new ts with nothing else changed repaints nothing */
    char *j = sample("layer1");
    char *ts = strstr(j, "1797142234.24014");
    CHECK(ts != NULL);
    if (ts)
        memcpy(ts, "1797142249.24014", 16);
    CHECK(sig_observe(j) == 1);
    sig_scene(w, &S, NULL);
    CHECK(lm_scene_diff(&S2, &S, d, LM_MAX_DIRTY) == 0);
    free(j);
}

static void test_rotation(void) {
    lm_rotation_t r;
    lm_rotation_init(&r);
    const bool all[LM_NMACHINES] = {true, true, true, true};
    const bool no_signal[LM_NMACHINES] = {true, true, true, false};
    CHECK(LM_NMACHINES == 4);
    CHECK(lm_rotation_tick(&r, 0, 60, all) && r.cur == LM_ALTAIR);
    CHECK(lm_rotation_tick(&r, 60000, 60, all) && r.cur == LM_PDP8);
    CHECK(lm_rotation_tick(&r, 120000, 60, all) && r.cur == LM_TAPE);
    CHECK(lm_rotation_tick(&r, 180000, 60, all) && r.cur == LM_SIGNAL);
    CHECK(lm_rotation_tick(&r, 240000, 60, all) && r.cur == LM_ALTAIR);
    lm_rotation_init(&r);
    lm_rotation_tick(&r, 0, 60, no_signal);
    lm_rotation_tick(&r, 60000, 60, no_signal);
    lm_rotation_tick(&r, 120000, 60, no_signal);
    CHECK(lm_rotation_tick(&r, 180000, 60, no_signal) && r.cur == LM_ALTAIR); /* skipped */
}

int main(void) {
    test_samples_adopt();
    test_schema_examples();
    test_observe();
    test_stale();
    test_clock();
    test_drift_and_carry_on();
    test_spin();
    test_wrap();
    test_blink();
    test_vocabulary();
    test_header();
    test_strip();
    test_every_width();
    test_capacity();
    test_primitives();
    test_repaint();
    test_rotation();
    printf("test_signal: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
