# KPI Dashboard — Architecture

## Overview

A fullscreen dashboard running on a Raspberry Pi 5 that displays real-time
status for multiple client machines. Clients write telemetry, health pings
and card feeds (network, NAS, services) to a local Redis instance. The dashboard
polls Redis every second and renders a live multi-widget display via
LVGL/DRM/KMS with no mouse or keyboard interaction.

## Goals

- **Redis as message bus**: decouples dashboard from clients; clients can be
  written in any language.
- **Multi-tenant**: up to 32 client machines tracked, 30 of them on screen at
  once (sprint 029).
- **AI-native**: an MCP server exposes `start_activity`/`end_activity` tools
  so AI agents can self-report their work on the dashboard.
- **Extensible**: new widgets and metrics are added by extending the Redis
  schema without changing the client wire format.

## Hardware / Environment

| Item | Detail |
|------|--------|
| Board | Raspberry Pi 5 |
| OS | Debian 13 (Trixie), kernel 6.6 |
| Display | HDMI-A-1, 3840×2160 @ 30 Hz |
| Graphics | DRM/KMS via `vc4-kms-v3d` overlay |
| DRI device | `/dev/dri/card1` (default, `KPIDASH_DRM_DEV` overrides) |
| Message bus | Redis 7.x, localhost, default port 6379 |

## Technology Choices

| Component | Choice | Rationale |
|-----------|--------|-----------|
| Dashboard language | C (C11) | LVGL is C-native; direct DRM access without a runtime |
| UI toolkit | LVGL 9.2.2 | Lightweight, embedded-friendly, excellent Pi support |
| Display backend | LVGL `lv_linux_drm` driver | Direct DRM/KMS, no X11/Wayland needed |
| Threading | **None** — `LV_USE_OS = LV_OS_NONE` | The process is single-threaded: the Redis poll and every draw task run on the one LVGL thread. Sprint 018 (WI #1798) removed LVGL's render thread, which was costing a futex round-trip per draw task — ~1.1 cores down to ~0.4. Anything slow added to the poll stalls rendering directly |
| Message bus | Redis 7.x | TTL-based expiry = implicit offline detection; atomic writes; cross-platform clients |
| JSON parsing (C) | cJSON | Tiny, single-file C lib; no dynamic allocation surprises |
| Redis client (C) | hiredis 1.2.0 | Official C client; `find_package(hiredis)` on Debian Trixie |
| Shared feed logic | libkdash (`kdash_core`) | kdashdata's pure-logic half — shared payload/threshold rules across the dashboards. Sprint 018 links it for the apartment-temperature band classifier. The I/O shell (`kdash`) is deliberately NOT linked: kpidash keeps its own hiredis layer |
| Client language | Python 3.13+ | psutil, nvidia-ml-py (`import pynvml`) available on all platforms |
| Client Redis | redis-py 5+ | Official Python client with pipeline support |
| MCP server | Python + `mcp>=1` | FastMCP for tool registration; stdio transport |
| Build system | CMake 3.22+ | LVGL ships CMakeLists; standard for C projects |
| Cross-compile | aarch64 GCC toolchain | x86_64 host → Pi 5 target |

## High-Level Component Diagram

```
┌──────────────────────────────────────────────────────────────┐
│                     Raspberry Pi 5                           │
│                                                              │
│  ┌────────────────────────────────────────────────────────┐  │
│  │                   kpidash (C binary)                   │  │
│  │                                                        │  │
│  │  ┌───────────┐  1s timer  ┌────────────────────────┐  │  │
│  │  │ main.c    │──────────>│ redis.c (poll cycle)    │  │  │
│  │  │ LVGL loop │           │  SMEMBERS / GET / HGETALL │  │  │
│  │  └───────────┘           └──────────┬─────────────┘  │  │
│  │                                     │                 │  │
│  │  ┌──────────────────────────────────▼──────────────┐  │  │
│  │  │ registry.c (in-memory client state)             │  │  │
│  │  └──────────────────────────────────┬──────────────┘  │  │
│  │                                     │                 │  │
│  │  ┌──────────────────────────────────▼──────────────┐  │  │
│  │  │ ui.c + widgets/ (LVGL screen composition)       │  │  │
│  │  │  host_columns · net_card · nas_card             │  │  │
│  │  │  service_card · status_bar · dev_grid           │  │  │
│  │  │  dev_textsize · redis_error_overlay             │  │  │
│  │  └──────────────────────────────────┬──────────────┘  │  │
│  │                                     │                 │  │
│  └─────────────────────────────────────┼─────────────────┘  │
│                                        │                     │
│                              ┌─────────▼─────────┐          │
│                              │  DRM/KMS display  │          │
│                              │  (fullscreen)     │          │
│                              └───────────────────┘          │
│                                                              │
│  ┌────────────────────────────┐                              │
│  │     Redis 7.x (localhost)  │                              │
│  └────────────────────────────┘                              │
└──────────────────────────────────────────────────────────────┘
             ▲ Redis writes (health/telemetry/activity/repos)
             │
┌────────────┴──────────────────────────────────────────────┐
│              Remote machines (Linux or Windows)           │
│                                                           │
│  ┌───────────────────────────────────────────────────┐    │
│  │  kpidash-client (Python daemon)                   │    │
│  │  • write_health()   every ~3 s (EX 5)            │    │
│  │  • write_telemetry() every ~5 s (EX 15)          │    │
│  │  CLI: status ack, log-path, net, service-status,  │    │
│  │       daemon start|stop                           │    │
│  └───────────────────────────────────────────────────┘    │
└───────────────────────────────────────────────────────────┘
```

## Data Flow

1. **Health**: client writes `kpidash:client:{h}:health` (JSON, EX 5 s).
   Dashboard SMEMBERS the registry set then GETs each health key. Key
   absence = TTL expired = client offline. Since sprint 035 (WI #4592) a
   column is held on the host's `last_seen_ts`: for the first 30 s nothing on
   screen changes, then it turns red in place and reads `NO DATA <age>`, and
   after 5 min a host that declared itself intermittent gives up its slot (an
   always-on host stays red). Since sprint 022 a member only gets a slot
   once it has actually published — the set is append-only, so membership
   alone proves nothing — but once admitted it keeps its slot, which is what
   makes the red border an outage report rather than a host quietly
   disappearing. The admitted set is persisted to
   `/var/lib/kpidash/admitted` (`KPIDASH_STATE_FILE`) and loaded at startup,
   so the admission outlives the process and a host that is down across a
   restart still shows red rather than vanishing. Dashboard-local state, not
   part of the Redis contract. See CLIENT-PROTOCOL §1.
2. **Telemetry**: client writes `kpidash:client:{h}:telemetry` (JSON, EX 15 s)
   with CPU, RAM, GPU, disk data. Dashboard parses it into the registry and,
   while the key is present, records CPU average, busiest core and GPU
   compute into a 10-minute in-memory ring per host (`hosthist.c`, sprint
   029) for the host columns' sparklines.
3. **Dev Telemetry**: client writes `kpidash:client:{h}:dev_telemetry` (JSON,
   EX 5 s) at 1 s intervals with GPU compute, CPU avg/top, VRAM, RAM. The
   dashboard reads none of it since sprint 033: the per-host dev graphs went in
   032, and the NAS card's activity chart, the last reader, in 033. kdeskdash
   still reads it, so the producer stays.
4. **Activities, repo status, Fortune**: removed in sprint 032; see
   [Removed widgets](#removed-widgets). The dashboard reads none of their keys.
6a. **Network health** (sprint 024): each Linux client writes
   `kdash:net:{host}` (kdashdata CD-27) every ~5 s, EX 15; the dashboard MGETs
   the configured hosts each poll into `netstate.c` (pure model) and draws
   `widgets/net_card.c` in row 1, columns 1-2. The same MGET
   reads each host's `kdash:net:ack:{host}` (sprint 027), which the panel
   applies to clear a reviewed warning; hosts that have ever published are
   persisted as the `[net]` section of the admitted-hosts file, so they read
   STALE rather than no feed after a restart. A failed Internet probe is
   drawn only after 3 consecutive failed records from that host (sprint 035,
   WI #4542): one lost echo is noise. See CLIENT-PROTOCOL.md §8d.
7. **Status**: dashboard pushes warning/error messages to
   `kpidash:status:current`. Client CLIs read and acknowledge via
   `kpidash:status:ack:{id}`.
8. **Dev Commands**: `kpidash:cmd:grid` and `kpidash:cmd:textsize` control
   developer overlay widgets. Set via redis-cli
   with 300 s TTL. Auto-expire disables the overlay.
   `kpidash:cmd:lamps:period` (no TTL, sprint 045) sets how long each
   lamp-panel machine stays on screen; see CLIENT-PROTOCOL.md §9.7. The
   dashboard also keeps the one-tape machine's count in
   `kpidash:lamps:tape:count` (sprint 053, §9.8), the one key it both writes
   and reads. the-signal's panel (sprint 054) reads `kdash:signal:panel`
   (§8l).
9. **Screenshot**: `kpidash:screenshot` (consumed via GETDEL) triggers an
   in-process `lv_snapshot_take` → BMP at `/tmp/kpidash-shot.bmp`. Use the
   `krpidss` CLI to fetch a PNG remotely (sprint 011).
10. **Host staleness**: the fleet deployers write `kdash:stale:{host}:{deployer}`
    (JSON, **no TTL**) when they skip an unreachable host, and `DEL` it after a
    verified sync. Dashboard SCANs `kdash:stale:*` in the same cycle as the
    services scan and renders one footer card per stale host. Like `kdash:net`
    and `kdash:update`, it is registered in kdashdata (CD-18) and shared with
    other consumers rather than owned here (sprint 017).
11. **Update issues**: k-homelab's apt runner writes `kdash:update:{host}:{kind}`
    (JSON, **no TTL**, presence-owned like staleness) when a run needs Ken — a
    held package, a pending reboot, a stopped ring. Dashboard SCANs
    `kdash:update:*` in the same cycle and renders one footer card per host,
    after the staleness cards, with each payload's `issue` line as the body.
    rpi53 is included. See CLIENT-PROTOCOL.md §8e (sprint 028).
12. **NAS big panel**: kpidash-client on gratch projects gratch-ui's collector
    file into `kdash:nas:gratch` (EX 15, kdashdata v1). Dashboard GETs it each
    poll into `nasstate.c` (pure model) and, once it has published, draws
    `widgets/nas_card.c` in row 1, columns 3-4 — a state headline, pool
    and root bars, eight disk tiles labelled by use (sprint 033, "A · Rail"
    in mauve). See CLIENT-PROTOCOL.md §8f (sprint 028).
13. **Weather filler**: kweather on kai writes `kdash:weather:home` about every
    10 minutes (kdashdata v1, **no TTL**, ts-owned). Dashboard GETs it each
    poll into `wxstate.c` (pure model; an unchanged value is one strcmp) and
    draws `widgets/weather_card.c` in the host row's spare columns. Read only:
    kweather owns the key. See CLIENT-PROTOCOL.md §8g (sprint 034).
14. **Usage card**: Claude Code's statusline and oauth poll write
    `claude:limits` (a HASH, no TTL, several writers) from every host that
    runs it, and kdeskdash's `codex-pub.sh` on kai writes `codex:limits`
    (sprint 049). Dashboard HGETALLs both each poll into `limstate.c`
    (libkdash's parsers and staleness, plus the card's own pace, bands and
    strings) and, once either has published, draws `widgets/limits_card.c`
    in row 1, column 0: three rings, Claude 7 day, Fable and Codex 7 day.
    Read only. See CLIENT-PROTOCOL.md §8h (sprints 037, 049).
15. **korg + klams card**: korg's `bin/korg-pulse` on kai writes
    `kdash:korg:pulse` every 5 min, and klams-monitor on kubs0 writes
    `kdash:klams:status` every 60 s (kdashdata CD-28: one JSON document each,
    ts-owned, cadence-declared, no TTL). Dashboard GETs both each poll into
    `kkstate.c` (libkdash's parsers and cadence staleness, plus the card's
    debounce, scanner verdict and 30-day line) and draws
    `widgets/korg_klams_card.c` in row 1, column 5. Read only. See
    CLIENT-PROTOCOL.md §8i (sprint 038).
16. **Time and calendar card**: korg's publisher on kai writes
    `kdash:calendar` hourly and on every change to the tagged-days list
    (kdashdata CD-30: one JSON document, ts-owned, no TTL, concrete
    America/Los_Angeles dates). Dashboard GETs it each poll into `calstate.c`
    (libkdash's parser and window, plus the month grid, cell flags and
    coming-up list) and draws `widgets/calendar_card.c` in row 2, columns
    4-5. The clock and grid come from the panel's own local clock, so the
    card draws with no feed. Read only. See CLIENT-PROTOCOL.md §8j (sprint
    040).
17. **Agents card**: ksitrep's publisher writes `kdash:agents` (kdashdata
    CD-31: one JSON document, ts-owned, cadence-declared, no TTL): the last
    24 hours of agent sessions as bars. Dashboard GETs it each poll into
    `agstate.c` (libkdash's parser and bar-end rule, plus the 3-hour detail
    axis, where each name goes, the row packing with legs under their
    overseer, the grids, and the 24-hour day strip) and draws
    `widgets/agents_card.c` in row 2, columns 0-3 less one host column
    (sprint 047). A bar's `waits` (stretches with no work, sprint 051) draw
    darkened in both views. Read only. See CLIENT-PROTOCOL.md §8k (sprints
    041, 042, 051).
18. **Apt-temps widget**: apt-temps writes `kpidash:apttemps:{slug}` per
    enabled sensor. Dashboard SCANs `kpidash:apttemps:*` each poll into the
    apt-temps registry; `atstate.c` turns a snapshot into three fixed zones
    (Living, Kitchen, Bedroom) and a green-border flag for any other fresh
    slug, and `widgets/apt_temps_card.c` draws them in row 2 between the
    Agents and calendar cards: per zone the name, the temperature in bold 48
    ("72.4°F") and the humidity, each centred (sprint 048, WI #4870). Read only. See CLIENT-PROTOCOL.md §8b (WI
    #364; one widget since sprint 047, WI #4848).

## Source Structure

```
kpidash/
├── CMakeLists.txt              # CMake 3.22+, hiredis, cJSON, libdrm, LVGL, kdash_core
├── lv_conf.h                   # LVGL config; LV_USE_OS=LV_OS_NONE (single-threaded render)
├── lib/                        # git submodules
│   ├── lvgl/                   # LVGL 9.2.2 — needed by a Pi/native build only
│   └── kdashdata/              # libkdash; the GATE needs this one (registry.c calls it)
├── fonts/
│   ├── generate.sh             # lv_font_conv: Montserrat Bold 14-48px, 96px digits + colon, NF icons
│   ├── lv_font_custom.h        # Extern declarations for generated bold fonts
│   ├── lv_font_montserrat_bold_*.c  # Generated font sources (7 sizes + 96px digits)
│   └── ttf/                    # Source TTF files (Montserrat-Bold, SymbolsNerdFont)
├── src/
│   ├── main.c                  # Entry: config, LVGL init, DRM, poll timers
│   ├── config.{h,c}            # Environment variable parsing
│   ├── registry.{h,c}          # In-memory client state (mutex-protected)
│   ├── hosthist.{h,c}          # Per-host 10-min CPU/top-core/GPU ring (sprint 029)
│   ├── hostcols.{h,c}          # Host columns fill rule, order, attention (pure)
│   ├── wxstate.{h,c}           # Weather filler: parse, trust, space, scale (pure, sprint 034)
│   ├── limstate.{h,c}          # Usage card: Claude + Codex records, pace, bands, strings, carry (pure, 037/049)
│   ├── kkstate.{h,c}           # korg + klams card: debounce, scanners, 30-day line (pure, 038)
│   ├── calstate.{h,c}          # Time and calendar card: month grid, tags, coming up (pure, 040)
│   ├── agstate.{h,c}           # Agents card: 3 h detail, name placement, packing, day strip (pure, 041/042)
│   ├── atstate.{h,c}           # Apt-temps widget: three fixed zones, unknown-sensor flag (pure, 047)
│   ├── svclayout.{h,c}         # Service card: width per span, line fitting, redraw fingerprint (pure, 048)
│   ├── altair.{h,c}            # Altair lamp panel: 8080 subset, lamp on-times, layout, palette (pure, 044)
│   ├── pdp8.{h,c}              # PDP-8/I lamp panel: emulator, lamp sampling, layout, colours (pure, 045)
│   ├── lampmach.{h,c}          # The lamp panel's machine interface, adapters, scenes, rotation (pure, 045, 053)
│   ├── tape.{h,c}              # One-tape machine: transition table, count, layout, scene (pure, 053)
│   ├── sigpanel.{h,c}          # the-signal's panel: record, motion clock, words, scene (pure, 054)
│   ├── redis.{h,c}             # hiredis poll cycle + JSON parsing (cJSON)
│   ├── status.{h,c}            # In-memory status message FIFO queue
│   ├── ui.{h,c}                # Screen layout + redis error overlay
│   ├── layout.h                # Cell-based unit system constants and macros
│   ├── protocol.h              # Key macros, TTLs, capacity limits
│   └── widgets/
│       ├── common.h            # Shared color palette and font constants (WS_*)
│       ├── host_columns.{h,c}  # Row 0 host columns / compact tiles (sprint 029)
│       ├── net_card.{h,c}      # 10G network-health card (row 1, sprint 024)
│       ├── nas_card.{h,c}      # NAS big panel (row 1, sprint 028; restyled 033)
│       ├── weather_card.{h,c}  # Weather filler in the host row's spare columns (034)
│       ├── korg_klams_card.{h,c} # korg + klams, row 1 column 5 (038)
│       ├── limits_card.{h,c}   # Claude limits, row 1 column 0 (037)
│       ├── calendar_card.{h,c} # Time and calendar, row 2 columns 4-5 (040)
│       ├── agents_card.{h,c}   # Agents, last 3 hours + 24 h strip, row 2 columns 0-3 less one host column (041/042/047)
│       ├── service_card.{h,c}  # Service status card + host staleness card
│       ├── apt_temps_card.{h,c}# Apt-temps widget, three zones, row 2 beside Agents (047; footer cards until then)
│       ├── lamp_panel.{h,c}    # Lamp panel after the footer's status cards, one machine at a time (044, 045, 053)
│       ├── status_bar.{h,c}    # Bottom status bar (warning/error)
│       ├── dev_grid.{h,c}      # Pixel grid overlay (dev command)
│       └── dev_textsize.{h,c}  # Font size reference panel (dev command)
├── tests/                      # all ctest, no hardware unless noted
│   ├── test_config.c           # Config env var parsing
│   ├── test_redis_json.c       # cJSON parsing helpers
│   ├── test_layout.c           # Unit system macro arithmetic
│   ├── test_icon_registry.c    # Nerd-font glyph lookup
│   ├── test_apttemps_band.c    # Apt-temp band edges via libkdash (sprint 018)
│   ├── test_service_card.c     # Service state/colour, payload parsing incl. title/lines/span, freshness windows
│   ├── test_svclayout.c        # Service card geometry: span widths, line fitting, fingerprint (048)
│   ├── test_stale_card.c       # Host staleness feed reader (sprint 017)
│   ├── test_hosthist.c         # History ring: wrap, gaps, eviction (sprint 029)
│   ├── test_hostcols.c         # Fill-rule table, host order, attention levels
│   ├── test_nasstate.c         # NAS model against the kdash-nas schema (sprint 028)
│   ├── test_wxstate.c          # Weather model against the kdash-weather schema (034)
│   ├── test_limstate.c         # Claude limits model: pace, bands, strings, carry (037)
│   ├── test_kkstate.c          # korg + klams model against both schemas (038)
│   ├── test_calstate.c         # Calendar model: schema, full-cap record, midnight, DST (040)
│   ├── test_agstate.c          # Agents model: schema, packing, legs, names, strip, crowding (041/042)
│   ├── test_atstate.c          # Apt-temps model: zone order, missing/stale, unknown-sensor flag (047)
│   ├── test_altair.c           # Altair panel model: T-states, Kill the Bit, lamp on-times, layout (044)
│   ├── test_pdp8.c             # PDP-8 model: instructions, programs vs the mock-up, lamp time, layout (045)
│   ├── test_lampmach.c         # Machine interface (the Altair unchanged), palettes, rotation (045)
│   ├── test_tape.c             # One-tape machine, layout at every width, scene diff, count persistence (053)
│   ├── test_signal.c           # the-signal's panel: record, staleness, motion, words, vocabulary, capacity (054)
│   ├── test_widget_leak.c      # Widget leak regression (needs LVGL)
│   ├── render_host_columns.c   # Offline render of the host columns to BMP (tool)
│   ├── render_nas_card.c       # Offline render of the NAS card, four states (tool)
│   ├── render_weather.c        # Offline render of the weather filler, 4 states × 4 widths (tool)
│   ├── render_limits.c         # Offline render of the usage card, 9 states + gauge (tool)
│   ├── render_korg_klams.c     # Offline render of the korg + klams card, 6 states (tool)
│   ├── render_calendar.c       # Offline render of the time and calendar card, 10 states (tool)
│   ├── render_agents.c         # Offline render of the Agents card, 11 states + live (tool)
│   ├── render_apt_temps.c      # Offline render of the apt-temps widget, 6 states (tool + fit test)
│   ├── render_service_card.c   # Offline render of service cards with title/lines/span, 5 states (tool + fit test, 048)
│   └── render_lamp_panel.c     # Offline render of the lamp panel (any machine) after N status cards (tool + test)
├── clients/
│   └── kpidash-client/         # Python 3.13+ daemon + CLI (psutil, nvidia-ml-py)
├── scripts/
│   └── load_test.py            # 8-client concurrent write stress test
└── docs/
    ├── ARCHITECTURE.md         # This file
    ├── CLIENT-PROTOCOL.md      # Redis schema canonical reference
    └── HANDOFF-CROSSCOMPILE.md # Cross-compilation guide for Pi 5
```

## Widget Layout (3840×2160)

The layout uses a cell-based unit system defined in `src/layout.h`.
Each cell internalizes half the visual gap via `CELL_PAD` — adjacent
widget content has `4+4 = 8px` visual gap with no separate gap constant.

### Unit System Constants

| Constant | Value | Description |
|----------|-------|-------------|
| `SCR_W` | 3840 | Screen width |
| `SCR_H` | 2160 | Screen height |
| `UNIT_W` | 632 | Cell width (gap-inclusive) |
| `UNIT_H` | 628 | Cell height (gap-inclusive) |
| `CELL_PAD` | 4 | Per-side widget inset within cell |
| `PAD_TOP` | 0 | Top screen margin |
| `PAD_LEFT` | 24 | Left screen margin |
| `PAD_RIGHT` | 24 | Right screen margin |
| `FOOTER_H` | 276 | Footer height below 3 unit rows |
| `COLS` | 6 | Number of columns |
| `ROWS` | 3 | Number of unit-height rows |

### Macros

- `UNIT_W_N(n)` = `n × UNIT_W` (no gap correction needed)
- `UNIT_H_N(n)` = `n × UNIT_H`
- `ROW_Y(r)` = `PAD_TOP + r × UNIT_H`
- `COL_X(c)` = `PAD_LEFT + c × UNIT_W`

### Layout Arithmetic

```
Horizontal: PAD_LEFT + 6×UNIT_W + PAD_RIGHT = 24 + 3792 + 24 = 3840
Vertical:   PAD_TOP + 3×UNIT_H + FOOTER_H  = 0 + 1884 + 276 = 2160
Widget content (1×1): UNIT_W - 2×CELL_PAD = 624, UNIT_H - 2×CELL_PAD = 620
```

### Grid Layout

```
┌──────────────────────────────────────────────────────────────┐
│  Row 0: [ host columns (6×1) | weather in what they leave ]  │
├───────────────┬──────────────┬──────────────┬────────────────┤
│ Claude limits │  Row 1:      │  Row 1:      │  korg + klams  │
│ (1×1, 037)    │  10G card    │  NAS card    │  (1×1, 038)    │
│               │  (2×1)       │  (2×1)       │                │
├───────────────┴──────────────┴───────┬──────┼────────────────┤
│  Row 2: Agents, 3 h + day (041/042;   │ apt- │ time + calendar│
│  047: 4×1 less one host column)       │ temps│ (2×1, 040)     │
├───────────────────────────────────────┴──────┴────────────────┤
│  Footer (276px): service strip, lamp panel after it (044/5), │
│  status bar                                                  │
└──────────────────────────────────────────────────────────────┘
```

Row 1 reads usage (Claude limits until sprint 049), 10G, NAS, korg + klams (sprint 043, WI #4752;
until then the limits card was last and the 10G card first). Every row-1 card
has a fixed slot: the usage card is hidden until `claude:limits` or `codex:limits` has published
and the NAS card until `kdash:nas` has, but their slots stay reserved, so the
10G card never moves. Every other cell has a fixed slot too (sprints 037-041).

Row 2's columns 0-3 are split since sprint 047 (WI #4848, #4849): the Agents
card's cell is 2152 wide (`ROW2_AGENTS_W`, was 2528) and the apt-temps
widget's 376 (`ROW2_APT_W`, one host column: the host row's pitch is 375),
each with its own `CELL_PAD`, so the gap on either side of the widget is the
8 px every pair of cards has. `layout.h` holds the split and `test_layout`
asserts it ends at `COL_X(4)`.

## Removed widgets

Removed in sprint 032 (korg:4562), code and all. Everything below is
retrievable from the git tag **`last-with-dev-graphs-fortune`**
(`git checkout last-with-dev-graphs-fortune -- <paths>`).

| Widget | What it showed | Paths at the tag |
|---|---|---|
| Dev graphs | Per-host 2×1 time-series chart of CPU avg/top core, RAM, GPU compute/VRAM from `dev_telemetry`; one per host, placed by the rows-1-2 layout pool | `src/widgets/dev_graph.{h,c}`, `layout_pool_place()` in `src/registry.c`, `tests/test_layout_pool.c` |
| Fortune | A rotating `fortune` quote, with a client push override (`kpidash:fortune:pushed`); compiled out since sprint 024 | `src/fortune.{h,c}`, `src/widgets/fortune.{h,c}` |
| Activities | Table of agent/CLI activities with live elapsed timers (`kpidash:activities`); compiled out since sprint 012 (WI #365) | `src/widgets/activities.{h,c}`, `poll_activities()` in `src/redis.c` |
| Repo Status | Card grid of repos off their default branch or dirty (`kpidash:repos:{host}`); compiled out since sprint 012 (WI #365) | `src/widgets/repo_status.{h,c}`, `poll_repos()` in `src/redis.c` |

The host columns (sprints 029-031) replaced the dev graphs.

The producers of the other three feeds went in sprint 036 (korg:4596), in
kpidash-client **2.0.0**, and are on the same tag:

| Producer | Wrote | Paths at the tag |
|---|---|---|
| Repo scanner (daemon, every ~30 s on every client host) | `kpidash:repos:{host}` | `clients/kpidash-client/kpidash_client/repos.py`, `write_repos()` in `redis_client.py`, `_repo_loop()` in `daemon.py`, `[repos]` in `config.py` |
| `kpidash-client activity start\|done` | `kpidash:activities`, `kpidash:activity:{uuid}` | the `activity` group in `cli.py`, `start_activity()` / `end_activity()` in `redis_client.py` |
| `kpidash-client fortune push` | `kpidash:fortune:pushed` | the `fortune` group in `cli.py`, `push_fortune()` in `redis_client.py` |
| `kpidash-mcp` (MCP server; retired from every host in korg:2381) | `kpidash:activities`, `kpidash:activity:{uuid}` | `clients/kpidash-mcp/` |

A 2.0.0 client ignores a leftover `[repos]` section and `[client]
repo_scan_interval_s` silently, so a host can be upgraded before or after its
rendered config drops them.

## Color Palette (Catppuccin Mocha)

| Name | Hex | Usage |
|------|-----|-------|
| Base | `#1E1E2E` | Widget backgrounds |
| Crust | `#11111B` | Screen background |
| Text | `#CDD6F4` | Primary text (white) |
| Overlay0 | `#6C7086` | Muted text (hosts, secondary) |
| Surface0 | `#313244` | Bar tracks; host column fill at 26 % |
| Surface1 | `#45475A` | Widget borders |
| Pink | `#F5C2E7` | Widget headers |
| Green | `#A6E3A1` | Active, disk OK, default branch |
| Blue | `#89B4FA` | Done, CPU avg |
| Peach | `#FAB387` | GPU VRAM bar and figures, warnings |
| Red | `#F38BA8` | Offline, critical attention, non-default branch |
| Mauve | `#CBA6F7` | RAM bar and figure, non-default branch alt |
| Teal | `#94E2D5` | 10G network fabric |
| Top core | `#AB47BC` | Host columns' top core (Ken's pick, not Mocha) |
| Yellow | `#F9E2AF` | Disk warning tier, commit age warning |

## Custom Font Pipeline

Bold fonts generated via `lv_font_conv` from Montserrat-Bold.ttf at sizes
14, 16, 20, 24, 28, 36, 48px. Includes ASCII (0x20-0x7E), Latin-1 Supplement
(0xA0-0xFF), the punctuation publishers actually type (en/em dash, curly
quotes, bullet, ellipsis), Nerd Font Logos (0xF300-0xF381), and Git icons
(0xF1D2-0xF1D3). Regular-weight `lv_font_montserrat_20` from LVGL built-in is
used for the host columns' labels.

`lv_font_montserrat_bold_96_digits` (sprint 034) is the weather filler's
temperature: 0-9, minus, degree and em dash, the colon since sprint 040 (the
calendar's clock) and the full stop since sprint 047 (the apt-temps widget's
one decimal — though since sprint 048, WI #4870, that widget draws its
temperature in bold 48 and nothing draws the full stop at 96), so it is checked for exactly those by `just check-fonts` rather
than against `RANGE`.

The glyph set is declared once, in `RANGE` in `fonts/generate.sh`; it is
stated as a contract in `docs/CLIENT-PROTOCOL.md` §8a, and `just check-fonts`
asserts the committed `fonts/*.c` actually carry it. A character outside the
set draws as an empty box — there is no fallback font. Since sprint 022 the
resulting LVGL warning is deduped per codepoint by `src/logfilter.c`, which
is registered as LVGL's print callback in `main.c`; `lv_conf.h` therefore has
`LV_LOG_PRINTF 0`, because LVGL runs its own printf path *and* the callback.

## Key Design Decisions

- **No title bar** (FR-002a): LVGL root screen uses flex layout, no title bar object.
- **No scroll** (FR-008): all containers have `LV_OBJ_FLAG_SCROLLABLE` cleared.
- **Offline detection via TTL**: health key has EX 5; if missing → offline.
- **Priority eviction** (T056): `KPIDASH_PRIORITY_CLIENTS` comma list;
  priority clients never evicted when registry is full.

## Sprint 006 — Service Cards & Per-Host Graph Router

- **Service registry** (`src/registry.c`): `g_services[SERVICE_REGISTRY_MAX=32]`
  pthread-mutex protected. Dashboard SCANs `kpidash:services:*` each cycle,
  parses each value (cJSON), and routes into the registry. Card border colour
  is computed by `service_color()` per the truth table in
  `sprints/006-layout-refresh-status-cards/data-model.md`: `DOWN`/`UNKNOWN` →
  GRAY (sticky for DOWN); other states → state colour iff
  `(now − ts) < 60 s`, else RED.
- **Service cards** (`src/widgets/service_card.c`): 220×240 px, 6 px coloured
  border, optional icon (lv_font_icons_56), name + status text. Rendered into
  the footer strip; one card per Redis key.
- **Multi-line cards (sprint 048, WI #4847).** A record may also carry
  `title`, up to eight `lines` and `span` (kdashdata CD-32; CLIENT-PROTOCOL
  §8a). `redis_parse_service_payload()` keeps its own acceptance for the
  original fields and reads the layout through kdashdata's
  `kdash_parse_service()`, so CD-32's drop-`lines`-whole rule is the shared
  parser's, not a second copy. The card builds eight hidden line labels up
  front — a hidden flex child takes no room, which is what keeps a card
  without the new fields pixel-identical — and redraws its body only when
  `svc_layout_sig()` changes. A line is one label at a fixed one-line height
  with `LV_LABEL_LONG_DOT`, so it is cut, never wrapped; lines that do not fit
  under the header are hidden from the bottom by `svc_lines_fit()`, measured
  against the header as LVGL laid it out. A card drawing lines closes its row
  gap to 0. The border stays `service_color()`'s. Since a span-2 card broke
  "every card is one width", the lamp panel is re-placed when the strip's
  summed card widths change, not only its card count.

## Sprint 017 — Host Staleness Cards

- **Staleness registry** (`src/registry.c`): `g_stale[STALE_REGISTRY_MAX=8]`,
  one entry per stale *host*, each holding up to `STALE_DEPLOYERS_MAX=8`
  deployer names. Unlike the service and apt-temps registries it is **rebuilt
  from the feed every poll**, because the feed is presence-owned: an entry not
  observed must go. Observations land in a pending set and only replace the
  live set on commit, so a scan that fails part-way can `abort` and leave the
  cards standing.
- **The unparseable-record rule is inverted here, deliberately.** Every other
  reader in `redis.c` drops a record it cannot parse. For this feed the *key*
  asserts staleness and the payload only describes it, so dropping a record
  would erase the flag — and a host with no card reads as healthy. An
  unreadable payload, an ISO-8601 `since`, or an off-contract key all still
  raise the host; only a key naming no host at all is ignored, and only a key
  deleted between the SCAN and the GET counts as cleared. See kdashdata CD-18
  and `docs/CLIENT-PROTOCOL.md` §8c.
- **Staleness cards** (`src/widgets/service_card.c`): built in the same module
  as the service card so the 220×240 footprint and the warn colour band are
  shared by construction rather than by a second set of constants. No icon, a
  wrapping title (the panel has no input devices, so an elided title can never
  be revealed), and a fixed warn border — there is no freshness computation to
  do, which is why `stale_card_update()` takes no `now`.
- **Footer strip order** is `[services][stale, host-sorted][update,
  host-sorted]`, per Ken's ruling from the panel. Because the strip is a flex
  row whose child order is *creation* order, each trailing group walks its
  sorted snapshot moving every card to last — otherwise a host going stale
  long after boot would append at the end of the row. (Apt-temps cards closed
  the row until sprint 047 moved them into one row-2 widget.)

## Lamp panel: Altair 8800 (sprint 044) and PDP-8/I (sprint 045)

Decoration in the footer, like the weather filler in row 0: the front-panel
lamps of an Altair 8800 from the end of the last status card (plus the
strip's 8 px gap) to the strip's right edge at x 3816, at the cards' 240 px
height. Ken's idea and settings are WI #4777; the approved mock-up,
`sprints/planning/altair-mockups.html`, is the specification.

- **Model** (`src/altair.c`, pure): the mock-up's 8080 subset running Kill
  the Bit, a seeded simulated player on the sense switches, and per machine
  cycle the T-states each of the 36 lamps' lines was high. A redraw reads
  each lamp's on-fraction and resets. Also the layout (free width in: 36
  lamps, 24 with the status row dropped, or nothing under a 14 px pitch or
  240 px) and the 16 pre-mixed opaque lamp colours. Tuning constants (clock
  450 kHz, 500 ms redraw, 16 levels, max brightness, LED red) are together at
  the top of `altair.h`.
- **Widget** (`src/widgets/lamp_panel.c`): an opaque card, one opaque
  rectangle per lamp, labels per lamp (pitch ≥ 88) or per group. Its own LVGL
  timer runs the emulator every 500 ms and sets a fill only on lamps whose
  level changed. `ui_refresh` places it again only when the strip's card
  count changes.

Sprint 045 (WI #4783) added a second machine and made the panel rotate.
The mock-up `sprints/planning/pdp8-mockups.html` is the PDP-8's specification.

- **PDP-8/I model** (`src/pdp8.c`, pure): the eight basic instructions with
  FETCH / DEFER / EXECUTE, operate groups 1 and 3, the group 2 skips, CLA,
  auto-index and CDF. It runs the mock-up's walking-bit program, a bit
  rotating through link and AC while MQ counts the steps (`count` is kept,
  selected by `PDP8_PROG`). It samples 89 lamps once per machine cycle, and
  colours them by register on the LED palette. The layout has three modes:
  89 lamps, 72 without the right-hand block, and 61 (the registers and the
  link). Tuning: 0.037 of real speed (about 2 steps a second), 16 levels,
  100 % max brightness.
- **Machine interface** (`src/lampmach.c`, pure): a machine is its colours,
  a reset, a step-and-sample function (`advance`: run some ms, return the
  on-fractions) and a layout. The layout is lamps with position, size and a
  palette index, plus labels, or "not drawable". Each machine colour gets its
  own 16-level palette, mixed once. The Altair sits behind it unchanged:
  `test_lampmach` checks its lamps and labels against `alt_layout` at every
  width, and its renders are byte-identical to 044's.
- **Rotation** (`lm_rotation_tick`, pure, with an injected clock): one
  machine at a time, each for `kpidash:cmd:lamps:period` seconds (default
  900, clamped to 10 .. 86400; CLIENT-PROTOCOL.md §9.7). A switch is a plain
  cut, and the incoming machine starts from reset. A machine that does not
  fit the width is skipped; if none fits, the card hides.

Sprint 053 (WI #5381) added a third machine, the first that is not lamps.
The mock-up `sprints/planning/tape-mockups.html` is its specification.

- **One-tape machine** (`src/tape.c`, pure): the-signal's binary counter,
  transition for transition. Two states (q0 RETURN, q1 CARRY), the count in
  binary with its low bit at cell 0. One transition a second, about four per
  increment. It counts only while on screen (Ken, 2026-12-12). Coming on
  screen, it writes binary(count) on a fresh tape and starts on cell 0 in q0.
  Layout: tape and state diagram from 730 px, the tape alone from 320 px,
  otherwise not drawable. The look is the-signal's, not the dashboard's.
- **Self-drawing machines** (`lampmach.h`): a machine with no lamps sets
  `scene`, plus the optional `redraw_ms` and `available`. `scene` describes
  the whole picture as a display list (`lm_scene_t`) of lines, outlined
  rectangles, arcs, filled triangles and text. A primitive may carry a clip
  rectangle and may glow. It is pure, so the layout is tested at every width.
  - The widget draws it in **one object**, from `LV_EVENT_DRAW_MAIN`.
  - **Repaint only what changed**: each redraw builds the scene again, and
    `lm_scene_diff` compares it, primitive by primitive, with the last one.
    Only the boxes that differ are invalidated (merged into at most 8). The
    draw callback skips every primitive outside the area being drawn. A tape
    step repaints the tape strip, the diagram and the count. It never
    repaints the frame or the title.
  - **The machine chooses its redraw period**: `redraw_ms` is read on every
    tick, and the panel's timer follows it. The tape machine asks for
    1000 ms; the lamp machines keep 500. The catch-up cap scales with it
    (`lm_catchup_ms`, 6/5 of the period).
  - **Not drawable**: `available` returning false makes the rotation skip
    the machine, the same as not fitting. The tape machine is unavailable
    until the poll has read its count.
  - **Glow**: the shared pass draws the stroke 6 px wider first, at 28 % of
    its colour over the card. Everything is opaque.
  - the-signal's panel (WI #5405, sprint 054, below) is the second
    machine built this way.
- **The count** (`kpidash:lamps:tape:count`, CLIENT-PROTOCOL.md §9.8) is
  synced by `sync_tape_count` in `main.c`, after `redis_poll`. Each 1 s poll
  issues one command, on the poll's 50 ms timeout. While the machine has
  counted past what Redis holds, the poll SETs the count. Otherwise it GETs
  the key back. A read is ignored while a write is pending, so a stale value
  cannot roll the count back.

Sprint 054 (WI #5405) added the fourth machine, the-signal's panel, drawn
from the record `kdash:signal:panel` (CLIENT-PROTOCOL.md §8l). It is a
renderer: the-signal decides the picture, so later acts need no release
here. The approved mock-up, `sprints/planning/signal-panel-mockup.html`
(copied from the-signal at `9a648fb`), is the specification; the part of its
script above "the page" is the reference renderer.

- **Model** (`src/sigpanel.c`, pure): the record, parsed by libkdash into a
  static struct with a static scratch (90 KB each), so a rejected record
  leaves the last good one up; staleness against the wall clock the poll
  hands it; a motion clock; and `sig_scene`, which lays out the words and
  builds the picture as a scene. Text is measured through
  `lm_text_width`, which the widget points at LVGL's own measure.
- **Three clocks.** The wall clock judges staleness only. The motion clock
  runs while the panel is on screen and fresh, restarts when `scene.id`
  changes, and is read in whole steps of `redraw_ms` (floored at 250 ms), so
  motion never jumps between redraws. Per-layer bases make a `vx` or `spin`
  change under the same id carry on from where the layer is. The diamond
  blinks on the motion clock read in whole panel ticks (at most 1 s).
- **Scene vocabulary**, sprint 054's additions to `lm_scene_t`: `POLY` (a
  polyline from a point pool, round at its corners and butt at its ends, as
  a canvas path with lineJoin round), `DOT` (a filled circle) and `CELLS`
  (one character per cell, each centred in it, drawn glyph by glyph with
  `lv_draw_character`). Rings are full `ARC`s. The scene's box (x 4 .. w − 4,
  y 38 .. 158) is a clip rectangle; wrap copies wholly outside it, and text
  cells more than a pitch outside it, produce no primitive.
- **Off-screen scene box.** `sig_scene` names that clip in
  `lm_scene_t.offscreen`. The widget draws the clip's primitives into an
  `lv_canvas` over a static XRGB8888 buffer in ordinary RAM
  (`g_off_px`, 3792 × 120 × 4 = 1,820,160 bytes in BSS, sized for the
  widest panel, allocated with the process and never freed), fills it with
  the card colour first, and the canvas is copied to the framebuffer
  opaque. Anti-aliased glyph edges therefore blend in cached memory, not
  against the DRM framebuffer (the sprint 030 lesson). At 6 cards the box
  is 2416 × 120 and uses 1,159,680 bytes of the buffer. Sprint 054
  measured it on rpi53: the-signal at 11.4 % of a core, the Altair at 9.7 %
  (direct drawing had cost 13.5 %).
- **Rounding**: every position is rounded to the nearest pixel, half up,
  after motion. A layer's offset is one number, so drift never changes a
  shape; a turning layer's points are rounded one by one. The canvas
  anti-aliases the fraction instead; the difference is at most half a pixel.
- **Capacity**: the contract allows far more than a frame should draw (32
  layers of 16 lines of 64 points, repeated every 64 px). A scene holds 2048
  primitives, 8192 polyline points and 16 KB of text. The words, frame and
  ruler go in first, then the layers back to front, so a scene that overflows
  loses its front layers' last primitives and never the words; `overflow`
  says so. Every mock-up sample uses well under a tenth of that.
- **Glow ordering** (WI #5419): the draw callback runs every glow pass
  first and every stroke second, so a multi-segment line's next glow never
  paints over the previous segment's stroke. Drawn per primitive it did, and
  the one-tape machine's lit curve read as dashed on rpi53.
- **Repaint**: a String step changes every cell run, so it repaints the
  scene's box (1048 × 120 at 12 cards) and nothing else; a new `ts` with
  nothing else changed repaints nothing (`test_signal`).
- **The poll** (`redis_poll_signal`) GETs the key once a second and passes
  the wall clock on every poll, record or not, so a dead feed ages.

## Host Columns (sprints 029, 030)

Row 0, all six cells: one 3792×628 widget (`src/widgets/host_columns.c`) that
replaced the six 1×1 client cards (029) and was widened to the whole row with
the text roughly doubled in 030, because 14 px was unreadable from Ken's chair.
The columns to the right of the last host take the weather filler (sprint
034, below). Spec: `sprints/planning/hosts-wide-mockups.html` (`plan`, `colFull`,
`tile`, `widget`); the 029 spec was `hosts-columns-mockups.html`. Nothing on
the widget is smaller than 20 px.

- **Full column** (361×596): band; hostname (28 bold); uptime with the OS name
  muted on the same line, shortened to name plus a two-part version
  (`hostcols_short_os`, sprint 031: "Ubuntu 24.04.5 LTS" → "Ubuntu 24.04");
  CPU on one line — average (36 bold, blue) / top core
  (28 bold, `WS_COLOR_TOP_CORE` #AB47BC); a 321×130 sparkline with the average
  filled blue and the busiest core as a purple line over it; RAM figure and bar
  in mauve; GPU figure, 321×70 sparkline, and VRAM figures and bar in peach when
  the host has a GPU; one row for the **fullest drive**, with `+N` when N other
  drives are also over the warn line, pinned to the bottom. Every row sits at
  the same y in every column, so a host without a GPU leaves a gap.
- **Compact tile** (361×189, three to a column): dot, hostname, uptime on the
  same line, and one bar each for cpu (with a purple top-core tick), ram, gpu
  and the fullest drive.
- **Fill rule** (`hostcols_plan`): n ≤ 10 → all full; otherwise
  `full = (30 − n) / 2` and the rest are tiles. At most 30 hosts; past that
  the lowest priorities are dropped and the count is logged.
- **Order** = demotion order: `KPIDASH_PRIORITY_CLIENTS`, then hostname.
- **Attention is colour only** — nothing grows. Yellow (warn) or red (crit)
  3 px border and band, the offending row in the same colour. RAM and every
  drive (all of them, not only the one drawn) warn at ≥ 80 % and are critical at ≥ 90 %. CPU, GPU and VRAM never
  raise attention. A host that stops reporting is held (`hostcols_tier`,
  sprint 035): unchanged for `HOSTCOL_HOLD_S` (30 s), then red with
  `NO DATA <age>` in place, its metrics dimmed at their last values; after
  `HOSTCOL_DROP_S` (5 min) an intermittent host takes no slot, and an
  always-on one stays red. A host with no `last_seen_ts` this run (an asleep
  laptop after a panel restart) has nothing to hold on and gets no column.
- Each column/tile is one style-less `lv_obj` drawn in `LV_EVENT_DRAW_MAIN`
  from a pre-formatted model; 30 are created once, and an update only moves,
  resizes, hides, and invalidates the slots whose content changed.

## Weather Filler (sprint 034)

`src/widgets/weather_card.c`, the "C · Range" mock-up Ken picked on
2026-11-12 (`sprints/planning/weather-mockups.html`, function `vC`). A filler:
nothing depends on it.

- **Space** (`wx_columns`, `wx_left`): n = min(4, 10 − the columns the hosts
  use (`hostcols_used`)), width 375·n − 14, the host columns' height. It
  starts right after the last host column; with six hosts or fewer the
  4-column card is centred in what is left (+ ½ · 375 · (6 − hosts)). n = 0,
  or no record ever seen: not drawn.
- **Layout.** Left 361 px: the condition icon, the temperature (96 px bold
  digits), the condition, "feels · humidity", and at n = 1 "today hi lo". At
  n ≥ 2, a bar per day from low to high on one shared temperature scale (3, 6
  or 8 days at 2, 3 or 4 columns, never more than the record has), an opaque
  LVGL peach-to-blue gradient; a day with only one of hi/lo is a dot. Along the
  bottom, the local day midnight to midnight: twilight dim, daylight yellow, a
  marker for now, sunrise/sunset above, first/last light (or the daylight
  length at n = 1) below; "no sunrise today" when the sun events are null.
- **Trust and freshness** (`wxstate.c`). Stale after 1 h by `ts`: everything
  grey and the age in red bold. A record the contract rejects — an unknown
  `cond`, a millisecond stamp, a percent out of range, a required field absent
  rather than null — is logged once and the last good one kept.
- **Icons** are drawn, not images: circles, round-capped lines and four
  triangles for the bolt, all opaque. They recolour for the stale state for
  free and are repainted only when a record arrives.
- **Repaint cost.** One callback-drawn object, as the host columns. A new
  record, width or stale flip repaints the card; otherwise only the age line
  (once a minute) or a strip around the day bar's marker (when its minute
  moves) is invalidated.

## Usage Card (sprints 037, 039, 049)

`src/widgets/limits_card.c`. It began as the "CLAUDE LIMITS" card Ken picked
on 2026-11-13 (`sprints/planning/row2-cards-mockups.html`, `limits()`); since
sprint 049 (WI #4941) it is the "Usage" card, Ken's layout C from the
2026-11-25 mockup session (korg WI 4940, comment 5112; mock-up
`sprints/planning/usage-codex-mockups.html`). A 1×1 in row 1, column 0.

- **Layout.** "Usage" in peach and, at the right, the Claude writer's host
  and the record's age. Three peer rings in a triangle: **CLAUDE · 7 DAY**
  top left, **the scoped window** ("FABLE · 7 DAY", or the model alone when
  that is too wide) top right, **CODEX · 7 DAY** centred below. Each has its
  percentage in the 72 px digits and a 28 px "%", its label and its reset
  ("resets in 2h 14m" under a day away, else "resets Mon 09:00" in the
  panel's local time). Every slot is fixed: a ring whose feed has never
  published is not drawn, and nothing moves when it appears.
- **Long windows only.** No five-hour ring whatever a record publishes —
  kctrldeck carries the 5-hour bars and goes dark when Ken is away; this card
  keeps showing. So `five_hour_none` changes nothing here, and sprint 039's
  layout mode and its three-record debounce were removed with the 5-hour
  layout in sprint 049: there is no longer any shape for a record to vote on.
- **One reset line when the Claude windows agree** (Ken's rule): the Fable
  ring drops its reset when it is within 2 h of Claude's 7-day reset
  (`lim_resets_agree`).
- **The pace tick** (`lim_pace`) is the fraction of the window already
  elapsed, from the reset time and the window's length — seven days for all
  three rings (the deck paces Fable on the same `LIM_SEVEN_DAY_S`). No tick
  when the reset is unknown or further away than the window is long.
- **Colour** (Ken's ruling): Claude rings peach below 75 %, yellow from 75,
  red from 90, banded on the percentage as drawn. The Codex ring is the Codex
  green (`#1D9E75`, kctrldeck's `--accent-codex`) below 75 and shifts to the
  same yellow and red. Tracks are Surface0, opaque.
- **Staleness is per ring, and libkdash's**: Claude's headline and scoped
  sets by `kdash_claude_limits_stale` / `_scoped_stale`, Codex by
  `kdash_codex_limits_stale` on `updated_at` plus its own cadence plus 60 s.
  A stale ring greys and keeps its last number. The header reads "no data
  22m" in yellow for a stale Claude headline, else "codex: no data 22m" for a
  stale Codex record; the title greys only when every ring drawn is stale.
- **Anti-flicker** (sprint 035's rule). An absent key or a rejected record
  keeps the last record of that feed. A Claude write with no scoped set keeps
  the last scoped set, which greys by its own stamp instead of vanishing.
- **Repaint cost.** One callback-drawn object. A change to any ring (a
  number, a tick's half-degree step, a reset string's minute, a stale flip)
  repaints the card; the header age, which moves every second, repaints only
  its strip.

## korg + klams Card (sprint 038)

`src/widgets/korg_klams_card.c`, the "KORG + KLAMS" card Ken picked on
2026-11-13 (`sprints/planning/row2-cards-mockups.html`, function `combo()`).
A 1×1 in row 1, column 5 (column 4 until sprint 043). Two feeds share the cell, and **each half lives on
its own feed**: it greys on its own stamp, and before its feed has ever
published it draws its title and "no feed", so the other half never moves.
The card itself is always shown.

- **korg (lavender, top).** The open count in the 96 px digits and "open";
  the 30-day line at the right (pre-mixed opaque area fill; placed by date, so
  a missing day leaves a gap; fewer than two points draws no line, and the
  line moves right of a three-digit count); Awaiting Ken (peach above zero)
  and active; the top project's name and count at the right, its name cut
  until it clears the lanes; and a bar with one segment per project, widths by
  open count, the first lavender, the next three half-mixed, the rest
  Surface1, and `other_open` as one last Surface0 segment when above zero.
- **klams (sapphire, bottom).** The health dot (green ok, yellow degraded,
  red down) and the knowledge-chunk count; up to two scanner rows; the
  subsystem dots with names.
- **Scanner rows** (korg:4618 comment 4672). "Last wrote" is not a health
  signal — an idle scanner runs hourly and writes nothing for days. A scanner
  whose `last_ran_at` is inside its interval plus 60 s is healthy: the bar
  drains from `last_ran_at` and the write age is secondary text ("wrote 3d
  ago"). A stale `last_ran_at` is stalled: a red-outlined bar and "ran 5h
  ago" in red. A null `last_ran_at` is neutral, never red: a write-age bar in
  a half-mixed sapphire and the write age as text.
- **klams down vs. publisher down.** A fresh record with health `down`: red
  dot, "down" at the right, no values. A stale record: the grey treatment,
  last values kept, and "no data 14m" in yellow where the dot was.
- **Anti-flicker** (sprint 035's rule). An absent key or rejected record keeps
  the last record. A subsystem turns red only once the same miss is seen on
  two consecutive records (distinct `ts`), and klams's own `degraded`/`down`
  verdict is held to the same rule; a single `down` record is not adopted at
  all, since blanking the half for one record is the flash the rule forbids.
  Recovery shows at once.
- **Repaint cost.** One callback-drawn object, opaque fills only. A change
  repaints only the half it is in: the scanner bars drain a pixel every ~14 s
  and must not repaint korg's line; a korg write every 5 min must not repaint
  klams.

## Time and Calendar Card (sprint 040)

`src/widgets/calendar_card.c`, card A of the calendar mock-ups Ken picked on
2026-11-14 (`sprints/planning/calendar-mockups.html`, functions `cardA`,
`sideClock`, `grid`, `cell`, `chip`), with his one change: a 24-hour clock.
A 2×1 at the right end of row 2 (columns 4-5; "row 3" counting from one),
1256 × 620 at `CELL_PAD` inside its frame. Always shown.

- **Left.** The clock, HH:MM, 24-hour, zero-padded, in the 96 px digits
  (sprint 040 added the colon to that font). No seconds and no blinking
  colon. The weekday in bold blue, the date, a rule, then COMING UP: up to
  four tagged days from today forward, past the end of the month as far as
  the feed's window runs. Each has a chip drawn like its calendar cell, the
  full `special` or `holiday` name (special first) or "day off", and "Thu ·
  in 13 days" / "today" / "tomorrow". A name too wide for the column is cut
  with an ellipsis.
- **Right.** "November 2026", S M T W T F S, and the month grid. Five- and
  six-row months share the same 748 × 484 box; the rows get shorter.
- **Cell encoding, which stacks.** Weekend: grey background. Day off: a
  blue-tinted background. Holiday: rose number. Special day: a 4 px yellow
  ring. Today: a solid blue cell with a dark number, which keeps its ring.
  Past days are dimmed. Every colour is pre-mixed once and drawn opaque.
- **`off` is Ken's day off only.** A holiday he works has `off` false, so its
  cell has a rose number and no tint.
- **Ranges (sprint 052).** Each `ranges` entry of a kind the card knows
  (`vacation`, in the palette's green) is outlined as **one** shape around
  its days in the visible month, stair-stepping across week rows as in Ken's
  2026-12-09 mockup, clipped to the month. `calstate.c` turns each range into
  a day mask (through libkdash's `kdash_calendar_range`) and
  `cal_range_edges()` into the runs of its outline; the card draws them 4 px
  wide, centred in the 6 px gutters, square-cornered, **before** the cells,
  so a special-day ring, today's fill and a holiday's number all paint over
  the line and none can be hidden. Overlapping ranges outline separately. A
  range is not `off`; it has no coming-up entry; and it is gated like the
  tags, so a window that no longer covers today draws none.
- **Time.** "Today" is the panel's LOCAL date, and rpi53's zone is
  America/Los_Angeles, the zone every date in the feed is written in. The
  "in N days" count is by date number, not by seconds, so a 23- or 25-hour
  DST day cannot round it wrong. `test_calstate` injects the clock across
  midnight, a month end, a year end and both DST changes.
- **The feed's absence and age** (CD-30, sprint 035's rule). An absent key or
  a rejected record keeps the last good record. An old `ts` (past
  `expected_refresh_s` plus 60 s) adds only a muted "as of 3h" at the right
  of the COMING UP line. When the record's window no longer covers today, the
  grid and weekends draw untagged and the list reads "calendar out of date";
  with no record at all it reads "no calendar feed". The card never blanks
  or reflows.
- **Repaint cost.** One callback-drawn object, opaque fills only. The view is
  rebuilt every poll and compared; when only the clock changed (once a
  minute) just its rectangle repaints. The date turning, or a new record,
  repaints the card.
- **Memory.** `calstate` keeps one `kdash_calendar_t` (19,960 bytes since
  kdashdata 026 bounded its names in characters) and one parse scratch, both
  static; nothing that size is on the stack per frame.

## Agents Card (sprints 041, 042, 049)

`src/widgets/agents_card.c`. Sprint 041 built the "Border colour" view with
links "On" of the agents mock-ups Ken picked on 2026-11-14
(`sprints/planning/agents-mockups.html`, `borders(true)`) on a 24-hour axis.
Real sessions run 10 to 30 minutes, about 25 px on that axis, so no name
fit. Sprint 042 (WI #4733) made it view B of
`sprints/planning/agents-mockups-v2.html` at 3 hours (`focus(3)`), Ken's
"B, last 3 hours": a **detail area** for the last 3 hours with everything
041 drew, and a **day strip** under it for all 24 hours. In row 2 from
column 0 ("row 3, columns 0-3" counting rows from one), 2144 × 620 at
`CELL_PAD` inside its 2152 frame. Sprint 047 (WI #4849) narrowed it by one
host column, from 2520, keeping its left edge, for the apt-temps widget; the
window stayed 3 hours and the scale shrank. Always shown. The model is
`src/agstate.c`.

- **Bars.** The last 3 hours (`AG_DETAIL_S`, one constant) of agent sessions
  from `kdash:agents` (CD-31), one bar per stretch of activity, on a time axis
  from x 36 to the now line at 2116 (`AG_FRAME_W - 36`): 11.6 px a minute, so
  a 15-minute leg is 173 px (13.6 and 205 before sprint 047). The header's
  legend moved left with the frame (x 1470) so it ends at the now line. No host lanes: each bar has a 4 px border in its host's colour (cleo
  blue, kai peach, kubs0 green, anything else mauve). Finished: the host colour
  pre-mixed 14 % into Base. Working: solid host colour, dark text. Waiting on
  Ken: yellow, dark text, host border kept. A bar still in progress ends square
  at the now line (a square patch over its rounded end); a finished one is
  rounded all round. A ship is a teal diamond on the bar's right end.
- **Codex bars** (sprint 049, WI #4941; Ken's decision 4, korg WI 4940
  comment 5113). A bar whose `provider` is `codex` carries a Codex-green dot
  on an 18 px Crust patch at its left end, before the name; Claude and every
  other provider stay unmarked. Host keeps the border and fill, state the
  fill; the patch is what keeps the dot readable on kubs0's green and the
  yellow needs-you fill. The inside name starts `AG_CODEX_LABEL_DX` (20 px)
  further right, which agstate budgets before choosing where the name goes.
  When the name is drawn left of the bar, the dot stays with the bar. A Codex
  bar is never narrower than `AG_CODEX_MIN_W` (34 px) — widened, like any bar
  to `AG_BAR_MIN_W`, rather than lose its marker. The day strip stays by host;
  the header legend gained a "codex" item.
- **Overseers.** An overseer's name is Claude peach, and a working overseer
  keeps the dark finished fill so the peach stays readable; its square end
  marks it as working. (A waiting overseer is yellow with a dark name: peach
  does not read on yellow.)
- **Packing.** Bars go in the highest row free at their left edge, in start
  order; an overseer is placed and then each of its legs, each in the highest
  free row below it, hung by a 4 px stem in the overseer's colour from its
  bottom edge to the leg's top, at the leg's start. Stems are drawn under bars.
  Two bars share a row only 16 px apart (room for a diamond).
- **Rows.** 104 to 430 with 8 px between; a row is 64 px at most and shrinks
  as rows are added. **Past 7 rows it does not shrink further**: 36 px is the
  least that holds the bold 20 label (a 25 px line) inside its 4 px border.
  Instead the bar that ended longest ago is left out (an overseer takes its
  legs with it) and the rows are packed again, until they fit; the header
  says "N older not shown" in muted text. The newest work is what the card is
  for.
- **Names.** A name is never shortened while there is room to write it whole
  (the overseer's ruling on korg:4734). Inside means 14 px in and 8 px short
  of the right edge, or 18 px with a ship. Outside means **left of the bar**,
  right-aligned 8 px from it, bold 20 in the bar's host colour (peach for an
  overseer). Each bar takes the first of these that fits:
  1. the whole name inside;
  2. the whole name outside, when it stays right of the plot's left edge and
     the row the bar takes has room for it (a name never pushes its bar down
     a row);
  3. a name over 20 characters, cut to 20 with "…", outside on the same
     terms, unless the inside cut would keep 20 or more;
  4. cut with "…" inside, keeping at least four characters (041's rule);
  5. no name.

  The model chooses as it packs, with the font's own measure, which the
  widget passes to `ag_view`. Names are any UTF-8
  (CD-31); a character the bold 20 face lacks is drawn as "?", so nothing
  draws as a box or logs a warning per redraw (WI #2646).
- **Grid.** A line every 30 minutes, the hours in Surface1 with bold
  labels, the half hours in Surface0, labels `HH:MM` at baseline 466, from
  the panel's local clock (America/Los_Angeles on rpi53).
- **Day strip.** All 24 hours on the same now edge, on a Mantle band from
  y 478 to 562: four 14 px lanes, one per host slot in header order (cleo,
  kai, kubs0, other), from y 486 with 4 px between. Every bar in the record is
  a solid rounded rectangle in its host colour, yellow if waiting (drawn
  last, so never under a lane-mate), at least 4 px wide, with no border, name,
  stem or diamond. An opaque Surface0 band over the lanes marks the 3 hours
  shown above. Grid lines every 2 hours, midnight in Surface1 with a bold
  label, the rest Surface1 pre-mixed half into Mantle, labels at baseline 604.
- **Time.** The view is a pure function of the record and the minute: `now`
  is floored to the minute, so the now edge advances once a minute and
  nothing moves between. The strip's window is always 24 hours, whatever the
  record's `window_s`; the detail area's is 3. A bar that began before either
  is clipped at its left edge, and a bar wholly before the 3 hours is in the
  strip only.
- **The feed's absence and age** (sprint 035's rule). An absent key or a
  rejected record keeps the last good record. Past `expected_refresh_s` plus
  60 s the header shows a muted "as of 12m", and running bars stop at their
  own `end` (`kdash_agents_bar_end`), so a dead publisher cannot stretch them.
  With no record at all the plot reads "no agents feed"; with nothing in the
  24 hours, "no sessions in the last 24 hours"; with bars in the strip but
  none in the 3 hours, "nothing in the last 3 hours" (sprint 042's choice). The
  strip's band and grid draw in every state.
- **Repaint cost.** One callback-drawn object, opaque fills only. The view is
  rebuilt only when the record changes or the minute turns, compared, and the
  card repainted only if it differs: at most once a minute in steady state.
- **Memory.** `agstate` keeps one `kdash_agents_t` (21,544 bytes) and one parse
  scratch, both static. The widget's view and its fitted names are heap,
  allocated once at creation.

## Apt-Temps Widget (sprint 047)

`src/widgets/apt_temps_card.c`, WI #4848. Until sprint 047 each
`kpidash:apttemps:{slug}` key had its own 220 × 240 card at the end of the
footer strip. Ken, 2026-11-20: with the lamp panels worth their space, those
cards leave the strip for one widget in row 2, in the host column the Agents
card gave up. 368 × 620 at `CELL_PAD` inside its 376 frame, between the
Agents card and the time + calendar card. Always shown. The model is
`src/atstate.c`.

- **Three zones, fixed.** Living, Kitchen, Bedroom (slugs `living`,
  `kitchen`, `bedroom`), top to bottom, each a third of the height with a
  Surface0 rule between. Each draws its name (bold 28) and humidity (bold 28,
  right-aligned) on one line, and the temperature to one decimal in the 96 px
  digits face, centred, in its band colour. The names are the widget's own,
  not the payload's `zone`.
- **Colour and age, unchanged.** `apttemps_color()`: kdashdata's band
  (`kdash_apttemps_band`), and gray once the reading is 300 s old or more.
  A stale zone keeps its numbers, gray.
- **No reading.** A zone with no key, or one that never parsed, keeps its
  slot: the name muted, "no reading" where the humidity goes, and an em dash
  in Surface1 for the temperature. The widget never changes shape.
- **A sensor nobody has named.** Any other slug with a fresh reading is not
  drawn; it turns the widget's 4 px border green. That is apt-temps saying a
  new sensor has registered itself and wants naming or `enabled = false`. A
  stale unknown does not count, and evicting its key (`kpidash-cards`, the
  `kpidash:cmd:services:evict` command with `kind: apttemps`) drops it from
  the registry at once. Without one the widget has no border, like the other
  row-2 cards.
- **Repaint.** One `DRAW_MAIN` pass, opaque fills only (the green border is a
  green rounded rect with the base inset over it). The widget rebuilds its
  view each poll and repaints only when it differs (`memcmp`).
- **Review.** `tests/render_apt_temps.c` draws six states (normal, bands,
  stale, missing, unknown, extremes); under `check-warnings-full`'s ctest it
  also fails if the widest temperature or a zone's name beside "100%" or "no
  reading" would not fit. `sprints/planning/row2-047.png` and
  `apt-temps-states-047.png` are its output.

## Memory Telemetry

The dashboard self-reports process and LVGL heap usage every 60 s via
`src/memstat.{h,c}` (spec 005-fix-memory-leaks). On startup `main.c`
calls `memstat_init()`, takes one immediate sample, then arms an
`lv_timer_create(memstat_timer_cb, 60000, NULL)`.

Each sample:

1. Reads `/proc/self/statm` for VSize and RSS in bytes
   (multiplied by `sysconf(_SC_PAGESIZE)`).
2. Calls `lv_mem_monitor()` for LVGL heap totals
   (total, free, used, max_used, frag_pct, free_biggest).
3. Logs one `memstat:` prefixed line to stdout for tail-based soak analysis.
4. Writes the sample to Redis:
   - `SET kpidash:system:mem:current <json>` — latest sample only.
   - `LPUSH kpidash:system:mem:ring <json>` + `LTRIM 0, 1498`
     — bounded ring buffer (~25 hours at 60 s cadence).
5. If `lvgl_used > 8 MiB` (high-water threshold), emits a
   `memstat: WARN` line to stderr and pushes a `STATUS_WARNING` to
   the in-process status FIFO, rate-limited to one warning per 300 s.

See [data-model.md](../sprints/005-fix-memory-leaks/data-model.md) for
the `mem_sample` schema and
[contracts/redis-keys.md](../sprints/005-fix-memory-leaks/contracts/redis-keys.md)
for the on-the-wire key contract. Client CLIs may consume these keys
diagnostically but they are not part of the supported public API.
