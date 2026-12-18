#ifndef MPPT_STORAGE_H
#define MPPT_STORAGE_H

#include "mppt_core.h"

#define MPPT_STORE_SLOT_BYTES 32U

/* Format is fixed little-endian bytes, not a compiler-dependent C struct. */
uint8_t Mppt_StoreEncode(const MpptConfig *config, uint32_t sequence,
                         uint8_t slot[MPPT_STORE_SLOT_BYTES]);
uint8_t Mppt_StoreDecode(const uint8_t slot[MPPT_STORE_SLOT_BYTES],
                         MpptMode fixed_mode, MpptConfig *config,
                         uint32_t *sequence);
uint8_t Mppt_StoreSelect(const uint8_t a[MPPT_STORE_SLOT_BYTES],
                         const uint8_t b[MPPT_STORE_SLOT_BYTES],
                         MpptMode fixed_mode, MpptConfig *config,
                         uint32_t *next_sequence);

#endif
