// Pure C (no ESP-IDF headers). Jitter buffer per ARCHITECTURE section 7.
#include "jitter.h"
#include <string.h>

void jb_reset(jitter_t *jb, uint8_t session)
{
    if (!jb) return;
    memset(jb, 0, sizeof(*jb));
    jb->session = session;
}

jb_put_result_t jb_put(jitter_t *jb, uint16_t seq, const uint8_t *data, size_t len, uint32_t now_ms)
{
    if (!jb || !data) return JB_BAD_LEN;
    if (len > JB_MAX_PAYLOAD) return JB_BAD_LEN;

    if (!jb->started) {
        jb->started = true;
        jb->playing = false;
        jb->end_seen = false;
        jb->next_seq = seq;
        jb->first_put_ms = now_ms;
        jb->missing_run = 0;
        jb_slot_t *slot = &jb->slots[seq & (JB_SLOTS - 1)];
        slot->valid = true;
        slot->seq = seq;
        slot->len = (uint8_t)len;
        memcpy(slot->payload, data, len);
        return JB_PUT_OK;
    }

    int16_t diff = (int16_t)(seq - jb->next_seq);
    if (diff < 0) {
        jb->stats.late++;
        return JB_LATE;
    }

    if (diff >= JB_SLOTS) {
        // Gap too large: resync
        for (int i = 0; i < JB_SLOTS; i++) {
            jb->slots[i].valid = false;
        }
        jb->next_seq = seq;
        jb->first_put_ms = now_ms;
        jb->playing = false;
        jb->missing_run = 0;
        jb->stats.resync++;
        jb_slot_t *slot = &jb->slots[seq & (JB_SLOTS - 1)];
        slot->valid = true;
        slot->seq = seq;
        slot->len = (uint8_t)len;
        memcpy(slot->payload, data, len);
        return JB_RESYNC;
    }

    jb_slot_t *slot = &jb->slots[seq & (JB_SLOTS - 1)];
    if (slot->valid && slot->seq == seq) {
        jb->stats.dup++;
        return JB_DUP;
    }

    slot->valid = true;
    slot->seq = seq;
    slot->len = (uint8_t)len;
    memcpy(slot->payload, data, len);
    return JB_PUT_OK;
}

void jb_mark_end(jitter_t *jb)
{
    if (jb) jb->end_seen = true;
}

static size_t jb_count_buffered(const jitter_t *jb)
{
    size_t count = 0;
    for (int i = 0; i < JB_SLOTS; i++) {
        if (jb->slots[i].valid) count++;
    }
    return count;
}

jb_get_result_t jb_get(jitter_t *jb, uint32_t now_ms, const uint8_t **out, size_t *len)
{
    if (out) *out = NULL;
    if (len) *len = 0;
    if (!jb || !jb->started) return JB_NOT_READY;

    size_t count = jb_count_buffered(jb);

    // Pre-roll check
    if (!jb->playing) {
        if (count >= JB_PREROLL_FRAMES || (now_ms - jb->first_put_ms) >= JB_PREROLL_MS) {
            jb->playing = true;
        } else {
            return JB_NOT_READY;
        }
    }

    // Trimming: if depth > 6, advance next_seq dropping oldest until depth == 3
    if (count > JB_TRIM_HIGH) {
        while (count > JB_TRIM_TARGET) {
            jb_slot_t *s = &jb->slots[jb->next_seq & (JB_SLOTS - 1)];
            if (s->valid && s->seq == jb->next_seq) {
                s->valid = false;
                count--;
            }
            jb->next_seq++;
            jb->stats.trim++;
        }
    }

    jb_slot_t *slot = &jb->slots[jb->next_seq & (JB_SLOTS - 1)];
    if (slot->valid && slot->seq == jb->next_seq) {
        if (out) *out = slot->payload;
        if (len) *len = slot->len;
        slot->valid = false;
        jb->next_seq++;
        jb->missing_run = 0;
        return JB_FRAME;
    }

    // Slot is missing
    if (jb->end_seen) {
        bool any_ahead = false;
        for (int i = 0; i < JB_SLOTS; i++) {
            if (jb->slots[i].valid && (int16_t)(jb->slots[i].seq - jb->next_seq) > 0) {
                any_ahead = true;
                break;
            }
        }
        if (!any_ahead) {
            return JB_ENDED;
        }
    }

    jb->missing_run++;
    if (jb->missing_run >= JB_MAX_MISSING) {
        return JB_ENDED;
    }

    jb->next_seq++;
    return JB_MISSING;
}
