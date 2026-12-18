#include "mppt_sensor.h"
#include <math.h>

uint32_t Mppt_ValidateAdc(const uint16_t raw[MPPT_ADC_CHANNELS],
                          uint16_t factory_vref, uint16_t factory_t1,
                          uint16_t factory_t2, uint32_t *vdda_mv)
{
    uint32_t faults = 0U;
    uint32_t vdda = 0U;
    if (raw == 0 || vdda_mv == 0) return MPPT_SENSOR_FACTORY;
    *vdda_mv = 0U;
    for (uint32_t i = 0U; i < MPPT_ADC_CHANNELS; i++) {
        if (raw[i] > 4095U) faults |= MPPT_SENSOR_SATURATED;
    }
    if (factory_vref < 100U || factory_t2 <= factory_t1)
        faults |= MPPT_SENSOR_FACTORY;
    if (raw[5] < 100U) faults |= MPPT_SENSOR_VREF;
    if ((faults & (MPPT_SENSOR_FACTORY | MPPT_SENSOR_VREF)) == 0U) {
        vdda = ((uint32_t)factory_vref * 3000U) / raw[5];
        if (vdda < 2700U || vdda > 3600U) faults |= MPPT_SENSOR_VREF;
    }
    if (raw[2] > 4045U || raw[3] > 4045U)
        faults |= MPPT_SENSOR_CURRENT;
    if (raw[4] < 30U || raw[4] > 4065U)
        faults |= MPPT_SENSOR_NTC;
    if (faults == 0U) *vdda_mv = vdda;
    return faults;
}

uint8_t Mppt_ConvertAdc(const uint16_t raw[MPPT_ADC_CHANNELS],
                        uint32_t vdda_mv, uint16_t load_zero,
                        uint16_t inductor_zero, uint16_t factory_t1,
                        uint16_t factory_t2, MpptSensorValues *values)
{
    int32_t ntc_r, calibrated_raw;
    float kelvin;
    if (raw == 0 || values == 0 || vdda_mv < 2700U || vdda_mv > 3600U ||
        raw[4] < 30U || raw[4] > 4065U || factory_t2 <= factory_t1)
        return 0U;
    values->vdda_mv = vdda_mv;
    values->lv_mv = (uint32_t)(((uint64_t)raw[0] * vdda_mv * 105600U) /
                                (4095U * 5600U));
    values->hv_mv = (uint32_t)(((uint64_t)raw[1] * vdda_mv * 105600U) /
                                (4095U * 5600U));
    values->load_ma = (int32_t)((((int64_t)raw[2] - load_zero) *
                          (int64_t)vdda_mv * 1000) / (4095 * 150));
    values->inductor_ma = (int32_t)((((int64_t)raw[3] - inductor_zero) *
                              (int64_t)vdda_mv * 1000) / (4095 * 150));
    ntc_r = (int32_t)((10000UL * raw[4]) / (4095U - raw[4]));
    kelvin = 1.0f / (1.0f / 298.15f + logf((float)ntc_r / 10000.0f) / 3435.0f);
    values->battery_temp_cC = (int32_t)((kelvin - 273.15f) * 100.0f);
    calibrated_raw = (int32_t)(((uint32_t)raw[6] * vdda_mv) / 3000U);
    values->mcu_temp_cC = 3000 +
        (calibrated_raw - (int32_t)factory_t1) * 10000 /
        ((int32_t)factory_t2 - (int32_t)factory_t1);
    return 1U;
}
