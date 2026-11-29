#ifndef MPPT_EEPROM_H
#define MPPT_EEPROM_H

#include "mppt_core.h"

/* These functions never arm outputs. Save is allowed only in a fully-off state. */
uint8_t Mppt_EepromLoad(MpptMode fixed_mode, MpptConfig *config);
uint8_t Mppt_EepromSave(const MpptConfig *config, uint8_t all_outputs_off);

#endif
