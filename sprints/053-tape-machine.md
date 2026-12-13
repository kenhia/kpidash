# 053 — Lamp panel: one-tape machine, and the self-drawing machine interface

korg proposal 5407 (program 5409, slice 2), covering WI 5381. Run as a karc
leg on kai, under an overseer.

## Goal

A third machine in the footer lamp panel's rotation: the-signal's one-tape
binary counter, with its count kept in Redis. It is the first machine that is
not lamps, so the sprint also settles how a lamp-panel machine draws itself
through one callback-drawn object. Sprint 054 (the-signal's panel, WI 5405)
reuses that interface, so it is designed for both.

## Premise check

- `lampmach.h` is lamps and labels on a fixed 500 ms tick (`LM_REDRAW_MS`),
  with no way for a machine to draw itself: holds.
- The rotation (`lm_rotation_tick`) and the widget loop over `LM_NMACHINES`
  rather than naming two machines: a third entry is picked up as is. To be
  rechecked in the render harness and tests when the enum grows.
- `→` (U+2192) and `␣` (U+2423) are not in the generated fonts' RANGE; `·`
  (U+00B7) is. The edge labels draw those two glyphs as lines instead of
  regenerating fonts.

## Mock-up (step 1, the Awaiting Ken gate)

`sprints/planning/tape-mockups.html`, following 045's convention: the bottom
276 px of the 3840-wide panel at real size, status cards 6 to 15. Every colour
on the canvas is opaque, pre-mixed against the-signal's `#06080c` background,
so it shows what LVGL can draw cheaply on the Pi. Stills are attached to WI
5381 (`tape-n12`, `-n14`, `-n15`, `-n6`, `-n12-fresh`, `-n12-plain-flat`).

Decisions proposed in it, each a control with the recommendation as default:

- Scale 1.5 against the prototype (its widget is about 175 px tall, the panel
  240), snapped to the repo's Montserrat Bold sizes: cells 42 px, symbols 24,
  state names 20, edge labels 16, captions 14, circle radius 28.
- Widths: tape and diagram from 730 px free width (diagram 38 % of the inner
  width, at most 315 px); tape alone from 240 px, with the count under the
  title; under 240 px not drawable. A first cut put the threshold at 570 px
  and the diagram was cramped at 14 cards (600 px), so it moved up.
- The-signal's frame (1 px orange border, two corner brackets) inside the
  rounded card.
- Glow: one shared helper, the line drawn first 6 px wider at 28 % over the
  background (WI 5405's figure), on active parts only.
- One redraw per step at 1000 ms, on the existing one-second rhythm: tape
  cuts rather than eases, the edge just taken stays white until the next step.
- Small arrowheads on the diagram's edges.

Ken approved it as recommended (relayed by the overseer, comment 5614 on
WI 5381), all six points.

## The interface (step 2)

The proposal named four needs, for this machine and for the-signal's panel
(WI 5405, "Notes for the C side"). This is how each is met in
`src/lampmach.h`:

1. **A draw callback.** A machine with no lamps sets `scene(lm_scene_t *)`.
   It describes its whole picture as a display list: lines, outlined
   rectangles, arcs, filled triangles and text. Each primitive has an opaque
   colour, an optional glow and an optional clip rectangle. The list is pure
   data, so the gate can test a layout at every width without LVGL. The
   widget draws it in one object from `LV_EVENT_DRAW_MAIN`. WI 5405's scene
   vocabulary (lines, rings, dots, text in layers) maps onto these
   primitives; its layers would become clip rectangles and ordering.
2. **A redraw period the machine chooses.** The optional
   `redraw_ms()` is read on every tick, and the panel's timer follows it.
   The tape machine asks for 1000 ms; NULL keeps the lamp machines at 500.
   It is a function, not a constant, so a feed can change it at run time
   (WI 5405's `scene.redraw_ms`). The stall cap scales with it
   (`lm_catchup_ms`, 6/5 of the period), which is the old 600 ms at 500 ms.
3. **"Not drawable".** Two routes. `layout(w).drawable` is the width answer,
   as before. The new optional `available()` is the "nothing to show yet"
   answer: the rotation skips such a machine as if it did not fit. The tape
   machine is unavailable until its count has been read. WI 5405's "never
   seen in this run" is the same case.
4. **Repaint only what changed.** The widget keeps the previous scene, and
   `lm_scene_diff` compares the two primitive by primitive. Text is compared
   by content. A changed clip rectangle counts as a change to everything
   clipped to it. Only the boxes of primitives that differ are invalidated,
   merged into at most 8 rectangles; when there are more, they are merged,
   never dropped. The draw callback skips primitives outside the area being
   drawn. This covers WI 5405's "compare what is drawn before repainting"
   with no machine-side bookkeeping. A tape step repaints the tape strip,
   the diagram and the count, never the frame or the title (tested).

**Glow** is one shared pass in the widget: the stroke drawn first, 6 px
wider (`LM_GLOW_EXTRA`), in `lm_glow_rgb` = 28 % of its colour over the card
(`LM_GLOW_MIX`, WI 5405's figure). It is opaque, so it costs no read-back.

The Altair and PDP-8 adapters are unchanged. Their `render_lamp_panel`
output at 8, 12 and 14 cards is **byte-identical** to the pre-sprint binary
(`build-native`, 2026-12-05; `cmp` on all six BMPs).

## The model (step 3)

`src/tape.{h,c}`, pure. The tape is 72 cells, enough for every bit of a
64-bit count. `tape_advance` steps once per 1000 ms. A tick up to 100 ms
early still steps, so lv_timer jitter neither skips nor doubles a step. A
long stall owes at most two steps.

`tests/test_tape.c` (156 checks) covers:

- each row of the transition table;
- the first three increments (1, 10, 11);
- binary(count) on the tape after every increment, up to 5000;
- restoring from eight counts up to 2^64−1;
- a restored machine stepping in lockstep with one that never stopped;
- the step timing;
- the layout and scene at every width from 0 to 3792, with every primitive
  inside the card and no overflow;
- the edge flash for all four edges;
- the scene helpers' limits and the diff;
- the persistence rules;
- the rotation with three machines.

`test_redis_json` gained the count parser's cases.

**A correction to the work item's arithmetic.** An increment costs
t(c−1) + t(c) + 2 transitions, where t is the number of trailing ones. That
averages **four**, not the "2k+3, about five" in WI 5381. The test asserts
the exact formula. At one transition a second the machine counts about
21,600 a day on screen, not 17K.

## The count in Redis (step 4)

`kpidash:lamps:tape:count`, a decimal string with no TTL. Documented in
CLIENT-PROTOCOL.md §9.8 and declared in `protocol.h`.

The I/O runs in `main.c`'s `sync_tape_count`, after `redis_poll`, and issues
one command per 1 s poll on the poll's 50 ms timeout:

- While the machine has counted past what Redis holds, it SETs the count.
- Otherwise it GETs the key, which is how the count arrives after a start
  and how a hand edit is picked up while the machine is off screen.
- A read is ignored while a write is pending, so a stale value cannot roll
  the count back.

It lives in `main.c` rather than `redis.c` because `redis.c` links into
several tests. `redis.c` gained only the generic `redis_get_count`,
`redis_set_count` and `redis_parse_count`.

## Rotation (step 5)

`lm_rotation_tick` and the widget already loop over `LM_NMACHINES`, so
`LM_TAPE` took its place with no selector changes. The existing two-machine
rotation tests pass unchanged, because the tape is `false` in their arrays.
`test_tape` adds Altair → PDP-8 → tape → Altair, and skipping the tape while
it is unavailable.

## One deviation from the approved mock-up

The mock-up drew the tape-only layout from 240 px. The LVGL title,
"ONE-TAPE MACHINE" at 16 px with 5 px letter spacing, needs about 300 px, so
`TAPE_MIN_W` is **320**. No reachable card count lands between 240 and 372:
15 cards leave 372 px and 16 leave 144. Nothing that can appear on the panel
changes. The mock-up's text and code were updated to match.

## Renders

`render_lamp_panel … tape` is added at 6, 12, 13, 14, 15 and 16 cards. The
harness reloads a count of 1,000,003. At 12 cards, after 4 s, it matches the
approved mock-up still `tape-n12` (same state, 4 steps from 1,000,003). The
renders draw 97 primitives at 12 cards, 161 at 6 and 30 at 15. Nothing is
drawn outside the panel's span.

## Gates

- `just check`: all green. ctest 26/26 (test_tape is new),
  `check-release` at `-O3 -Werror`, client 174 passed, units, scripts, and
  fonts 25/25.
- `just check-warnings-full`: the whole tree at `-O3 -Werror` with no
  warnings. Its ctest renders pass 17/17, including the six new tape
  renders.

## Pre-ship reading (CPU)

**12.4 % of a core** on the current build, before any deploy. Method, as in
045: 120 s of `utime + stime` from `/proc` at 100 Hz, 1491 ticks, ending
23:40:14 PST on 2026-12-12. Process `kpidash.service` pid 50002. Probed from
kai, the deploy host, over ssh, with no second process started.

The service started at 2026-12-09 20:16:11 PST and the period key was absent
(900 s). That puts the window 1323 to 1443 s into the 1800 s cycle, which is
the **PDP-8's** half (inferred, not captured). 045 recorded 10.7 and
11.6 %, and single readings across 042 to 045 ran from 8.4 to 11.6 %.

The after reading, with the tape machine on screen for the whole window,
belongs to the deploy. It will be taken by 045's method: the period key set
long enough to hold the tape on screen around a 120 s window, then deleted.

## Deployed

Deployed on 2026-12-12 at 23:44 PST (07:44 UTC on 12-13), in the ship turn,
after the overseer's clearance (korg:5407 comment 5626). It went to rpi53
with `scripts/deploy.sh` from kai. There is no `.sprint-deploy`.

- **`7183223`** (PR #57).
  - The service is active (NRestarts=0).
  - The dashboard self-reports `7183223 (2026-12-13)`.
  - `just check` and `just check-warnings-full` passed on the merged `main`
    first.
  - The aarch64 build and link printed no warnings.
- **The tape takes its turn.** The count key did not exist before, and the
  period key was absent.
  - I set `kpidash:cmd:lamps:period` to 10. 13 s later the key appeared with
    count 1 (07:44:46 UTC): the machine had loaded the absent key as 0,
    become available, and come on screen after the Altair and the PDP-8.
  - I then set the period to 600 to hold it on screen. It counted 1 → 3 in
    the next 8 s.
- **Live capture** (`krpidss`, from kai): `img-1529` on WI 5381, the footer's
  right end at full resolution.
  - Count 4, q1 active in cyan, the q0→q1 edge just taken in white, and
    blanks drawn as middle dots.
  - It matches the mock-up, with one defect: a lit *curved* edge reads
    **dashed** (zoom `img-152a`). Each of the curve's 10 segments draws its
    glow and then its stroke, so the next segment's glow paints over the
    joint. The offline stills had a loop lit, not a curve, so they never
    showed it. The fix is to draw all glow passes before all strokes. Filed
    as **WI 5419**, because the clearance rules that a fix after the merge is
    a new slice. Proposed for 054, which uses the same draw path.
- **Panel CPU, with the tape on screen: 10.1 % of a core.**
  - Method, as in 045: 1216 ticks of `utime + stime` from `/proc` at 100 Hz
    over **120 s**, 07:45:16 to 07:47:16 UTC (23:45 to 23:47 PST), pid 427960.
  - The whole window sat inside the tape's showing. It came on at about
    07:44:45, and with the period at 600 it would have stayed on until about
    07:54:45.
  - Before the ship it read 12.4 % on the old build with the PDP-8 on screen.
    045 recorded 10.7 and 11.6 %. The tape machine, its once-a-second
    repaint and the glow pass add nothing measurable.
  - The count went 9 → 39 in the window: 30 increments in 120 transitions,
    four per increment, as corrected above.
  - I probed from kai, the deploy host, over ssh, with no second process
    started.
- **The count survives a restart.**
  - Count 41 at 07:47:23 UTC; then `systemctl restart kpidash.service`. The
    service came back active and the key still read 41.
  - I set the period to 10 to bring the tape back. 23 s later it counted
    41 → 42 (07:47:49 UTC), continuing from the persisted count rather than
    from 0.
- **The period key was deleted** at 07:48:01 UTC (`EXISTS` 0), so the 900 s
  default is back.
- **Redis durability** (read only, nothing changed), as the overseer asked:
  - rpi53's Redis snapshots RDB on `save 3600 1 300 100 60 10000`, with
    `appendonly no`. The last save was 07:45:04 UTC, status ok, in
    `/var/lib/redis`.
  - The panel's telemetry writes make a snapshot at least every 300 s. So a
    Redis crash or power cut loses at most about five minutes of counting,
    roughly 75 counts at the panel's four transitions per count. It never
    loses the whole count, unless `dump.rdb` itself is lost. The key has no
    TTL (`TTL` -1).
