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

Status: awaiting Ken's approval.
