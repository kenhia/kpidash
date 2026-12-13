# 054 — Lamp panel: the-signal's panel, drawn from kdash:signal:panel

korg proposal 5408 (program 5409, slice 3), covering WI 5405 and WI 5419.
Run as a karc leg on kai, under an overseer.

## Goal

The fourth machine in the footer's lamp rotation: the-signal's own panel,
drawn from one Redis record, `kdash:signal:panel`. The record carries finished
words and a `scene` of lines, rings, dots and texts in layers that drift,
repeat, turn and blink. kpidash is the renderer and knows nothing about the
story. Ken approved the mock-up on 2026-12-12, and it is the specification:
`sprints/planning/signal-panel-mockup.html`, copied from the-signal at
`9a648fb`.

The overseer added WI 5419 before launch, to be done first: the glow
ordering bug found live on the one-tape machine.

## Premise check

- **WI 5419**: holds. `scene_draw_cb` drew each primitive's glow and then its
  stroke before moving on, so the next segment's glow painted over the joint.
- **WI 5405**: holds, with two premises settled by the earlier slices.
  - kdashdata 036 put the parser in libkdash (`kdash_parse_signal_panel`,
    CD-35). I pinned `lib/kdashdata` at **`2e7e502`**, as the overseer named.
    kpidash links `kdash_core` only, so it does its own GET, as for
    `kdash:agents`.
  - 053's self-drawing interface fits, with the additions below.
  - The writer is live: `GET kdash:signal:panel` on rpi53 returned a fresh
    record (ts 4 s old) at 00:03 PST on 12-13. It is in
    `tests/fixtures/signal/live-string.json`.
- **No cross-project plan** covers kpidash (the routing table does not list
  it).

## WI 5419: glow under every stroke

`scene_draw_cb` now makes two passes over the scene: every glow first, then
every primitive. The per-primitive cull by box is unchanged, so no extra area
is repainted.

**Offline proof**: I ran `render_lamp_panel … 12 2 tape` at count 1,000,003.
Two steps in, edge q0→q1 is lit, and the curve is continuous at every joint,
checked at 6× zoom.

**Owed at deploy**: a live look at rpi53, with a capture attached to WI 5419.

## The interface: what the panel needed (053's open points)

The overseer's carry-forward (comment 5627) listed five places where 053's
`lm_scene_t` did not fit the-signal's scene. Each was settled as follows.

- **Capacity.** `LM_MAX_PRIMS` went from 384 to 2048. The text pool grew to
  16 KB. There is a new 8192-point pool for polylines.
  - A scene is about 120 KB, so every scene is static.
  - The contract allows far more than any frame should draw: 32 layers of 16
    lines of 64 points, repeated every 64 px. The **degradation rule**:
    - the words, frame and ruler go in first;
    - the layers go in after them, back to front;
    - a primitive that does not fit is dropped whole, and `overflow` is set.
  - So an overloaded scene loses its front layers' last primitives and never
    the words. The words never overlap the scene's box, so the order changes
    no pixel. `test_capacity` builds a 16 KB record that overflows and checks
    the words survive.
  - The fixtures are far below the caps: the String uses about 40
    primitives, and the Swarm sketch about 300 dots.
- **Lines.** A new `POLY` primitive is a polyline from the point pool,
  rather than one primitive per segment. Its corners are round and its ends
  butt, which is what a canvas path with `lineJoin = round` draws. A closed
  path is round all round. Its box is stored on the primitive, so the diff
  and the cull never walk the points. The diff compares the points
  themselves.
- **Dots.** A new `DOT` primitive is a filled circle: an opaque
  `lv_draw_rect` with `LV_RADIUS_CIRCLE`. The diameter is round(2r), so
  r 1.5 draws 3 px.
- **Rings** are full `ARC`s, which 053 already had.
- **Coordinates and rounding.** Positions are rounded to the nearest pixel,
  half up, **after** motion.
  - A layer's offset is one number, so drift never distorts a shape.
  - A turning layer's points are rounded one at a time.
  - The canvas anti-aliases the fraction instead, so the two differ by at
    most half a pixel.
  - `lv_value_precise_t` is `int32_t` here (`LV_USE_FLOAT` is off), so
    pixels are what LVGL takes anyway.
  - `test_drift_and_carry_on` pins the half-up rule.
- **Text.** A new `CELLS` primitive holds one string, a first-cell centre
  and a pitch in 1/16 px.
  - The widget draws each character centred in its own cell with
    `lv_draw_character`, and only the cells the area being drawn touches.
  - The scene builder keeps only the characters within a pitch of the box,
    and trims spaces off both ends. Each text in each wrap copy is one
    primitive.
  - The feed's font is Montserrat Bold 20, so the mixed text sizes come
    from the repo's generated fonts. `·`, `’` and `…` are all in their
    range.
- **The diff and what is repainted.** A String step moves every cell run,
  so every `CELLS` primitive differs and the dirty rectangles merge into
  one. Measured in `test_repaint`: **one rectangle, exactly the scene's
  box**, 1048 × 120 = 125,760 px at 12 cards. The words, ruler and frame are
  never repainted by a step. A new `ts` with nothing else changed repaints
  nothing. So the "compare what is drawn" requirement is met by the diff
  with no machine-side bookkeeping, as 053 intended.
- **Also added:**
  - `LM_FONT_36`, for the headline value.
  - `lm_mix()`, made public.
  - `lm_text_width()`: the widget installs LVGL's measure at create. The
    gate uses an estimate from the font size, so layout stays pure and
    deterministic.

The one-tape machine is unchanged apart from the glow ordering. Its tests
pass unchanged, except the machine count, which is now four.

## The machine (`src/sigpanel.{h,c}`)

Named `sigpanel`, not `signal`: a `src/signal.h` shadowed the system
`<signal.h>` that `main.c` includes.

- **The record**:
  - It is parsed into a static scratch and copied on success, so a rejected
    record leaves the last good one up. The struct is 90 KB, and both copies
    are static.
  - An unchanged value costs one strcmp.
  - What the parser skipped is one log line on change, as for
    `kdash:agents`.
- **Never seen in this run**: `available()` is false, and the rotation skips
  the panel. **Under 360 px**: not drawable.
- **Stale**: judged with `kdash_cadence_stale` (CD-28) against the wall clock
  the poll hands over every second, record or not.
  - Everything is drawn at 35 % over the background.
  - The frame line drops to 20 %.
  - The motion clock stops.
  - The header reads `NO SIGNAL · <age>` in orange.
- **Three clocks**:
  - The wall clock judges staleness only.
  - The motion clock runs while the panel is on screen and fresh, and
    restarts when `scene.id` changes. It is read in whole steps of the
    scene's `redraw_ms`, as the mock-up's `frozen = tick * every` does, so
    each String redraw moves exactly one cell.
  - The diamond blinks on the motion clock read in whole panel ticks.
  - The motion clock pauses off screen, and `reset` leaves it alone, so the
    picture carries on from where it was when the panel comes round again.
    On screen this cannot be told apart from wall time, and it keeps the
    module pure.
- **Carry on under the same id**: each layer keeps a base offset, a base
  angle and the time they were taken.
  - A changed `vx` or `spin` rebases at the current time, so there is no
    jump.
  - Layers are matched by index.
  - `test_drift_and_carry_on` and `test_spin` cover both.
- **The redraw period**:
  - `redraw_ms` is floored at `SIG_REDRAW_MIN_MS`. It is **250**, so
    the String's 500 ms and the Engine's 250 ms are drawn as asked. It was
    raised to 1000 (`a394729`) while the scene was drawn straight into the
    framebuffer, and put back to 250 with the off-screen box (`5e781bb`);
    see the CPU section.
  - The panel ticks at least once a second (`SIG_TICK_MAX_MS`) for the
    diamond and the age. Between motion steps the scene is unchanged and
    repaints nothing.
- **The words** are a line-for-line port of `drawPanel`: the header's fit
  rule, the ruler, the headline, the note, and the log in what is left.
  - `sig_wrap` is the mock-up's `wrapText`, including its
    `/.…?$/ → '…'` shortening.
  - The one measured deviation: the canvas puts letter spacing after every
    character, the last included, and LVGL only between them. The title's
    measure adds one space back. At 15 cards (372 px) that is the
    difference between the mock-up's "1 WAITING" with no title, which now
    matches, and both.

## Renders

`render_lamp_panel <out> <cards> <s> signal <record.json> [stale s]` draws any
record offline. ctest renders every mock-up sample, the live record, calc at
6, 14 and 15 cards, and calc stale at 840 s, which reads "NO SIGNAL · 14 min".
Compared by eye with the approved still (`panel-mockup.png`):

- **12 cards, calc**: the String's cell runs, "1 DECISION WAITING" with the
  diamond, "FINISHES IN 15.8 years", and the log. The note is dropped, as in
  the mock-up.
- **6, 14 and 15 cards**: the note is back at 6; the title gives way at 15.
- **quiet / first**: the heartbeat line glows; "1 DECISION WAITING" replaces
  the act.
- **stale**: dim, still, orange "NO SIGNAL".
- **grid, belt, swarm** (the sketches of later acts):
  - rings and blinking dots;
  - closed, spinning, glowing rocks and a blinking beam;
  - spinning rings of dots around a glowing ring.

  The whole vocabulary draws with no act-specific code.
- **live-string**: "126 days", decision waiting "The schematic", diamond
  filled.

Nothing is drawn outside the panel's span: the harness fails on stray pixels.

## Gates

- `just check`: green. ctest 27/27 (`test_signal` is new, 230 checks),
  `check-release` at `-O3 -Werror`, client, units, scripts, fonts.
- `just check-warnings-full`: the whole tree at `-O3 -Werror`, no warnings.
  Its ctest passes 78/78, including the 14 new signal renders.

## CPU: measured on rpi53 before the merge

Two passes. The first drew the scene straight into the framebuffer and was
over budget at every floor the ruling allowed. The second draws the scene's
box off-screen and is in range at the String's own 500 ms.

### First pass: drawn straight into the framebuffer (over budget)

Kai could not show this cost. The String repaints the whole scene box with
anti-aliased glyphs at every step. On rpi53, LVGL renders `DIRECT` into the
DRM framebuffer, so each glyph's edge pixels blend against slow memory: the
sprint 030 lesson. So I asked the overseer, and the ruling (korg:5408 comment
5633) was to deploy the branch to rpi53 and measure before the merge.

**Method**: 045's. `utime + stime` of `kpidash.service` from `/proc`, at
100 Hz, over **120 s**, with the machine under test held on screen for the
whole window (`kpidash:cmd:lamps:period` set to 10 to reach it, then 600 to
hold it). I probed from kai, the deploy host, over ssh, with no second
process started. Today the footer has **6 status cards**, so the panel is
about 2424 px wide: a scene box of 2416 × 120 with roughly 1,500 glyphs.

The live scene was `string`, with `redraw_ms` 500, in every window.

| Build | On screen | Redraw | Window (UTC, 12-13) | Ticks | % of a core |
|---|---|---|---|---|---|
| `2107f03` | the-signal | 500 ms | 08:08:13–08:10:13 | 1622 | **13.5** |
| `2107f03` | Altair | 500 ms | 08:10:43–08:12:43 | 1266 | 10.55 |
| `a394729` | the-signal | 1000 ms (floor) | 08:13:46–08:15:46 | 1483 | **12.4** |
| `a394729` | PDP-8 | 500 ms | 08:16:19–08:18:19 | 1258 | 10.5 |
| `a394729` | the-signal | 1000 ms (floor) | 08:18:36–08:20:36 | 1566 | **13.05** |

- **The machines that already shipped read 10.5 % on the same builds**,
  inside 045's 10.7–11.6 % and close to the tape's 10.1 % in 053. That is
  the bar.
- **At the String's own 500 ms the-signal costs 3 points more** than the
  other machines (13.5 %).
- **At the 1000 ms floor it still costs 2 to 2.5 points more** (12.4 and
  13.05 %). Halving the redraws saved only about 1 point, so each redraw at
  this width costs roughly 1 % of a core, about 10 ms of Pi time. Some of
  the excess does not scale with the redraw rate at all.
- **The Engine's 250 ms** is not shown by the Act 1 scene. At about 1 point
  per redraw per second, it would cost roughly 4 points over the other
  machines at this width (about 14.5 %), so the floor would keep it at
  1000 ms in any case.
- Fewer cards make the scene box shorter, and the cost would shrink with it.
  6 cards is what the panel has today.

**Result: over budget at 1000 ms**, the slowest floor the ruling allows. As
the ruling directs, rpi53 is back on `main`'s build: I deployed `main`
itself (`86aa38f`, the same code as 053's `7183223`) at 08:22 UTC, because
`deploy.sh --rollback` would have restored only the previous binary,
`2107f03`. The period key was deleted at 08:21:55 UTC (`EXISTS` 0).

The lever left was (b): draw the scene's box into an LVGL layer in ordinary
RAM and copy it out opaque, so the glyphs blend in cached memory. I asked
whether to build it; Ken's answer was "Build off-screen now" (korg:5408
comment 5639), on this branch, in this leg. It is below.

### Second pass: the scene's box off-screen (in range)

**The design** (`5e781bb`):

- `sig_scene` names the scene box's clip in `lm_scene_t.offscreen`.
- The widget draws that clip's primitives into an `lv_canvas` over a
  static XRGB8888 buffer, after filling it with the card colour. The
  canvas is copied out opaque, so glyph edges blend in ordinary cached RAM.
  The draw callback skips those primitives in the framebuffer pass.
  `paint_scene` re-renders the canvas on a repaint, then invalidates the
  same dirty rectangles as before.
- **Memory**: one static buffer, `g_off_px`, 3792 × 120 × 4 =
  **1,820,160 bytes**. It is in BSS, allocated with the process and never
  freed or reallocated: 3792 px is the widest box the panel can have. At
  6 cards the box is 2416 × 120, so **1,159,680 bytes** are in use. Nothing
  else draws off-screen, and `render_lamp_panel` prints `off-screen 0x0`
  for the tape.
- Offline renders through the canvas are pixel-identical to the direct
  renders. `test_signal` now checks that the off-screen clip is the scene
  box.
- The floor went back to **250 ms**, so the String is drawn at its own
  500 ms.

**The geometry needed care.** Six held-update cards (`kdash:update:*:held`,
Ken's tailscale 1.106.5 hold, korg:5226, no TTL) appeared in the footer at
05:10 local on 12-13, between the first pass and this one. That made 12
cards and a panel about 1060 px wide. My first run of the second pass was at
that width (the-signal 10.35 %, Altair 10.63 %, tape 11.13 %) and **is not
comparable**, so it is not counted. Those keys are another system's data, so
I did not delete them. Instead I re-measured on a **measurement-only build**
(never committed): `redis_poll_update` returned before reading, so the
footer had its 6 cards again, with no Redis change. The captures confirm 6
cards, the full-width panel, and the machine on screen in every window.

Same method, same 120 s windows, `5e781bb` plus that patch, 6 cards, live
scene `string` at `redraw_ms` 500:

| Build | On screen | Redraw | Window (UTC, 12-13) | Ticks | % of a core |
|---|---|---|---|---|---|
| `5e781bb`+m | Altair | 500 ms | 22:15:58–22:17:58 | 1164 | 9.70 |
| `5e781bb`+m | tape | 1000 ms | 22:18:17–22:20:17 | 1243 | 10.36 |
| `5e781bb`+m | the-signal | 500 ms (feed) | 22:20:26–22:22:26 | 1364 | **11.37** |
| `5e781bb`+m+250 | the-signal | 250 ms (forced) | 22:23:25–22:25:25 | 1364 | **11.37** |

- **the-signal at the feed's 500 ms: 11.37 %**, inside 045's 10.7–11.6 %.
  It is 1.7 points over the Altair in the same run, against 3 points before.
  Direct drawing cost 13.5 % at this width.
- **The tape and the Altair are not slower.** The shared drawing code
  changed (the glow pass, WI 5419, and the off-screen skip), and they read
  10.36 % and 9.70 %, against 053's 10.1 % for the tape and the first
  pass's 10.55 % for the Altair. The tape count went 4371 → 4403 while it
  was held.
- **250 ms, measured, not extrapolated.** A second measurement-only patch
  forced `sig_step_ms()` to 250, so the String stepped twice as often.
  It read exactly the same 1364 ticks. **That is unexplained, so treat the
  250 figure as weak.** Twice the steps should mean about twice the scene
  builds, diffs and canvas repaints. I did not confirm that the patched
  build really stepped at 250 on the panel (no repaint counter), so it may
  simply not have.
- **The final floor is 250 ms.** The firm evidence is that the String's
  500 ms is in range, and a 500 floor would serve it equally well. I chose
  250 because it draws the Engine's 250 ms as asked. Its measurement read in
  range, but it is the weak one above. If the Engine act shows otherwise on
  rpi53, raising `SIG_REDRAW_MIN_MS` to 500 is a one-line change.
  1000 ms was a stopgap for the direct-draw cost and is not needed.

**rpi53 is back on `main`.** After the runs I restored the tree and
deployed `main` itself, `86aa38f`, which self-reports at 22:27 UTC. The
period key was deleted (`EXISTS` 0). the-signal's server on kubsdb was not
touched, and no Redis configuration changed.

## Verified live on the branch build

- **The panel takes its turn**: it came on 4th in the rotation, after the
  tape, with the period at 10 s. Capture `wi5405-live-signal-6cards.png` is
  on WI 5405: "THE STRING", "1 DECISION WAITING" with the diamond,
  "FINISHES IN 126 days", note and log. It matches the mock-up's wide row.
- **WI 5419 on rpi53**: the one-tape machine's curved edges, lit live, are
  continuous at every joint, q0→q1 (`img-152d`, zoom `img-152f`) and q1→q0
  (`img-152e`).
- **The tape count still advances**: 265 → 267 and 267 → 268 in its turns,
  and 271 → 272 while held. It was 280 at the end, untouched by this slice.

## Repaired in passing

None. (`CLAUDE.md` and the justfile list `check-release`'s sources by hand;
both name `sigpanel.c` now, which is this sprint's own upkeep, not a repair.)

## Follow-ups

None filed by this leg. The CPU question is settled by the second pass.
These were checked live on the branch build:

- the panel taking its turn;
- the mock-up look at today's card count, with captures on WI 5405;
- CPU with the panel on screen, at 6 cards, against the Altair and the tape;
- the one-tape count still advancing;
- WI 5419's lit curve, with a capture on WI 5419.

## Deployed

- **What and where**: `main` at `b98ae22` (squash of PR #58), deployed to
  rpi53 with `scripts/deploy.sh` at about 22:30 UTC on 2026-12-13. It
  reported `service active (NRestarts=0)`, and the running dashboard
  self-reports `b98ae22 (2026-12-13)`. The cross-link printed no warnings.
- **Verified live, from main's build**, per the overseer's clearance
  (korg:5408 comment 5640):
  - **the-signal takes its turn**: it came on 4th, after the tape, with the
    period key at 10 s. The String moved between two captures 2 minutes
    apart. Captures are on WI 5405: `img-1535` (full screen) and `img-1536`
    (tape and signal strips).
  - **CPU at today's live width**: **12 footer cards** (the six held-update
    cards of korg:5226 stand), so the box is about 1048 × 120. Live scene
    `string` at `redraw_ms` 500. Window 22:31:01–22:33:01 UTC, **1271
    ticks, 10.59 % of a core**. That sits with the branch figure at the
    same width (10.35 %), and under the 6-card figure (11.37 %).
  - **The tape count still advances**: 4406 → 4412 while the tape was held.
  - **The period key was deleted** at 22:33:04 UTC (`EXISTS` 0).
- Unchanged: no Redis configuration change, the held-update keys untouched,
  the-signal's server on kubsdb not stopped. The live stale proof is still
  Ken's call.
