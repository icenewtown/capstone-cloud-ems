#include "mppt_core.h"
#include <string.h>

MpptConfig Mppt_DefaultConfig(MpptMode mode)
{
    MpptConfig config;
    memset(&config, 0, sizeof(config));
    config.mode = mode;
    config.battery_type = MPPT_BAT_GEL;
    config.cells = 6U;
    config.capacity_ah = 50U;
    config.current_limit_ma = 2000U;
    config.duty_min_permille = 50U;
    config.duty_max_permille = 850U;
    config.hv_limit_mv = 38000U;
    config.lv_limit_mv = 15500U;
    config.grid_target_mv = 24000U;
    /* Requests are deliberately off even when a valid GEL profile exists. */
    return config;
}

uint8_t Mppt_Profile(const MpptConfig *config, MpptBatteryProfile *profile)
{
    uint32_t n;
    if (config == 0 || profile == 0 || config->cells < 1U ||
        config->cells > 16U || config->capacity_ah < 1U ||
        config->capacity_ah > 1000U) return 0U;
    memset(profile, 0, sizeof(*profile));
    n = config->cells;
    profile->topping_duration_s = 7200U;
    profile->float_recharge_s = 1800U;
    profile->charge_temp_min_cC = -1000;
    profile->charge_temp_max_cC = 5000;
    switch (config->battery_type) {
    case MPPT_BAT_FLOODED:
    case MPPT_BAT_GEL:
    case MPPT_BAT_AGM:
        profile->absolute_min_mv = n * 1600U;
        profile->absolute_max_mv = n * 2450U;
        profile->topping_mv = n * 2400U;
        profile->recharge_mv = n * 2200U;
        profile->float_mv = n * ((config->battery_type == MPPT_BAT_FLOODED) ? 2350U : 2300U);
        profile->load_disconnect_mv = n * 1950U;
        profile->load_reconnect_mv = n * 2100U;
        profile->ocv_empty_mv = n * 1900U;
        profile->ocv_full_mv = n * ((config->battery_type == MPPT_BAT_FLOODED) ? 2100U : 2150U);
        profile->cutoff_ma = (uint32_t)config->capacity_ah * 40U;
        profile->temp_comp_mv_per_c = -(int16_t)(3U * n);
        profile->float_enabled = 1U;
        /* Equalization is deliberately disabled by default, including flooded cells. */
        break;
    case MPPT_BAT_LFP:
        profile->absolute_min_mv = n * 2000U;
        profile->absolute_max_mv = n * 3600U;
        profile->topping_mv = n * 3550U;
        profile->recharge_mv = n * 3350U;
        profile->load_disconnect_mv = n * 3000U;
        profile->load_reconnect_mv = n * 3150U;
        profile->ocv_empty_mv = n * 3000U;
        profile->ocv_full_mv = n * 3400U;
        profile->cutoff_ma = (uint32_t)config->capacity_ah * 100U;
        profile->charge_temp_min_cC = 0;
        break;
    case MPPT_BAT_NMC:
    case MPPT_BAT_NMC_HV:
        profile->absolute_min_mv = n * 2500U;
        profile->topping_mv = n * ((config->battery_type == MPPT_BAT_NMC_HV) ? 4350U : 4200U);
        profile->absolute_max_mv = profile->topping_mv + n * 50U;
        profile->recharge_mv = n * 3900U;
        profile->load_disconnect_mv = n * 3300U;
        profile->load_reconnect_mv = n * 3600U;
        profile->ocv_empty_mv = n * 3000U;
        profile->ocv_full_mv = n * 4000U;
        profile->cutoff_ma = (uint32_t)config->capacity_ah * 100U;
        profile->charge_temp_min_cC = 0;
        break;
    default:
        return 0U;
    }
    return 1U;
}

uint8_t Mppt_ConfigValid(const MpptConfig *config)
{
    MpptBatteryProfile profile;
    uint32_t battery_side_limit;
    if (config == 0 || config->mode < MPPT_MODE_BUCK ||
        config->mode > MPPT_MODE_AUTO || !Mppt_Profile(config, &profile) ||
        config->current_limit_ma == 0U || config->current_limit_ma > 2000U ||
        config->duty_min_permille < 20U ||
        config->duty_max_permille > 900U ||
        config->duty_min_permille >= config->duty_max_permille ||
        config->hv_limit_mv > 38000U || config->hv_limit_mv < 12000U ||
        config->lv_limit_mv > 15500U || config->lv_limit_mv < 8000U ||
        config->grid_target_mv >= config->hv_limit_mv) return 0U;
    battery_side_limit = (config->mode == MPPT_MODE_BOOST) ?
                         config->hv_limit_mv : config->lv_limit_mv;
    if (profile.absolute_max_mv > battery_side_limit ||
        profile.absolute_min_mv >= profile.recharge_mv ||
        profile.recharge_mv >= profile.topping_mv ||
        profile.topping_mv >= profile.absolute_max_mv ||
        profile.load_disconnect_mv >= profile.load_reconnect_mv) return 0U;
    return 1U;
}
