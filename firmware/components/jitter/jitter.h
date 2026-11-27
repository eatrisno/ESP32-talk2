// Pure C (no ESP-IDF headers). Jitter buffer per ARCHITECTURE section 7.
// Not internally locked: the caller (rx/play tasks) wraps calls in a mutex.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define JB_SLOTS        16
#define JB_MAX_PAYLOAD  200
#define JB_PREROLL_FRAMES 2
#define JB_PREROLL_MS     80
#define JB_TRIM_HIGH      6
#define JB_TRIM_TARGET    3
#define JB_MAX_MISSING    10

typedef enum { JB_PUT_OK = 0, JB_DUP, JB_LATE, JB_RESYNC, JB_BAD_LEN } jb_put_result_t;
typedef enum { JB_FRAME = 0, JB_MISSING, JB_NOT_READY, JB_ENDED } jb_get_result_t;

typedef struct {
    bool     valid;
    uint16_t seq;
    uint8_t  len;
    uint8_t  payload[JB_MAX_PAYLOAD];
} jb_slot_t;

typedef struct {
    uint32_t resync, trim, dup, late;
} jb_stats_t;

typedef struct {
    jb_slot_t slots[JB_SLOTS];
    bool     started;
    bool     playing;
    bool     end_seen;
    uint16_t next_seq;
    uint8_t  session;
    uint32_t first_put_ms;
    uint8_t  missing_run;
    jb_stats_t stats;
} jitter_t;

void jb_reset(jitter_t *jb, uint8_t session);
jb_put_result_t jb_put(jitter_t *jb, uint16_t seq, const uint8_t *data, size_t len, uint32_t now_ms);
void jb_mark_end(jitter_t *jb);
// On JB_FRAME, *out points at the slot payload (valid until the next jb_put) and *len is set.
jb_get_result_t jb_get(jitter_t *jb, uint32_t now_ms, const uint8_t **out, size_t *len);
