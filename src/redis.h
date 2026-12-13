#ifndef REDIS_H
#define REDIS_H

#include <stdbool.h>
#include <stdint.h>

#include "registry.h"

/**
 * Connect to Redis with optional password (pass NULL if none).
 * Stores host/port/auth for reconnection.
 * Returns true on success.
 */
bool redis_connect(const char *host, int port, const char *auth);

/**
 * Disconnect and free the hiredis context.
 */
void redis_disconnect(void);

/**
 * Returns true if the current Redis context is valid.
 */
bool redis_is_connected(void);

/**
 * Check if connection is live; reconnect if not.
 * Calls ui_show_redis_error() / ui_hide_redis_error() as needed.
 * Returns true if connection is live after the call.
 */
bool redis_reconnect_if_needed(void);

/**
 * Run one full poll cycle (called every 1s from LVGL timer).
 * Updates the registry, status ack, dev commands and the card feeds.
 * Assumes redis_reconnect_if_needed() was checked before calling.
 */
void redis_poll(void);

/**
 * Write kpidash:system:logpath and kpidash:system:version on startup.
 */
void redis_write_system_info(const char *logpath, const char *version);

/* WI #369: publish the dashboard's own service card
 * (kpidash:services:rpidash:<host>) with state ok + the running version.
 * Throttled internally; safe to call every poll. */
void redis_publish_self_service(void);

/* Forward decl so we don't have to include memstat.h here. */
struct mem_sample_s;
typedef struct mem_sample_s mem_sample_t;

/**
 * Publish a memstat sample: SET kpidash:system:mem:current,
 * LPUSH kpidash:system:mem:ring, LTRIM ring 0 1499.
 * Silently skips if the Redis context is null or in error state.
 */
void redis_write_mem_sample(const mem_sample_t *s);

/**
 * Write "1" to kpidash:system:ping, read it back, and return true if the
 * round-trip succeeds. Prints INFO/ERROR line to stdout.
 */
bool redis_roundtrip_check(void);

/* ---- Internal JSON parse helpers exposed for unit tests ---- */

/**
 * Parse a health JSON string into the given client_info_t slot.
 * Returns true if JSON was valid and fields were populated.
 * Sets c->online = true and populates last_seen_ts, uptime_seconds.
 */
bool redis_parse_health_json(const char *json, client_info_t *c);

/**
 * Parse a telemetry JSON string into the given client_info_t slot.
 * Returns true if JSON was valid.
 */
bool redis_parse_telemetry_json(const char *json, client_info_t *c);

/**
 * Parse kpidash:cmd:grid JSON into state.
 * json == NULL (key absent) → grid_enabled=false, grid_size=0.
 * Returns true if json was valid or NULL; false only on malformed JSON.
 */
bool redis_parse_cmd_grid_json(const char *json, dev_cmd_state_t *state);

/**
 * Parse kpidash:cmd:textsize JSON into state.
 * json == NULL (key absent) → textsize_enabled=false.
 */
bool redis_parse_cmd_textsize_json(const char *json, dev_cmd_state_t *state);

/**
 * Parse kpidash:cmd:lamps:period (WI #4783): seconds each lamp-panel machine
 * stays on screen. NULL (key absent), empty, or anything but a positive
 * decimal integer → LM_PERIOD_DEFAULT_S. Otherwise clamped to
 * LM_PERIOD_MIN_S..LM_PERIOD_MAX_S, so a typo cannot make it strobe.
 */
int redis_parse_lamp_period(const char *s);

/**
 * A count kept in Redis as a decimal string (WI #5381: the one-tape machine's,
 * kpidash:lamps:tape:count). Parse: a decimal integer that fits a uint64_t,
 * surrounding blanks allowed; false for anything else.
 */
bool redis_parse_count(const char *s, uint64_t *out);

/**
 * GET `key` as a count. Returns 1 with the count, 0 when the key is absent or
 * not a count (*out = 0), -1 when Redis did not answer (no connection, an
 * error, the poll's timeout). One command, on the poll's 50 ms timeout.
 */
int redis_get_count(const char *key, uint64_t *out);

/** SET `key` to `n`. True when Redis acknowledged it. */
bool redis_set_count(const char *key, uint64_t n);

/**
 * Return a pointer to the current dev command state (updated each poll cycle).
 * Not thread-safe for writing; read from LVGL timer (main thread) only.
 */
const dev_cmd_state_t *redis_get_dev_cmd_state(void);

/* ---- Sprint 006: service status (T021/T023) ---- */

/**
 * Parse a service status JSON payload.
 * Returns 0 on success (out fields populated except LVGL handles),
 * -1 on malformed/missing required fields (FR-022a — caller must NOT update).
 * Required: ts (number), state (string parsed via service_parse_state, not UNKNOWN), text (string).
 * Optional: host (string), icon (integer; default -1).
 */
int redis_parse_service_payload(const char *json, service_entry_t *out);

/**
 * Poll all kpidash:services:* keys, parse, and update the in-memory
 * service registry. Invoked from redis_poll(). FR-022.
 */
void redis_poll_services(void);

/* ---- WI #364: Apt-Temps per-zone cards ---- */
/* Parse a kpidash:apttemps:<zone> payload {zone, temp_f, humidity_pct, ts}.
 * Required: ts, temp_f, humidity_pct (numbers). Returns 0 on success, -1 on
 * malformed. */
int redis_parse_apttemps_payload(const char *json, apttemps_entry_t *out);
/* Poll all kpidash:apttemps:* keys and update the in-memory registry. */
void redis_poll_apttemps(void);

/* ---- WI #1903: host staleness cards (kdash:stale:<host>:<deployer>) ---- */

/* Split a staleness key into its host and deployer segments.
 * Returns 0 with both written, -1 if the key is not a staleness key or names
 * no host at all (the one unrecoverable case — there is nothing to raise).
 *
 * An off-contract key still returns 0: the deployer segment being missing or
 * over-long yields STALE_DEPLOYER_UNKNOWN rather than a rejection, because the
 * key's presence is the flag and dropping it would render as all-clear. The
 * kdash-pub wrappers police namespace and token charset but NOT segment count,
 * so such keys are reachable in production. */
int redis_parse_stale_key(const char *key, char *host, size_t host_n, char *deployer,
                          size_t deployer_n);

/* Read `since` (Unix seconds, a bare JSON number) out of a staleness payload.
 * Returns 0 on success, -1 if the payload is absent, unparseable, not an
 * object, or carries a `since` that is not a number — notably an ISO-8601
 * string, which nothing upstream validates against.
 *
 * A -1 here means the DETAIL is lost, never that the flag is clear: the caller
 * must still raise the host (kdashdata CD-18). The `stale` field is
 * deliberately not consulted — it is pinned const:true by the schema, so a
 * writer publishing `stale:false` is off-contract and, having left the key
 * standing, has not cleared anything. */
int redis_parse_stale_payload(const char *json, double *since);

/* Fold one observed key into the open cycle. `payload` is the GET result, or
 * NULL when it could not be read. Returns 0 if the host was raised, -1 if the
 * key named no host. Separate from redis_poll_stale so the "an unreadable
 * record still raises its host" rule is reachable without a live Redis. */
int redis_stale_apply_record(const char *key, const char *payload);

/* SCAN kdash:stale:* and rebuild the staleness registry. Runs inside the same
 * once-a-second poll as redis_poll_services(). A scan that does not complete
 * aborts the cycle, leaving the previous cards up. */
void redis_poll_stale(void);

/* ---- WI #3642: update-issue cards (kdash:update:<host>:<kind>) ---- */

/* As redis_parse_stale_key: 0 with host and kind written, -1 only when the key
 * is not an update key or names no host. A missing or over-long kind segment
 * yields UPDATE_KIND_UNKNOWN — the host is still raised. */
int redis_parse_update_key(const char *key, char *host, size_t host_n, char *kind,
                           size_t kind_n);

/* Read `since` and `issue` from an update payload, each independently: a
 * field that is missing or mistyped leaves since_known false / issue empty.
 * Returns -1 if the payload is absent, unparseable or not an object. Either
 * way the caller still raises the host (CD-18). */
int redis_parse_update_payload(const char *json, double *since, bool *since_known, char *issue,
                               size_t issue_n);

/* Fold one observed key into the open cycle; `payload` NULL when unreadable.
 * Returns 0 if the host was raised, -1 if the key named no host. */
int redis_update_apply_record(const char *key, const char *payload);

/* SCAN kdash:update:* and rebuild the update registry, in the same 1 s poll.
 * An incomplete scan aborts the cycle and leaves the previous cards up. */
void redis_poll_update(void);

/* ---- WI #374: card eviction command ---- */
typedef struct {
    char kind[16]; /* "service" or "apttemps" */
    char name[64]; /* service name, or apttemps slug */
    char host[64]; /* service host (unused for apttemps) */
} evict_target_t;
#define EVICT_TARGETS_MAX 16
/* GETDEL kpidash:cmd:services:evict and stash any targets for the UI to apply. */
void redis_poll_evict(void);

/* WI #4062: one MGET of kdash:net:<host> for the network card's hosts, fed to
 * netstate. A missing key is reported as absent (the publisher is gone); a
 * failed command is not reported at all, so a Redis hiccup never turns every
 * column stale. */
void redis_poll_net(void);
/* WI #3956: GET kdash:nas:<KPIDASH_NAS_HOST> into nasstate. */
void redis_poll_nas(void);
/* WI #4576: GET kdash:weather:home into wxstate (read only — kweather owns it). */
void redis_poll_weather(void);
/* WI #4609: HGETALL claude:limits (and, since sprint 049, codex:limits) into
 * limstate (read only — never written here). */
void redis_poll_limits(void);

/* WI #4613: GET kdash:korg:pulse and kdash:klams:status into kkstate (read
 * only — korg's and klams's publishers own both keys). */
void redis_poll_korg_klams(void);
/* WI #4665: GET kdash:calendar (read only; korg's publisher owns it). */
void redis_poll_calendar(void);

/* WI #4695: GET kdash:agents (read only; ksitrep's publisher owns it). */
void redis_poll_agents(void);
/* WI #5405 (sprint 054): GET kdash:signal:panel into sigpanel.c, read only --
 * the-signal's server on kubsdb owns it (CD-35). Also hands sigpanel.c the wall
 * clock its staleness is judged on. */
void redis_poll_signal(void);
/* Copy pending evict targets into out[] (up to max) and clear them; returns count. */
int redis_take_evict_targets(evict_target_t *out, int max);

#endif /* REDIS_H */
