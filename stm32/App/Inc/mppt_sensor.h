#ifndef MPPT_SENSOR_H
#define MPPT_SENSOR_H

#include <stdint.h>

#define MPPT_ADC_CHANNELS 7U

enum {
    MPPT_SENSOR_VREF = 1U << 0,
    MPPT_SENSOR_NTC = 1U << 1,
    MPPT_SENSOR_CURRENT = 1U << 2,
    MPPT_SENSOR_FACTORY = 1U << 3,
    MPPT_SENSOR_SATURATED = 1U << 4
};

typedef struct {
    uint32_t vdda_mv;
    uint32_t lv_mv, hv_mv;
    int32_t load_ma, inductor_ma;
    int32_t battery_temp_cC, mcu_temp_cC;
} MpptSensorValues;

/* Order: LV, HV, load current, inductor current, NTC, VREF, MCU temp. */
uint32_t Mppt_ValidateAdc(const uint16_t raw[MPPT_ADC_CHANNELS],
                          uint16_t factory_vref, uint16_t factory_t1,
                          uint16_t factory_t2, uint32_t *vdda_mv);
/* Call only after validation and zero-current calibration. No HAL dependency. */
uint8_t Mppt_ConvertAdc(const uint16_t raw[MPPT_ADC_CHANNELS],
                        uint32_t vdda_mv, uint16_t load_zero,
                        uint16_t inductor_zero, uint16_t factory_t1,
                        uint16_t factory_t2, MpptSensorValues *values);

#endif
