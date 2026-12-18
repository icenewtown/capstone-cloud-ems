#include "mppt_storage.h"
#include <string.h>

#define STORE_MAGIC 0x3132314DUL /* M121 */
#define STORE_COMMIT 0xA55A3CC3UL

static void put32(uint8_t *p, uint32_t v)
{
    for (uint32_t i = 0U; i < 4U; i++) p[i] = (uint8_t)(v >> (8U * i));
}

static uint32_t get32(const uint8_t *p)
{
    uint32_t v = 0U;
    for (uint32_t i = 0U; i < 4U; i++) v |= (uint32_t)p[i] << (8U * i);
    return v;
}

static uint32_t crc32(const uint8_t *data, uint32_t length)
{
    uint32_t crc = 0xFFFFFFFFUL;
    for (uint32_t i = 0U; i < length; i++) {
        crc ^= data[i];
        for (uint32_t bit = 0U; bit < 8U; bit++)
            crc = (crc >> 1U) ^ ((crc & 1U) ? 0xEDB88320UL : 0U);
    }
    return ~crc;
}

uint8_t Mppt_StoreEncode(const MpptConfig *c, uint32_t sequence,
                         uint8_t slot[MPPT_STORE_SLOT_BYTES])
{
    if (slot == 0 || !Mppt_ConfigValid(c)) return 0U;
    memset(slot, 0xFF, MPPT_STORE_SLOT_BYTES);
    put32(slot, STORE_MAGIC);
    slot[4] = 1U;
    slot[5] = MPPT_STORE_SLOT_BYTES;
    put32(slot + 8U, sequence);
    slot[12] = (uint8_t)c->battery_type;
    slot[13] = c->cells;
    slot[14] = (uint8_t)c->capacity_ah;
    slot[15] = (uint8_t)(c->capacity_ah >> 8U);
    slot[16] = (uint8_t)c->current_limit_ma;
    slot[17] = (uint8_t)(c->current_limit_ma >> 8U);
    put32(slot + 20U, crc32(slot, 20U));
    put32(slot + 24U, STORE_COMMIT);
    return 1U;
}

uint8_t Mppt_StoreDecode(const uint8_t slot[MPPT_STORE_SLOT_BYTES],
                         MpptMode fixed_mode, MpptConfig *c,
                         uint32_t *sequence)
{
    MpptConfig candidate;
    if (slot == 0 || c == 0 || sequence == 0 ||
        get32(slot) != STORE_MAGIC || slot[4] != 1U ||
        slot[5] != MPPT_STORE_SLOT_BYTES ||
        get32(slot + 20U) != crc32(slot, 20U) ||
        get32(slot + 24U) != STORE_COMMIT) return 0U;
    candidate = Mppt_DefaultConfig(fixed_mode);
    candidate.battery_type = (MpptBatteryType)slot[12];
    candidate.cells = slot[13];
    candidate.capacity_ah = (uint16_t)slot[14] | ((uint16_t)slot[15] << 8U);
    candidate.current_limit_ma = (uint16_t)slot[16] | ((uint16_t)slot[17] << 8U);
    if (!Mppt_ConfigValid(&candidate)) return 0U;
    *c = candidate; /* Power, load and USB requests are never restored. */
    *sequence = get32(slot + 8U);
    return 1U;
}

uint8_t Mppt_StoreSelect(const uint8_t a[MPPT_STORE_SLOT_BYTES],
                         const uint8_t b[MPPT_STORE_SLOT_BYTES],
                         MpptMode fixed_mode, MpptConfig *config,
                         uint32_t *next_sequence)
{
    MpptConfig ca, cb;
    uint32_t sa = 0U, sb = 0U;
    uint8_t va, vb;
    if (config == 0 || next_sequence == 0) return 2U;
    va = Mppt_StoreDecode(a, fixed_mode, &ca, &sa);
    vb = Mppt_StoreDecode(b, fixed_mode, &cb, &sb);
    if (!va && !vb) {
        *config = Mppt_DefaultConfig(fixed_mode);
        *next_sequence = 1U;
        return 2U; /* No valid slot; use locked GEL defaults. */
    }
    if (vb && (!va || (int32_t)(sb - sa) > 0)) {
        *config = cb;
        *next_sequence = sb + 1U;
        return 1U;
    }
    *config = ca;
    *next_sequence = sa + 1U;
    return 0U;
}
