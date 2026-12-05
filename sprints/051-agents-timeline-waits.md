# 051 — Waits inside Agents Timeline bars

Proposal korg:5053 covers WI 5050. It is slice 5 of program korg:5204 (the
2026-12-05 low-hanging-fruit run). It ran as a karc leg (`kpidash-44a821`) on
kai under an overseer, on branch `051-agents-timeline-waits`. Ken's decisions
are comment 5108 on WI 5050. The overseer's brief is comment 5373 on the
proposal.

## Goal

A long bar on the Agents card cannot tell a session that worked from one
that sat for hours. On 2026-11-24/25 the Kwebi overseer drew one solid bar
from 21:00 to 09:10 for about 40 minutes of work. Its leg's lifetime bridged
the night, and the leg was idle too. Ken asked for the waits to be drawn
differently: a dimmed background in the detail area, and a run shifted toward
black in the 24-hour strip.

## Premise check

- **Holds.** CD-31 v1 had no sub-segments, and ksitrep's `build` bridged
  gaps with leg lifetimes and threw them away. Both were as WI 5050 measured.
- **korg:4950 has shipped** (sprints 049 here, 029/030 in kdashdata), and
  this sprint builds on it, as the curator comment says.
- kpidash is not in the cross-project-planning routing table.
- Preflight was clean in all three repos, and all three karc locks are the
  leg's own.

## Three repos, in order

1. **kdashdata sprint 033** (kenhia/kdashdata#34, `fb2ed02`). The CD-31
   addendum adds optional `waits: [[start, end], …]` on each bar: at least
   30 min each, inside the bar, sorted, at most 8 with the newest kept.
   libkdash reads them into `kdash_agent_bar_t.waits`, and a bad pair is
   skipped and counted, never the bar. `kdash_agents_t` grew from 21 KB to
   34 KB. libkdash's VALUE_MAX doubled to 128 KB because the full-cap record
   is now about 85 KB. `jsonschema_mini` learned `minItems`.
2. **ksitrep sprint 012** (kenhia/ksitrep#12). Rule 7: each bar's waits are
   the stretches of at least `WAIT_MIN_S` (30 min, its own constant so 60
   is a one-line change) where neither the session's working spans nor any
   leg's **working spans** ran. Rule 3b's reach counts. A `waiting` bar's
   trailing stretch does not, because that stretch is the yellow. A test pins
   the Kwebi night: one bar 21:00–09:10 with a wait 21:31–08:15.
3. **kpidash, this sprint.** The `lib/kdashdata` pin moves to `fb2ed02`.
   agstate carries waits as x ranges on detail bars and on strip bars, and
   the card draws them.

## Decisions

- **One look in both views: the bar's own colours, half way to black**
  (`WAIT_KEEP` 0.5 in `agents_card.c`). Ken's strip ask was "shifted
  noticeably toward black", 45–50 %. In the detail area his words were
  "dimmed background, perhaps the existing dimmed host colour", but that is
  already the fill of a finished bar and of an overseer, which is exactly the
  Kwebi case, so it would not show there. Darkening the fill and the top and
  bottom border does show, on every fill: a finished bar goes nearly to the
  backdrop, a solid working bar goes brown or navy, and a yellow bar goes dark
  yellow. The render is `sprints/planning/agents-waits-051.png`. It is one
  constant if Ken wants it lighter or heavier.
- **The wait stays inside the rounded ends** (`BAR_R` in the detail area,
  `LANE_R` in the strip). A wait clipped to a window edge that leaves less
  than 2 px (`AG_WAIT_MIN_PX`) is not drawn.
- **No legend item.** The legend already runs to about 10 px short of the now
  line (sprint 049), and a darker run of a bar reads without one. The brief
  allowed this ("only if it fits without crowding").
- **The yellow tail is not a wait.** This is ksitrep's rule, so the card has
  nothing to decide. Raised with the overseer, because it is the one place
  the rule is narrower than "any long stretch with no work".
- **No 60-min move.** The live dry run (below) found nothing noisy at 30.

## What shipped

- `src/agstate.{h,c}`: `ag_span_t`, `nwaits` / `waits` on `ag_bar_t` and
  `ag_strip_t`, and `wait_spans()`.
- `src/widgets/agents_card.c`: `darken()`, waits in `draw_bar` and
  `draw_strip`.
- `src/redis.c`: the parser-drop log line counts skipped or truncated waits.
- Tests:
  - `test_agstate` has a new `test_waits`. It checks the Kwebi night in the
    strip and the detail area to the pixel, a continuously working session
    with none, a wait that has left the detail window, a wait clipped by the
    strip's left edge, and a yellow bar's waits.
  - The schema test holds the addendum's reader rule: a waits counterexample
    keeps its bar and counts the skipped pairs.
  - `render_agents waits` is a new state, and also a test (`render_agents_waits`).
- Docs: CLIENT-PROTOCOL §8k, ARCHITECTURE item 17.

Gates: `just check` green, `just check-warnings-full` (the whole tree, `-O3
-Werror`) green, and the five `render_agents_*` tests green.

## Live dry run

ksitrep's new builder ran against a backup of kai's live store (ksitrep
`publish --dry-run`, 2026-12-05 ~14:45 PST, from kai). It returned 25 bars
and **no waits**, which is correct. The one long bar, codex-cleo from 17:52
to 20:02, has no gap of 30 min or more: its widest is 19:35–19:52. Today's
24 hours hold no Kwebi-style night. The live "dimmed" half of the acceptance
therefore depends on a bar acquiring a wait after the deploy. That is
plausible within the day: this program's own overseer bar will acquire one
once its legs sit 30 min or more waiting for clearance. Until then, the live
check can only show the other half: continuous sessions draw no wait.

## Cross-repo changes made

- **kdashdata 033**: kenhia/kdashdata#34, open. Its gate is green. It merges
  on the ship turn before this PR, and the pin then moves to the merge
  commit.
- **ksitrep 012**: kenhia/ksitrep#12, open. Its gate is green. It merges on
  the ship turn and then runs `just publish` from `main`. Installing on kai
  is k-homelab's job: bump `ksitrep_version` in `manifests/common.yml`, then
  `bin/apply kai ksitrep` (and kubs0, for the hook). k-homelab is held by
  this program's k-homelab leg (korg:5202), so that line is a relay.

## Repaired in passing

- ARCHITECTURE's tree said `render_agents` had "9 states". It had 10 before
  this sprint and has 11 now, and the tree says so.

## Deployed

2026-12-05, karc ship turn, on the overseer's clearance (korg:5053 comment
5388), in this order:

1. **kdashdata#34** squash-merged as `4385a7f`, and kai's checkout pulled.
   Publish and deploy were skipped on the overseer's ruling. The `kdash-pub`
   artifact version is computed from `publishers/rust/**`, which this sprint
   did not touch, so `0.1.0-6381ec3` was already current.
2. **kpidash pin** moved to `4385a7f` in `244aa92`. Its tree is identical to
   the gated `fb2ed02`, and `just check` passed again.
3. **ksitrep#12** squash-merged as `ae17038`. `just publish` published
   `0.1.0-ae17038` and moved `latest` to it.
4. **k-homelab `2bd350c`** (Branch A, ruling 6). It took two checks: the
   first found leg k-homelab-1aaf2c still holding the lock, and the second,
   after that leg shipped, found the lock free and the checkout clean on
   `main`.
   - `ksitrep_version` moved from `0.1.0-539d12b` to `0.1.0-ae17038`, with
     changelog entries for kai and kubs0.
   - Comparing the store's `SHA256SUMS`, only the binary differs.
   - `bin/apply kai ksitrep` returned `changed` and restarted the daemon,
     which now reports `0.1.0 (ae17038 2026-12-05)`. `bin/apply kubs0
     ksitrep` returned `ok`. Both `bin/audit` runs report ksitrep ok.
   - The k-homelab gate passed (458 tests). The commit was pushed, and the
     checkout reads `## main...origin/main`.
5. **kpidash#55** squash-merged as `b55c945`. `scripts/deploy.sh`
   cross-built it and rpi53 reports `b55c945 (2026-12-05)`. The service is
   active with NRestarts=0.
   - The Pi link was rebuilt with no warnings.
   - The journal showed no agents errors.
6. **Live checks.** Both were run from kai, at 14:50 PST.
   - **(a)** The `krpidss` crop, `sprints/planning/agents-waits-051-live.png`,
     shows the running ktower, kvllm, kfdc and kpidash sessions and the
     k-homelab leg (which had just shipped). None of them has a darkened
     stretch, in the detail area or in the strip.
   - **(b)** The merged ksitrep was run as `publish --dry-run` against a
     fresh backup of the live store. It gave 26 bars and 0 waits, which is
     correct, because no bar in the window holds a gap of 30 min or more.
     Rendering that record through the shipped widget gave the same card.
     Per ruling 1, the dimmed half is shown by the `waits` render
     (`sprints/planning/agents-waits-051.png`). The first real gap of 30 min
     or more will show itself on the panel.
