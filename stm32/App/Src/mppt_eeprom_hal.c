#include "mppt_eeprom.h"
#include "mppt_storage.h"
#include "stm32l0xx_hal.h"
#include <string.h>

/* Reserve only the last 64 bytes of STM32L072 data EEPROM; no Flash pages. */
#define STORE_BASE ((uint32_t)(DATA_EEPROM_BANK2_END + 1UL - 2UL * MPPT_STORE_SLOT_BYTES))

static void read_slots(uint8_t a[MPPT_STORE_SLOT_BYTES],
                       uint8_t b[MPPT_STORE_SLOT_BYTES])
{
    memcpy(a, (const void *)STORE_BASE, MPPT_STORE_SLOT_BYTES);
    memcpy(b, (const void *)(STORE_BASE + MPPT_STORE_SLOT_BYTES),
           MPPT_STORE_SLOT_BYTES);
}

uint8_t Mppt_EepromLoad(MpptMode fixed_mode, MpptConfig *config)
{
    uint8_t a[MPPT_STORE_SLOT_BYTES], b[MPPT_STORE_SLOT_BYTES];
    uint32_t next_sequence;
    if (config == 0) return 0U;
    read_slots(a, b);
    return (uint8_t)(Mppt_StoreSelect(a, b, fixed_mode,
                                       config, &next_sequence) != 2U);
}

uint8_t Mppt_EepromSave(const MpptConfig *config, uint8_t all_outputs_off)
{
    uint8_t a[MPPT_STORE_SLOT_BYTES], b[MPPT_STORE_SLOT_BYTES];
    uint8_t record[MPPT_STORE_SLOT_BYTES];
    MpptConfig current;
    uint32_t sequence, base;
    uint8_t selected;
    uint8_t success = 1U;
    if (!all_outputs_off || config == 0 || !Mppt_ConfigValid(config)) return 0U;
    read_slots(a, b);
    selected = Mppt_StoreSelect(a, b, config->mode, &current, &sequence);
    base = STORE_BASE + ((selected == 0U) ? MPPT_STORE_SLOT_BYTES : 0U);
    if (!Mppt_StoreEncode(config, sequence, record)) return 0U;
    if (HAL_FLASHEx_DATAEEPROM_Unlock() != HAL_OK) return 0U;
    /* Invalidate destination first. Write commit marker last. */
    if (HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD,
                                      base + 24U, 0U) != HAL_OK) success = 0U;
    for (uint32_t offset = 0U; success && offset < MPPT_STORE_SLOT_BYTES;
         offset += 4U) {
        uint32_t word;
        if (offset == 24U) continue;
        word = (uint32_t)record[offset] | ((uint32_t)record[offset + 1U] << 8U) |
               ((uint32_t)record[offset + 2U] << 16U) |
               ((uint32_t)record[offset + 3U] << 24U);
        if (HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD,
                                          base + offset, word) != HAL_OK)
            success = 0U;
    }
    if (success) {
        uint32_t commit = (uint32_t)record[24] | ((uint32_t)record[25] << 8U) |
                          ((uint32_t)record[26] << 16U) |
                          ((uint32_t)record[27] << 24U);
        if (HAL_FLASHEx_DATAEEPROM_Program(FLASH_TYPEPROGRAMDATA_WORD,
                                          base + 24U, commit) != HAL_OK)
            success = 0U;
    }
    (void)HAL_FLASHEx_DATAEEPROM_Lock();
    if (!success) return 0U;
    {
        MpptConfig verified;
        uint32_t verified_sequence;
        return Mppt_StoreDecode((const uint8_t *)base, config->mode,
                                &verified, &verified_sequence) &&
               verified_sequence == sequence;
    }
}
