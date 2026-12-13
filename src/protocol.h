#ifndef PROTOCOL_H
#define PROTOCOL_H

/* ---- String size constants ---- */
#define HOSTNAME_LEN 64
#define GPU_NAME_LEN 64
#define LABEL_LEN 64
#define TASK_LEN 128
#define OS_NAME_LEN 128
#define MSG_BUF_SIZE 4096

/* ---- Capacity limits ---- */
#define MAX_CLIENTS 32
#define MAX_DISKS 8
#define PRIORITY_CLIENTS_MAX 32
/* WI #4062: hosts the network card can be configured with (it draws the
 * first five), and the default list — the fabric as of 2026-10-26. */
#define NET_HOSTS_CONFIG_MAX 8
#define NET_HOSTS_DEFAULT "kubs0,kubsdb,kai,gratch,cleo"
/* WI #4111: hosts that sleep or travel by design — the `availability:
 * intermittent` entries in k-homelab's inventory.yml as of 2026-10-27. The
 * staleness flag carries no availability, and the deployers that write it are
 * deliberately left alone (korg:4023 decision 2(i)), so the list lives here. */
#define INTERMITTENT_HOSTS_MAX 8
#define INTERMITTENT_HOSTS_DEFAULT "komarchy,kbook2,kimac,thrall"

/* ---- TTL constants (seconds) ---- */
#define HEALTH_TTL_S 5
#define TELEMETRY_TTL_S 15
#define STATUS_ACK_TTL_S 60
/* WI #4592: how long a host column outlives its health key. Measured from the
 * host's last_seen_ts: inside HOSTCOL_HOLD_S nothing on screen changes (one
 * late heartbeat is not news); up to HOSTCOL_DROP_S the column stays in place
 * as NO DATA; past it an intermittent host gives up its column, and an
 * always-on host stays NO DATA. */
#define HOSTCOL_HOLD_S 30
#define HOSTCOL_DROP_S 300

/* ---- Application version ---- */
#define KPIDASH_VERSION "1.0.0"

/* ---- Redis key macros (%s = hostname or id placeholder) ---- */
#define KPIDASH_KEY_HEALTH "kpidash:client:%s:health"
#define KPIDASH_KEY_TELEMETRY "kpidash:client:%s:telemetry"
#define KPIDASH_KEY_CLIENTS "kpidash:clients"
#define KPIDASH_KEY_STATUS_CURRENT "kpidash:status:current"
#define KPIDASH_KEY_STATUS_ACK "kpidash:status:ack:%s"
#define KPIDASH_KEY_LOGPATH "kpidash:system:logpath"
#define KPIDASH_KEY_VERSION "kpidash:system:version"
#define KPIDASH_KEY_SYSTEM_MEM_CURRENT "kpidash:system:mem:current"
#define KPIDASH_KEY_SYSTEM_MEM_RING "kpidash:system:mem:ring"
/* Ring keeps ~25h of 60s samples => 1500 entries (LTRIM 0 1499). */
#define KPIDASH_MEM_RING_MAX 1500

/* ---- Development command keys (002-exploration-sprint) ---- */
#define KPIDASH_KEY_CMD_GRID         "kpidash:cmd:grid"
#define KPIDASH_KEY_CMD_TEXTSIZE     "kpidash:cmd:textsize"

/* WI #4783: seconds each lamp-panel machine stays on screen before the next
 * takes over. A plain integer string, no TTL: a knob Ken sets and leaves.
 * Absent or not a positive integer reads as LM_PERIOD_DEFAULT_S (900);
 * clamped to LM_PERIOD_MIN_S..LM_PERIOD_MAX_S (src/lampmach.h). */
#define KPIDASH_KEY_CMD_LAMP_PERIOD  "kpidash:cmd:lamps:period"

/* WI #5381 (sprint 053): the one-tape machine's count, so it carries on after
 * a restart. Written and read only by the dashboard; a decimal integer, no
 * TTL. See CLIENT-PROTOCOL.md §9.8. */
#define KPIDASH_KEY_LAMPS_TAPE_COUNT "kpidash:lamps:tape:count"

/* WI #374: card eviction command — dashboard GETDELs this each poll and drops
 * the named cards from its in-memory registries. Value: JSON array of targets
 * [{"kind":"service","name":..,"host":..}, {"kind":"apttemps","name":<slug>}]. */
#define KPIDASH_KEY_CMD_SERVICES_EVICT "kpidash:cmd:services:evict"

/* One-shot device self-screenshot trigger. Consumed with GETDEL each poll;
 * a value starting with '/' names the output path, else the default is used. */
#define KPIDASH_KEY_SCREENSHOT "kpidash:screenshot"

/* Sprint 006 / FR-021: service status keys (one per service). */
#define KPIDASH_KEY_SERVICES_PATTERN "kpidash:services:*:*"
#define KPIDASH_KEY_SERVICES_PREFIX  "kpidash:services:"

/* WI #364: per-zone apartment temperature cards (one key per zone). */
#define KPIDASH_KEY_APTTEMPS_PATTERN "kpidash:apttemps:*"
#define KPIDASH_KEY_APTTEMPS_PREFIX  "kpidash:apttemps:"

/* WI #4062: per-host network health, kdashdata contract v1 (CD-27), written
 * by kpidash-client every ~5 s with EX 15. A v2 is a new segment
 * (kdash:net:v2:<host>), which this exact-key read never sees. */
#define KDASH_KEY_NET_PREFIX "kdash:net:"

/* WI #4143: a reviewed warning's ack, kdashdata kdash-net-ack (CD-27
 * addendum). Written by `kpidash-client net ack <host>` or a plain SET, with
 * EX 86400; applied on the panel, never by a producer. */
#define KDASH_KEY_NET_ACK_PREFIX "kdash:net:ack:"

/* WI #1903: per-deployer host staleness flags, written by the fleet deployers
 * (agent-skills' fleet-deploy, k-homelab's apply/audit) through kdash-pub.
 *
 * Key: kdash:stale:<host>:<deployer>   Value: {"stale":true,"since":<unix s>,
 *                                              "reason":"<one line>","ts":<unix s>}
 *
 * The feed is PRESENCE-OWNED (kdashdata CD-18): there is no TTL and no
 * staleness window — the key existing IS the flag, and its absence is the only
 * all-clear. A deployer that never runs again correctly leaves the flag up.
 * The payload only ENRICHES a signal the key has already given, which inverts
 * this codebase's usual skip-the-unparseable-record rule: dropping an
 * unreadable staleness record would render as all-clear. See redis_poll_stale.
 *
 * The pattern is deliberately one segment looser than the key contract so a
 * malformed key still reaches the reader and still raises its host; the shape
 * is sorted out in redis_parse_stale_key. */
#define KDASH_KEY_STALE_PATTERN "kdash:stale:*"
#define KDASH_KEY_STALE_PREFIX  "kdash:stale:"

/* The dashboard's own host is excluded: if rpi53 is behind there is no
 * dashboard to say so, and a card about the panel you are looking at is noise
 * (WI #1903). */
#define STALE_EXCLUDED_HOST "rpi53"

/* Shown in place of a deployer name when the key is off-contract (no deployer
 * segment, or too many). The host is still raised — see CD-18 above. */
#define STALE_DEPLOYER_UNKNOWN "(unknown)"

/* WI #4111: an intermittent host's card stays hidden until its OLDEST flag is
 * MORE than this old. A closed laptop is not a call for attention; one closed
 * for over a week is. This is the same number as kmon's KMON_ABSENCE_DAYS
 * (kmon/satellite.py, DEFAULT_ABSENCE_DAYS = 7) — change them together. */
#define STALE_INTERMITTENT_GRACE_S (7 * 86400)

/* WI #3642: per-host update issues, kdashdata kdash-update (sprint 020). The
 * writer is k-homelab's apt runner, through kdash-pub.
 *
 * Key: kdash:update:<host>:<kind>   Value: {"since":<unix s>,"ts":<unix s>,
 *                                           "issue":"<one line>","ref":"korg:N"}
 *
 * Presence-owned exactly as kdash:stale is (CD-18): the key is the flag, DEL is
 * the only all-clear, and an unreadable payload still raises the host. {kind}
 * is an OPEN vocabulary — an unknown kind is rendered by its `issue` line,
 * never dropped. Unlike the staleness card, rpi53 is NOT excluded: "the panel
 * needs a reboot" is exactly what this card is for. */
#define KDASH_KEY_UPDATE_PATTERN "kdash:update:*"
#define KDASH_KEY_UPDATE_PREFIX  "kdash:update:"

/* Shown in place of a kind when the key is off-contract (no kind segment, or
 * too many). The host is still raised. */
#define UPDATE_KIND_UNKNOWN "(unknown)"

/* WI #3956: NAS health for the big panel, kdashdata kdash-nas v1 (sprint 020).
 * Written by kpidash-client on the NAS host every ~5 s with EX 15, a
 * projection of gratch-ui's collector file. The panel shows ONE NAS, so the
 * host is a constant rather than a config list. Which disk is for what is
 * not in the feed; nas_disk_uses.h supplies it (sprint 033). */
#define KDASH_KEY_NAS_PREFIX "kdash:nas:"
#define KPIDASH_NAS_HOST "gratch"

/* WI #4576: outdoor weather for the host row's filler, kdashdata kdash-weather
 * v1 (kdashdata sprint 021), written about every 10 minutes by kweather on
 * kai. Latest-value and ts-owned: NO TTL, so the reader ages it by `ts`
 * (wxstate.h). `home` is a location token, not a host, and the only one. The
 * panel never writes it. */
#define KDASH_KEY_WEATHER "kdash:weather:home"

#define CMD_TTL_S 300

#endif /* PROTOCOL_H */
