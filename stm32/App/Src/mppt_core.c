#include "mppt_core.h"
#include <string.h>

static uint16_t clamp_duty(const MpptConfig *c, int32_t duty)
{
    if (duty < (int32_t)c->duty_min_permille) return c->duty_min_permille;
    if (duty > (int32_t)c->duty_max_permille) return c->duty_max_permille;
    return (uint16_t)duty;
}

static uint32_t battery_voltage(const MpptConfig *c, const MpptMeasurements *m)
{
    return (c->mode == MPPT_MODE_BOOST) ? m->hv_mv : m->lv_mv;
}

static int32_t battery_current(const MpptConfig *c, const MpptController *s,
                               const MpptMeasurements *m)
{
    if (s->flow != MPPT_FLOW_BOOST) return m->inductor_ma;
    if (c->mode == MPPT_MODE_BOOST) {
        if (m->hv_mv == 0U) return 0;
        return (int32_t)(((int64_t)(-m->inductor_ma) * m->lv_mv) / m->hv_mv);
    }
    return m->inductor_ma; /* AUTO boost discharges the low-side battery. */
}

static uint32_t charge_target(const MpptBatteryProfile *p,
                              const MpptMeasurements *m, uint8_t floating)
{
    int32_t target = (int32_t)(floating ? p->float_mv : p->topping_mv);
    int32_t difference_c = (m->battery_temp_cC - 2500) / 100;
    target += (int32_t)p->temp_comp_mv_per_c * difference_c;
    if (target < 0) target = 0;
    if ((uint32_t)target > p->absolute_max_mv) target = (int32_t)p->absolute_max_mv;
    return (uint32_t)target;
}

static void power_off(MpptController *s, uint32_t now)
{
    s->power_state = MPPT_POWER_OFF;
    s->flow = MPPT_FLOW_OFF;
    s->duty_permille = 0U;
    s->state_since_ms = now;
    s->previous_power_mw = 0;
    s->low_power_since_ms = 0U;
}

void Mppt_Init(MpptController *s, uint32_t now_ms)
{
    if (s == 0) return;
    memset(s, 0, sizeof(*s));
    s->power_state = MPPT_POWER_OFF;
    s->charge_state = MPPT_CHARGE_IDLE;
    s->boot_ms = now_ms;
    s->state_since_ms = now_ms;
    s->charge_since_ms = now_ms;
    s->last_step_ms = now_ms;
    s->last_slow_ms = now_ms;
    s->perturb_direction = 1;
    s->initialized = 1U;
}

void Mppt_LatchFault(MpptController *s, uint32_t fault)
{
    if (s != 0 && fault != 0U) {
        s->fault_latch |= fault;
        s->power_state = MPPT_POWER_FAULT;
        s->flow = MPPT_FLOW_OFF;
        s->duty_permille = 0U;
        s->load_on = 0U;
        s->usb_on = 0U;
    }
}

static void update_charge(MpptController *s, const MpptConfig *c,
                          const MpptBatteryProfile *p,
                          const MpptMeasurements *m, uint32_t now)
{
    uint32_t v = battery_voltage(c, m);
    uint32_t target = charge_target(p, m, 0U);
    int32_t current = battery_current(c, s, m);
    if (m->battery_temp_cC < p->charge_temp_min_cC ||
        m->battery_temp_cC > p->charge_temp_max_cC || v < p->absolute_min_mv) {
        s->charge_state = MPPT_CHARGE_IDLE;
        s->charge_since_ms = now;
        return;
    }
    switch (s->charge_state) {
    case MPPT_CHARGE_IDLE:
        if (v < target && v > p->absolute_min_mv) {
            s->charge_state = MPPT_CHARGE_BULK;
            s->charge_since_ms = now;
        }
        break;
    case MPPT_CHARGE_BULK:
        if (v >= target) {
            s->charge_state = MPPT_CHARGE_TOPPING;
            s->charge_since_ms = now;
            s->topping_at_voltage_s = 0U;
        }
        break;
    case MPPT_CHARGE_TOPPING:
        if (v + 50U >= target) s->topping_at_voltage_s++;
        if ((s->topping_at_voltage_s >= 60U && current >= 0 &&
             (uint32_t)current <= p->cutoff_ma) ||
            (uint32_t)(now - s->charge_since_ms) >=
                (uint32_t)p->topping_duration_s * 1000U) {
            s->charge_state = p->float_enabled ? MPPT_CHARGE_FLOAT : MPPT_CHARGE_IDLE;
            s->charge_since_ms = now;
        }
        break;
    case MPPT_CHARGE_FLOAT:
        if (v < p->recharge_mv &&
            (uint32_t)(now - s->charge_since_ms) >=
                (uint32_t)p->float_recharge_s * 1000U) {
            s->charge_state = MPPT_CHARGE_BULK;
            s->charge_since_ms = now;
        }
        break;
    case MPPT_CHARGE_EQUALIZE:
        /* Never selected by an unapproved profile. A persisted bad state fails closed. */
        s->charge_state = MPPT_CHARGE_IDLE;
        break;
    default:
        s->charge_state = MPPT_CHARGE_IDLE;
        break;
    }
}

static void update_soc_energy(MpptController *s, const MpptConfig *c,
                              const MpptBatteryProfile *p,
                              const MpptMeasurements *m, uint32_t elapsed)
{
    int32_t current = battery_current(c, s, m);
    int64_t battery_power_mw = ((int64_t)battery_voltage(c, m) * current) / 1000;
    if (battery_power_mw >= 0) {
        s->charge_energy_mwms += (uint64_t)battery_power_mw * elapsed;
    }
    else {
        s->discharge_energy_mwms += (uint64_t)(-battery_power_mw) * elapsed;
    }
    if (c->mode != MPPT_MODE_BOOST && m->load_ma > 0) {
        s->discharge_energy_mwms +=
            (uint64_t)(((uint64_t)m->lv_mv * (uint32_t)m->load_ma) / 1000U) * elapsed;
        current -= m->load_ma;
    }
    s->battery_charge_mAms += (int64_t)current * elapsed;
    {
        int64_t capacity_mAms = (int64_t)c->capacity_ah * 3600000000LL;
        int64_t soc = (int64_t)s->soc_origin_permille +
                      s->battery_charge_mAms * 1000LL / capacity_mAms;
        if (soc < 0) soc = 0;
        if (soc > 1000) soc = 1000;
        s->soc_permille = (uint16_t)soc;
    }
    if (current > -50 && current < 50 && s->power_state == MPPT_POWER_OFF &&
        p->ocv_full_mv > p->ocv_empty_mv) {
        int32_t estimate = ((int32_t)battery_voltage(c, m) -
                            (int32_t)p->ocv_empty_mv) * 1000 /
                           (int32_t)(p->ocv_full_mv - p->ocv_empty_mv);
        if (estimate < 0) estimate = 0;
        if (estimate > 1000) estimate = 1000;
        s->soc_origin_permille = (uint16_t)estimate;
        s->battery_charge_mAms = 0;
        s->soc_permille = (uint16_t)estimate;
    }
}

static MpptFlow desired_flow(const MpptController *s, const MpptConfig *c,
                             const MpptBatteryProfile *p,
                             const MpptMeasurements *m)
{
    if (c->mode == MPPT_MODE_BUCK) {
        if (s->charge_state != MPPT_CHARGE_IDLE &&
            m->hv_mv > m->lv_mv + 2000U && m->hv_mv >= 12000U)
            return MPPT_FLOW_BUCK;
    }
    else if (c->mode == MPPT_MODE_BOOST) {
        if (s->charge_state != MPPT_CHARGE_IDLE &&
            m->hv_mv > m->lv_mv + 2000U && m->lv_mv >= 8000U)
            return MPPT_FLOW_BOOST;
    }
    else {
        if (s->charge_state != MPPT_CHARGE_IDLE &&
            m->hv_mv > m->lv_mv + 2000U) return MPPT_FLOW_BUCK;
        if (m->lv_mv > p->load_reconnect_mv &&
            m->hv_mv + 500U < c->grid_target_mv) return MPPT_FLOW_BOOST;
    }
    return MPPT_FLOW_OFF;
}

static void update_loads(MpptController *s, const MpptConfig *c,
                         const MpptBatteryProfile *p,
                         const MpptMeasurements *m, uint32_t now,
                         uint8_t hardware_armed)
{
    if (!hardware_armed || c->mode == MPPT_MODE_BOOST || s->fault_latch != 0U ||
        m->battery_temp_cC < p->charge_temp_min_cC ||
        m->battery_temp_cC > p->charge_temp_max_cC) {
        s->load_on = 0U;
        s->usb_on = 0U;
        return;
    }
    if (m->lv_mv < p->load_disconnect_mv ||
        m->load_ma > (int32_t)c->current_limit_ma) {
        s->load_on = 0U;
        s->usb_on = 0U;
        s->load_off_since_ms = now;
    }
    if (m->lv_mv >= p->load_reconnect_mv &&
        (uint32_t)(now - s->load_off_since_ms) >= 60000U) {
        s->load_on = c->request_load;
        s->usb_on = c->request_usb;
    }
    if (!c->request_load) s->load_on = 0U;
    if (!c->request_usb) s->usb_on = 0U;
}

static void set_output(const MpptController *s, uint8_t armed, MpptActuators *o)
{
    memset(o, 0, sizeof(*o));
    o->power_state = s->power_state;
    o->charge_state = s->charge_state;
    o->fault_latch = s->fault_latch;
    if (!armed || s->fault_latch != 0U) return;
    o->load_enable = s->load_on;
    o->usb_enable = s->usb_on;
    if (s->power_state >= MPPT_POWER_SOFT_START &&
        s->power_state <= MPPT_POWER_DERATE && s->flow != MPPT_FLOW_OFF) {
        o->bridge_enable = 1U;
        o->duty_permille = s->duty_permille;
        o->flow = s->flow;
    }
}

void Mppt_Step(MpptController *s, const MpptConfig *c,
               const MpptMeasurements *m, uint32_t now,
               uint8_t hardware_armed, MpptActuators *o)
{
    MpptBatteryProfile profile;
    MpptFlow wanted;
    uint32_t battery_mv, elapsed;
    int32_t power_mw, current;
    if (s == 0 || c == 0 || m == 0 || o == 0) return;
    if (!s->initialized) Mppt_Init(s, now);
    if (!Mppt_ConfigValid(c) || !Mppt_Profile(c, &profile)) {
        Mppt_LatchFault(s, MPPT_FAULT_CONFIG);
        set_output(s, 0U, o);
        return;
    }
    elapsed = (uint32_t)(now - s->last_step_ms);
    s->last_step_ms = now;
    if (!m->valid || (uint32_t)(now - m->sample_ms) > 100U) {
        if ((uint32_t)(now - s->boot_ms) > 1000U ||
            s->power_state != MPPT_POWER_OFF) Mppt_LatchFault(s, MPPT_FAULT_SENSOR);
        set_output(s, 0U, o);
        return;
    }
    battery_mv = battery_voltage(c, m);
    if (m->hv_mv > c->hv_limit_mv) Mppt_LatchFault(s, MPPT_FAULT_HV_OV);
    if (m->lv_mv > c->lv_limit_mv || battery_mv > profile.absolute_max_mv)
        Mppt_LatchFault(s, MPPT_FAULT_LV_OV);
    if (m->inductor_ma > (int32_t)c->current_limit_ma ||
        m->inductor_ma < -(int32_t)c->current_limit_ma ||
        m->load_ma > (int32_t)c->current_limit_ma || m->load_ma < -200)
        Mppt_LatchFault(s, MPPT_FAULT_CURRENT);
    if (m->battery_temp_cC < -1000 || m->battery_temp_cC > 5500 ||
        m->mcu_temp_cC > 8000) Mppt_LatchFault(s, MPPT_FAULT_TEMP);
    if (s->power_state == MPPT_POWER_OFF && m->inductor_ma > 500 &&
        battery_mv > profile.topping_mv) {
        if (s->short_since_ms == 0U) s->short_since_ms = now;
        else if ((uint32_t)(now - s->short_since_ms) >= 10000U)
            Mppt_LatchFault(s, MPPT_FAULT_HS_SHORT);
    }
    else s->short_since_ms = 0U;
    if (s->fault_latch != 0U) {
        set_output(s, 0U, o);
        return;
    }
    if (s->soc_origin_permille == 0U && s->battery_charge_mAms == 0 &&
        battery_mv > profile.ocv_empty_mv && profile.ocv_full_mv > profile.ocv_empty_mv) {
        uint32_t estimate = (battery_mv - profile.ocv_empty_mv) * 1000U /
                            (profile.ocv_full_mv - profile.ocv_empty_mv);
        s->soc_origin_permille = (uint16_t)((estimate > 1000U) ? 1000U : estimate);
        s->soc_permille = s->soc_origin_permille;
    }
    if ((uint32_t)(now - s->last_slow_ms) >= 1000U) {
        s->last_slow_ms = now;
        update_charge(s, c, &profile, m, now);
    }
    if (elapsed <= 1000U) update_soc_energy(s, c, &profile, m, elapsed);
    update_loads(s, c, &profile, m, now, hardware_armed);
    if (!hardware_armed || !c->request_power ||
        battery_mv < profile.absolute_min_mv ||
        m->battery_temp_cC < profile.charge_temp_min_cC ||
        m->battery_temp_cC > profile.charge_temp_max_cC) {
        power_off(s, now);
        set_output(s, hardware_armed, o);
        return;
    }
    wanted = desired_flow(s, c, &profile, m);
    if (wanted == MPPT_FLOW_OFF ||
        (s->flow != MPPT_FLOW_OFF && s->flow != wanted)) {
        power_off(s, now);
        set_output(s, hardware_armed, o);
        return;
    }
    switch (s->power_state) {
    case MPPT_POWER_OFF:
        s->power_state = MPPT_POWER_QUALIFY;
        s->flow = wanted;
        s->state_since_ms = now;
        break;
    case MPPT_POWER_QUALIFY:
        if ((uint32_t)(now - s->state_since_ms) >= 1000U) {
            uint32_t denominator = (wanted == MPPT_FLOW_BUCK) ?
                                   m->hv_mv - 1000U : m->hv_mv + 1000U;
            /* Checked by desired_flow: HV is above 1 V in both directions. */
            s->duty_permille = clamp_duty(c, (int32_t)((m->lv_mv * 1000U) / denominator));
            s->power_state = MPPT_POWER_SOFT_START;
            s->state_since_ms = now;
            s->perturb_direction = (wanted == MPPT_FLOW_BUCK) ? 1 : -1;
        }
        break;
    case MPPT_POWER_SOFT_START:
        current = (wanted == MPPT_FLOW_BUCK) ? m->inductor_ma : -m->inductor_ma;
        if (current >= 50) {
            s->power_state = MPPT_POWER_MPPT;
            s->state_since_ms = now;
            s->previous_power_mw = 0;
        }
        else if ((uint32_t)(now - s->state_since_ms) >= 3000U) {
            Mppt_LatchFault(s, MPPT_FAULT_STARTUP);
        }
        else s->duty_permille = clamp_duty(c, (int32_t)s->duty_permille +
                                                  s->perturb_direction * 4);
        break;
    case MPPT_POWER_MPPT:
    case MPPT_POWER_CC:
    case MPPT_POWER_CV:
    case MPPT_POWER_DERATE:
        current = (wanted == MPPT_FLOW_BUCK) ? m->inductor_ma : -m->inductor_ma;
        if (current < 20) {
            if (s->low_power_since_ms == 0U) s->low_power_since_ms = now;
            if ((uint32_t)(now - s->low_power_since_ms) >= 10000U) power_off(s, now);
        }
        else s->low_power_since_ms = 0U;
        if (s->power_state == MPPT_POWER_OFF) break;
        if (current >= (int32_t)c->current_limit_ma - 200) {
            s->power_state = MPPT_POWER_CC;
            s->duty_permille = clamp_duty(c, (int32_t)s->duty_permille -
                                                    s->perturb_direction * 4);
        }
        else if ((wanted == MPPT_FLOW_BUCK && battery_mv >=
                  charge_target(&profile, m, s->charge_state == MPPT_CHARGE_FLOAT)) ||
                 (wanted == MPPT_FLOW_BOOST && m->hv_mv >=
                  ((c->mode == MPPT_MODE_AUTO) ? c->grid_target_mv :
                   charge_target(&profile, m, 0U)))) {
            s->power_state = MPPT_POWER_CV;
            s->duty_permille = clamp_duty(c, (int32_t)s->duty_permille -
                                                    s->perturb_direction * 4);
        }
        else if (m->mcu_temp_cC >= 7000 || m->battery_temp_cC >= 4800) {
            s->power_state = MPPT_POWER_DERATE;
            s->duty_permille = clamp_duty(c, (int32_t)s->duty_permille -
                                                    s->perturb_direction * 4);
        }
        else {
            s->power_state = MPPT_POWER_MPPT;
            power_mw = (int32_t)(((int64_t)m->lv_mv * current) / 1000);
            if (s->previous_power_mw > 0 && power_mw + 100 < s->previous_power_mw)
                s->perturb_direction = (int8_t)-s->perturb_direction;
            s->previous_power_mw = power_mw;
            s->duty_permille = clamp_duty(c, (int32_t)s->duty_permille +
                                                    s->perturb_direction * 4);
        }
        break;
    default:
        Mppt_LatchFault(s, MPPT_FAULT_CONFIG);
        break;
    }
    set_output(s, hardware_armed, o);
}
