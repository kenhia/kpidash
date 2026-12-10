# 052 — Calendar card: a range as one stair-step border

Proposal korg:5245 covers WI 5242. It is slice 3 of program korg:5246
(calendar vacation border), and ran as karc leg
`kpidash-57a1c5` on kai under an overseer, on branch
`052-calendar-range-border`. The spec is Ken's 2026-12-09 mockup (img-1480 on
WI 5242): the December 2026 card with one green outline hand-drawn around
22–26 and 27–31.

## Goal

Draw each `vacation` range from `kdash:calendar` as one connected outline
around its days in the visible month: in the gutters, clipped to the month,
stepping across week rows as in the mockup, and never hiding the special-day
ring, today's fill or a holiday's colour.

## Premise check

- **Holds.** Slice 1 (korg:5243, kdashdata sprint 034, `32f674a`) shipped the
  `ranges` addendum, `kdash_calendar_range()` and the kind mappers, and
  `sizeof(kdash_calendar_t)` is 22,464 bytes, as the overseer's comment 5443
  says. The card had no range drawing.
- kpidash is not in the cross-project-planning routing table.
- Preflight was clean; the karc lock is the leg's own.

## Decisions

- **Submodule** to kdashdata `5a36982` (main: `32f674a` plus its docs
  commit).
- **Model in `calstate.c`, pure.** `cal_view` gives each range touching the
  month a day mask (`cal_range_t {kind, mask}`, up to 16, in the feed's
  order). It walks the days and asks `kdash_calendar_range()` per date. The
  returned pointer identifies the range, so a date inside two ranges lands in
  both masks, and **overlapping ranges outline separately**, as the overseer
  ruled. The mask is the clip: only days of this month can be in it.
- **Gated like the tags.** No ranges while the window does not cover today.
  This is CD-30's "the old record is not believed" applied consistently. The
  helper itself is not window-gated, but a stale record should not decorate
  the grid any more than it tags it.
- **Geometry: `cal_range_edges()`**, edge-based, the approach WI 5242
  suggested. A side is drawn wherever exactly one of the two cells across a
  grid line is in the range. Collinear unit sides are merged into runs. Last
  day of a week and first of the next are not side by side: a Sat→Sun range
  is two squares. Out of the grid counts as out of range, so a range on the
  Sunday column gets its left side.
- **Drawing.** Each run is an opaque rect 4 px wide, centred in the 6 px
  gutter (px 1..4). It is stretched over the gutter crossings at both ends,
  so runs meet in **square corners** (the leg's call: the mockup's corners
  are square, and a rounded outer corner would not match the notches). The
  outline is drawn **before** the cells. A special day's ring (2 px into the
  gutter), today's fill and a holiday number all paint over it, so it cannot
  hide any of them by construction. Opaque only, so no Pi render cost class
  from sprint 030.
- **Colour** `WS_COLOR_GREEN` (Mocha Green, `#A6E3A1`), the palette's green,
  mapped from kind `vacation`. It is paler than the mockup's hand-drawn green.
  The WI said to take it from the palette, so that is what it does. A kind the
  card does not know is not drawn; the parser already drops unknown kinds
  (slice 1's rule).
- No coming-up entry, and a range is not `off`. That is as specified, and
  tested.

## What shipped

- `src/calstate.{h,c}`: `cal_range_t`, `cal_view_t.nranges/range[]`,
  `cal_edge_t`, `CAL_EDGES_MAX`, `cal_range_edges()`.
- `src/widgets/calendar_card.c`: `RANGE_W`, `range_color()`,
  `range_line()`, `draw_ranges()`, called from `draw_grid` before the cells.
- `tests/test_calstate.c`: `test_range_geometry` covers a single day, one
  week, Dec 22–31 (the mockup), three rows, Sun–Sat, the whole month, clips
  at start and end, January's 1st, Sat→Sun as two squares, empty mask, bad
  input and the cap. `test_range_view` covers December clipped at the end,
  January 1st from a range that began before the window, a month the range
  misses, a range past both ends, overlap kept separate, unknown kind, no
  `ranges`, and the stale window. The schema test now accepts "range skipped
  or truncated" as a reader's answer to kdashdata 034's new range
  counterexamples, which it had failed on with six assertions after the
  bump.
- `tests/render_calendar.c`: states `vacation` (Wed 2026-12-09 19:50) and
  `vacjan` (Fri 2027-01-01 09:00, window `from` rolled to the 1st). Both fail
  if no outline green is drawn. Registered as ctests
  `render_calendar_vacation` / `render_calendar_vacjan`. The gap check before
  the grid now ends at x 475, where a Sunday-column outline begins, not 480.
- Docs: ARCHITECTURE.md (the card's Ranges bullet, the render-state count) and
  CLIENT-PROTOCOL.md §8j (`ranges` on the feed, the card's behaviour).

## Renders

Both are 1264 × 628, attached to korg:5245: **vacation** img-1486 and
**vacjan** img-1487 (re-rendered after the fixture repair; 1482/1483 deleted).

- **vacation** matches the mockup's shape by eye: 22–26 Tue–Sat on one row,
  27–31 Sun–Thu on the next, one outline with the notch top-left (above
  27–28, left of 22) and bottom-right (under 25–26, right of 31). The 25th
  keeps its rose number. The 8th's and 10th's rings and the 9th's fill are
  untouched.
- **vacjan**: January 2027 starts Friday, and the 1st is outlined alone. It
  keeps today's blue fill inside the green.

## Gate

- `just check`: green (rc 0).
- `just check-warnings-full`: whole tree at `-O3 -Werror`, clean. Its ctest
  run of `render_calendar_*`: 3/3 pass.

## Repaired in passing

- `test_calstate`'s schema check failed 6 assertions as soon as kdashdata
  034's range counterexamples arrived with the bump (each is a record whose
  bad range is skipped, not rejected). It now accepts a skipped or truncated
  range as the answer. The fix was mechanical and the gate proves it.

- **Personal names and dates in a public repo** (overseer finding on
  `94566c1`; house rule from korg WI 4664: real names and dates live in
  korg's database, while tests and fixtures use made-up ones). This sprint's
  DEC fixture had carried two real birthdays from the live card. Those are now
  "Example birthday" and "Another birthday" on the same dates, so the layout
  still matches the mockup. The range is no longer attributed to a person in
  the render comment, `test_calstate.c` or CLIENT-PROTOCOL.md. The same rule
  repaired two pre-existing fixtures, both on 11-27. In `render_calendar.c`,
  NOV's real birthday is now "Example birthday", with the short label
  "Example". In `test_calstate.c`, NOV's real birthday and its two assertions
  are now "Example birthday". The gate proves the assertions, and
  the re-rendered images replaced the earlier attachments. The current copies
  of the two historical design records,
  `sprints/planning/calendar-mockups.html` and
  `sprints/040-calendar-card.md`, were cleaned the same way on the overseer's
  ruling. **Git history was not rewritten.** That is Ken's call, and the
  overseer raised it with him. A tree-wide grep for the old names is now
  empty.

## Left for the ship turn

- Deploy (`scripts/deploy.sh`), read the linker output by eye, and do a live
  `krpidss` capture of the December card once the overseer has seeded the
  range (after korg:5244 ships).
- The live 2027-01-01 panel is the program's soak, kpidash WI 5247. It is
  held by the overseer.

## Deployed

- **What:** `854aa78` (PR #56, squash of `94566c1`, `73ff096`, `e116e60`).
- **Where and when:** rpi53, 2026-12-09 ~20:16 PST, via `scripts/deploy.sh` from
  merged `main` on kai. There is no `.sprint-deploy`; the overseer's
  clearance (comment 5448) asked for this deploy explicitly.
- **Deploy script output:** cross-build clean, with no compiler or linker
  warnings in the log (read by eye). `service active (NRestarts=0)`, and the
  dashboard reports version `854aa78 (2026-12-10)`.
- **Verified live:** a `krpidss` capture of the whole panel (img-148b) and
  the calendar card cropped (img-148c), both on korg:5245. The card is
  unchanged and healthy with no `ranges` on the live feed yet: December 2026
  grid, today's fill on the 9th, rings on the 8th and 10th, the 25th's
  holiday colour, and no outline. That is as expected: the range is seeded
  through korg after korg:5244 ships. The rpidash tile also reads `854aa78`.
- **Not yet verified:** the live outline. The overseer seeds the range and
  takes the capture with the border. The live 2027-01-01 panel is soak
  WI 5247.
