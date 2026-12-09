#ifndef MPPT_CORE_H
#define MPPT_CORE_H

#include <stdint.h>

/* Pure control logic: no HAL, register access, allocation or blocking calls. */
typedef enum { MPPT_MODE_BUCK = 1, MPPT_MODE_BOOST = 2, MPPT_MODE_AUTO = 3 } MpptMode;
typedef enum {
    MPPT_BAT_FLOODED = 1, MPPT_BAT_GEL, MPPT_BAT_AGM,
    MPPT_BAT_LFP, MPPT_BAT_NMC, MPPT_BAT_NMC_HV
} MpptBatteryType;
typedef enum {
    MPPT_CHARGE_IDLE = 0, MPPT_CHARGE_BULK, MPPT_CHARGE_TOPPING,
    MPPT_CHARGE_FLOAT, MPPT_CHARGE_EQUALIZE
} MpptChargeState;
typedef enum {
    MPPT_POWER_OFF = 0, MPPT_POWER_QUALIFY, MPPT_POWER_SOFT_START,
    MPPT_POWER_MPPT, MPPT_POWER_CC, MPPT_POWER_CV,
    MPPT_POWER_DERATE, MPPT_POWER_FAULT
} MpptPowerState;
typedef enum { MPPT_FLOW_OFF = 0, MPPT_FLOW_BUCK, MPPT_FLOW_BOOST } MpptFlow;

enum {
    MPPT_FAULT_SENSOR = 1UL << 0, MPPT_FAULT_HV_OV = 1UL << 1,
    MPPT_FAULT_LV_OV = 1UL << 2, MPPT_FAULT_CURRENT = 1UL << 3,
    MPPT_FAULT_TEMP = 1UL << 4, MPPT_FAULT_DMA = 1UL << 5,
    MPPT_FAULT_STARTUP = 1UL << 6, MPPT_FAULT_HS_SHORT = 1UL << 7,
    MPPT_FAULT_CONFIG = 1UL << 8
};

typedef struct {
    uint32_t sample_ms;
    uint32_t hv_mv;
    uint32_t lv_mv;
    int32_t inductor_ma; /* positive HV->LV; negative LV->HV */
    int32_t load_ma;
    int32_t battery_temp_cC;
    int32_t mcu_temp_cC;
    uint8_t valid;
} MpptMeasurements;

typedef struct {
    MpptMode mode;                 /* Build-time terminal role, never UART-writable. */
    MpptBatteryType battery_type;
    uint8_t cells;
    uint16_t capacity_ah;
    uint16_t current_limit_ma;     /* Software test ceiling: at most 2000 mA. */
    uint16_t duty_min_permille;
    uint16_t duty_max_permille;
    uint32_t hv_limit_mv;
    uint32_t lv_limit_mv;
    uint32_t grid_target_mv;      /* AUTO only, high-side nanogrid target. */
    uint8_t request_load;
    uint8_t request_usb;
    uint8_t request_power;
} MpptConfig;

typedef struct {
    uint32_t absolute_min_mv, absolute_max_mv;
    uint32_t topping_mv, recharge_mv, float_mv;
    uint32_t load_disconnect_mv, load_reconnect_mv;
    uint32_t cutoff_ma;
    int16_t charge_temp_min_cC, charge_temp_max_cC;
    int16_t temp_comp_mv_per_c;
    uint32_t ocv_empty_mv, ocv_full_mv;
    uint16_t topping_duration_s, float_recharge_s;
    uint8_t float_enabled, equalization_enabled;
} MpptBatteryProfile;

typedef struct {
    MpptPowerState power_state;
    MpptChargeState charge_state;
    MpptFlow flow;
    uint32_t fault_latch;
    uint32_t boot_ms, state_since_ms, charge_since_ms, last_step_ms, last_slow_ms;
    uint32_t short_since_ms, low_power_since_ms, load_off_since_ms;
    uint32_t topping_at_voltage_s;
    uint16_t duty_permille, soc_permille, soc_origin_permille;
    int8_t perturb_direction;
    int32_t previous_power_mw;
    uint64_t charge_energy_mwms, discharge_energy_mwms;
    int64_t battery_charge_mAms;
    uint8_t initialized, load_on, usb_on;
} MpptController;

typedef struct {
    MpptFlow flow;
    uint16_t duty_permille;
    uint8_t bridge_enable, load_enable, usb_enable;
    uint32_t fault_latch;
    MpptPowerState power_state;
    MpptChargeState charge_state;
} MpptActuators;

MpptConfig Mppt_DefaultConfig(MpptMode mode);
uint8_t Mppt_Profile(const MpptConfig *config, MpptBatteryProfile *profile);
uint8_t Mppt_ConfigValid(const MpptConfig *config);
void Mppt_Init(MpptController *controller, uint32_t now_ms);
void Mppt_LatchFault(MpptController *controller, uint32_t fault);
void Mppt_Step(MpptController *controller, const MpptConfig *config,
               const MpptMeasurements *measurement, uint32_t now_ms,
               uint8_t hardware_armed, MpptActuators *output);

#endif
